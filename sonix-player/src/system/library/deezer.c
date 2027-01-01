#ifndef _GNU_SOURCE
#define _GNU_SOURCE // strcasestr
#endif
#include "deezer.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "src/system/core/json.h"
#include "src/system/net/http.h"

#define DEEZER_LIMIT 10 // as in the address
#define DEEZER_SEARCH "https://api.deezer.com/search/artist?limit=10&q="
#define DEEZER_ALBUM_SEARCH "https://api.deezer.com/search/album?limit=25&q="
#define DEEZER_TIMEOUT_SECS 15
#define DEEZER_MAX_BYTES (64 * 1024)
#define DEEZER_NAME_MAX 256

#define MUSICBRAINZ_SEARCH "https://musicbrainz.org/ws/2/artist?fmt=json&limit=%d&query=%s"
#define MUSICBRAINZ_TIMEOUT_SECS 8
// It is overloaded, and answers 503 to more than half of all requests, whoever
// they are from.
#define MUSICBRAINZ_TRIES 10
// It allows one request a second. A little more, for what the network does to
// the gaps.
#ifndef MUSICBRAINZ_PACE_MS
#define MUSICBRAINZ_PACE_MS 1100
#endif

// U+00C0 to U+017F without their accents; a space is a sign, not a letter.
static const char LATIN[] = "aaaaaaaceeeeiiii"
							"dnooooo ouuuuyts"
							"aaaaaaaceeeeiiii"
							"dnooooo ouuuuyty"
							"aaaaaaccccccccdd"
							"ddeeeeeeeeeegggg"
							"gggghhhhiiiiiiii"
							"iiiijjkkklllllll"
							"lllnnnnnnnnnoooo"
							"oooorrrrrrssssss"
							"ssttttttuuuuuuuu"
							"uuuuwwyyyzzzzzzs";

void deezer_name_key(const char *name, char *out, size_t size) {
	if (!size) {
		return;
	}
	const char *p = name;
	if (strncasecmp(p, "the ", 4) == 0 && p[4]) {
		p += 4;
	}
	size_t used = 0;
	while (*p) {
		unsigned char c = (unsigned char)*p;
		int len = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
		char letter[4];
		int n = 0;
		for (; n < len && p[n]; n++) {
			letter[n] = p[n];
		}
		p += n;
		unsigned cp = n == 2 ? (c & 0x1Fu) << 6 | ((unsigned char)letter[1] & 0x3Fu) : 0;
		if (c < 0x80) {
			letter[0] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
			if (c == '&') {
				memcpy(letter, "and", 3);
				n = 3;
			} else if (!(letter[0] >= 'a' && letter[0] <= 'z') && !(c >= '0' && c <= '9')) {
				continue;
			}
		} else if (cp >= 0xC0 && cp < 0x180) {
			letter[0] = LATIN[cp - 0xC0];
			n = 1;
			if (letter[0] == ' ') {
				continue;
			}
		} else if ((cp >= 0x80 && cp < 0xC0) || (cp >= 0x300 && cp < 0x370) || (c == 0xE2 && n == 3 && (unsigned char)letter[1] <= 0x81)) {
			continue; // signs, accents on their own, and the curly quotes and dashes
		} else if (c == 0xE3 && n == 3 && (unsigned char)letter[1] == 0x80 && (unsigned char)letter[2] <= 0x82) {
			continue; // the wide space, comma and full stop
		} else if (cp >= 0x400 && cp < 0x430) { // Cyrillic capitals
			cp += cp < 0x410 ? 0x50 : 0x20;
			letter[0] = (char)(0xC0 | cp >> 6);
			letter[1] = (char)(0x80 | (cp & 0x3F));
		}
		if (used + (size_t)n >= size) {
			break;
		}
		memcpy(out + used, letter, (size_t)n);
		used += (size_t)n;
	}
	out[used] = '\0';
	if (!used) { // "!!!" is a band
		snprintf(out, size, "%s", name);
	}
}

// The name without its guests, for a tag that has them; false for one that does
// not. Not at "&" or a comma, which are as often inside one band's name.
static bool without_guests(const char *name, char *out, size_t size) {
	static const char *const marks[] = {" feat.", " feat ", " ft.", " ft ", " featuring ", "(feat", "(ft", "[feat", "[ft", ";"};
	const char *end = NULL;
	for (size_t i = 0; i < sizeof(marks) / sizeof(marks[0]); i++) {
		const char *at = strcasestr(name, marks[i]);
		if (at && at > name && (!end || at < end)) {
			end = at;
		}
	}
	if (!end) {
		return false;
	}
	while (end > name && end[-1] == ' ') {
		end--;
	}
	snprintf(out, size, "%.*s", (int)(end - name), name);
	return out[0] != '\0';
}

// Whether a key has letters that are not Latin ones. Those with accents that
// deezer_name_key() leaves are below U+0370 or, for Vietnamese, U+1E00-1EFF.
static bool other_script(const char *key) {
	for (const unsigned char *p = (const unsigned char *)key; *p; p++) {
		if (*p >= 0xCD && *p != 0xE2 && !(*p == 0xE1 && p[1] >= 0xB8 && p[1] <= 0xBB)) {
			return true;
		}
	}
	return false;
}

bool musicbrainz_goes_by(const json_doc_t *doc, int artist, const char *key) {
	char name[DEEZER_NAME_MAX], other[DEEZER_NAME_MAX];
	if (json_obj_str(doc, artist, "name", name, sizeof(name))) {
		deezer_name_key(name, other, sizeof(other));
		if (strcmp(other, key) == 0) {
			return true;
		}
	}
	// "Utada, Hikaru"
	if (json_obj_str(doc, artist, "sort-name", name, sizeof(name))) {
		char *comma = strstr(name, ", ");
		char turned[2 * DEEZER_NAME_MAX];
		if (comma) {
			*comma = '\0';
			snprintf(turned, sizeof(turned), "%s %s", comma + 2, name);
		} else {
			snprintf(turned, sizeof(turned), "%s", name);
		}
		deezer_name_key(turned, other, sizeof(other));
		if (strcmp(other, key) == 0) {
			return true;
		}
	}
	int aliases = json_get(doc, artist, "aliases");
	for (int i = 0; i < json_len(doc, aliases); i++) {
		if (json_obj_str(doc, json_at(doc, aliases, i), "name", name, sizeof(name))) {
			deezer_name_key(name, other, sizeof(other));
			if (strcmp(other, key) == 0) {
				return true;
			}
		}
	}
	return false;
}

// Deezer's answer to one of the searches above, to be freed; NULL for none.
static char *ask_deezer(const char *search, const char *what) {
	char query[6 * DEEZER_NAME_MAX + 96], address[sizeof(DEEZER_ALBUM_SEARCH) + sizeof(query)];
	http_url_encode(what, query, sizeof(query));
	snprintf(address, sizeof(address), "%s%s", search, query);
	char *body = NULL;
	int status = 0;
	return http_get_ex(address, NULL, false, &body, NULL, DEEZER_MAX_BYTES, DEEZER_TIMEOUT_SECS, &status) ? body : NULL;
}

// Waits for its turn, of all the threads that ask.
static void musicbrainz_pace(void) {
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	static long long next; // in ms since boot
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	long long ms = now.tv_sec * 1000LL + now.tv_nsec / 1000000;
	pthread_mutex_lock(&lock);
	long long turn = next > ms ? next : ms;
	next = turn + MUSICBRAINZ_PACE_MS;
	pthread_mutex_unlock(&lock);
	usleep((useconds_t)(turn - ms) * 1000);
}

char *musicbrainz_ask(const char *address, size_t limit, deezer_wait_t wait, void *user) {
	for (int i = 0; i < MUSICBRAINZ_TRIES; i++) {
		if (i && !(wait && wait(user))) {
			break;
		}
		musicbrainz_pace();
		char *body = NULL;
		int status = 0;
		if (http_get_ex(address, NULL, false, &body, NULL, limit, MUSICBRAINZ_TIMEOUT_SECS, &status)) {
			return body;
		}
		if (status != 503) {
			break;
		}
	}
	return NULL;
}

char *musicbrainz_find(const char *name, int count, deezer_wait_t wait, void *user) {
	char plain[DEEZER_NAME_MAX], query[2 * DEEZER_NAME_MAX + 32], encoded[3 * sizeof(query)];
	snprintf(plain, sizeof(plain), "%s", name);
	for (char *p = plain; *p; p++) {
		if (*p == '"' || *p == '\\') { // they mean something in a search
			*p = ' ';
		}
	}
	snprintf(query, sizeof(query), "artist:\"%s\" OR alias:\"%s\"", plain, plain);
	http_url_encode(query, encoded, sizeof(encoded));
	char address[sizeof(MUSICBRAINZ_SEARCH) + sizeof(encoded)];
	snprintf(address, sizeof(address), MUSICBRAINZ_SEARCH, count, encoded);
	return musicbrainz_ask(address, DEEZER_MAX_BYTES, wait, user);
}

// Where a photo goes: the best known artist first, no more than `max`.
typedef struct {
	artist_picture_t *list;
	int max, count;
	double fans[DEEZER_LIMIT];
} found_t;

static void keep(found_t *found, const artist_picture_t *picture, double fans) {
	int at = found->count;
	while (at > 0 && found->fans[at - 1] < fans) {
		at--;
	}
	if (at >= found->max) {
		return;
	}
	if (found->count < found->max) {
		found->count++;
	}
	for (int i = found->count - 1; i > at; i--) {
		found->list[i] = found->list[i - 1];
		found->fans[i] = found->fans[i - 1];
	}
	found->list[at] = *picture;
	found->fans[at] = fans;
}

// The photos of the artists called `key` in Deezer's answer or, with `names`, of
// those called anything that artist `known` of MusicBrainz's answer goes by.
static deezer_result_t pick(const json_doc_t *doc, const char *key, const json_doc_t *names, int known, found_t *out) {
	int list = json_get(doc, json_root(doc), "data");
	for (int i = 0; i < json_len(doc, list); i++) {
		int artist = json_at(doc, list, i);
		char found[DEEZER_NAME_MAX];
		artist_picture_t picture;
		if (!json_obj_str(doc, artist, "name", picture.name, sizeof(picture.name)) ||
			!json_obj_str(doc, artist, "picture_xl", picture.url, sizeof(picture.url))) {
			continue;
		}
		// Without a photo the address has no id in it, or that of nothing. One
		// that fills the room for it has been cut short.
		if (strncmp(picture.url, "https://", 8) != 0 || strstr(picture.url, "/artist//") ||
			strstr(picture.url, "/d41d8cd98f00b204e9800998ecf8427e/") || strlen(picture.url) >= sizeof(picture.url) - 1) {
			continue;
		}
		deezer_name_key(picture.name, found, sizeof(found));
		if (strcmp(found, key) != 0 && !(names && musicbrainz_goes_by(names, known, found))) {
			continue;
		}
		if (!json_obj_str(doc, artist, "picture_medium", picture.preview, sizeof(picture.preview)) ||
			strncmp(picture.preview, "https://", 8) != 0) {
			memcpy(picture.preview, picture.url, sizeof(picture.preview));
		}
		// ponytail: of several called the same, the best known. The album
		// would tell them apart, at a search for every record.
		keep(out, &picture, json_double(doc, json_get(doc, artist, "nb_fan"), 0));
	}
	return out->count ? DEEZER_OK : DEEZER_NOT_FOUND;
}

#define MUSICBRAINZ_SILENT (-2)

// Which artist of MusicBrainz's answer goes by `key`; -1 for none of them.
static int musicbrainz_artist(const json_doc_t *names, const char *key) {
	int list = json_get(names, json_root(names), "artists");
	if (list < 0 || names->toks[list].type != JSON_ARRAY) {
		return MUSICBRAINZ_SILENT;
	}
	// Best match first; those after it are namesakes, less known.
	for (int i = 0; i < json_len(names, list); i++) {
		if (musicbrainz_goes_by(names, json_at(names, list, i), key)) {
			return json_at(names, list, i);
		}
	}
	return -1;
}

// Among the same artists of Deezer's, by the other names of the one called
// `name`.
static deezer_result_t pick_by_other_names(const json_doc_t *doc, const char *name, const char *key, found_t *out,
										   deezer_wait_t wait, void *user) {
	char *body = musicbrainz_find(name, 5, wait, user);
	deezer_result_t result = DEEZER_ASK_AGAIN;
	json_doc_t names;
	if (body && json_parse(body, &names)) {
		int known = musicbrainz_artist(&names, key);
		if (known != MUSICBRAINZ_SILENT) {
			result = known < 0 ? DEEZER_NOT_FOUND : pick(doc, key, &names, known, out);
		}
		json_free(&names);
	}
	free(body);
	return result;
}

static deezer_result_t search(const char *name, bool other_names, found_t *out, deezer_wait_t wait, void *user) {
	char *body = ask_deezer(DEEZER_SEARCH, name);
	deezer_result_t result = DEEZER_NETWORK; // an error, or a hotspot's sign-in page
	json_doc_t doc;
	if (body && json_parse(body, &doc)) {
		int list = json_get(&doc, json_root(&doc), "data");
		if (list >= 0 && doc.toks[list].type == JSON_ARRAY) {
			char key[DEEZER_NAME_MAX];
			deezer_name_key(name, key, sizeof(key));
			result = pick(&doc, key, NULL, -1, out);
			if (result == DEEZER_NOT_FOUND && other_names && json_len(&doc, list) > 0 && other_script(key)) {
				result = pick_by_other_names(&doc, name, key, out, wait, user);
			}
		}
		json_free(&doc);
	}
	free(body);
	return result;
}

deezer_result_t deezer_artist_pictures(const char *artist, artist_picture_t *list, int max, int *count, deezer_wait_t wait,
									   void *user) {
	*count = 0;
	if (!artist || !artist[0]) {
		return DEEZER_NOT_FOUND;
	}
	found_t found = {.list = list, .max = max < DEEZER_LIMIT ? max : DEEZER_LIMIT};
	char alone[DEEZER_NAME_MAX];
	bool guests = without_guests(artist, alone, sizeof(alone));
	deezer_result_t result = search(artist, !guests, &found, wait, user);
	if (result == DEEZER_NOT_FOUND && guests) {
		result = search(alone, true, &found, wait, user);
	}
	*count = found.count;
	return result;
}

deezer_result_t deezer_artist_picture(const char *artist, char *url, size_t size, deezer_wait_t wait, void *user) {
	artist_picture_t best;
	int count;
	deezer_result_t result = deezer_artist_pictures(artist, &best, 1, &count, wait, user);
	snprintf(url, size, "%s", count ? best.url : "");
	return result;
}

// ---------------------------------------------------------------------------
// covers
// ---------------------------------------------------------------------------

// Whether `text` is about the edition or the disc and not the music: "Deluxe
// Edition", "2011 Remaster", "Disc 2". Every word must be one of these, and one
// of them from before the gap; "Live" or "Taylor's Version" is another record.
static bool is_edition(const char *text, size_t len) {
	static const char *const words[] = {"deluxe", "edition", "expanded", "remaster", "remastered", "remasters", "anniversary",
										"bonus", "special", "limited", "collector", "collectors", "reissue", "explicit", "disc",
										"disk", "cd", NULL, "version", "super", "standard", "digital", "track", "tracks", "s",
										"the", "with", "and"};
	bool said = false;
	for (size_t i = 0; i < len;) {
		char word[16];
		size_t n = 0;
		bool digits = text[i] >= '0' && text[i] <= '9';
		for (; i < len; i++) {
			char c = (char)(text[i] >= 'A' && text[i] <= 'Z' ? text[i] + 32 : text[i]);
			if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c & 0x80))) {
				break;
			}
			if (n < sizeof(word) - 1) {
				word[n++] = c;
			}
		}
		word[n] = '\0';
		i += i < len && !n; // a sign
		if (!n) {
			continue;
		}
		if (digits) { // 2011, 25th, 2CD
			const char *rest = word + strspn(word, "0123456789");
			if (*rest && strcmp(rest, "th") && strcmp(rest, "st") && strcmp(rest, "nd") && strcmp(rest, "rd") && strcmp(rest, "cd")) {
				return false;
			}
			continue;
		}
		word[strcspn(word, "0123456789")] = '\0'; // CD1
		size_t at = 0, gap = 0, count = sizeof(words) / sizeof(words[0]);
		while (words[gap]) {
			gap++;
		}
		while (at < count && (at == gap || strcmp(words[at], word) != 0)) {
			at++;
		}
		if (at == count) {
			return false;
		}
		said = said || at < gap;
	}
	return said;
}

// Where " CD 2" or " Disc 2" begins at the end of `title`, 0 for nowhere.
static size_t disc_at(const char *title, size_t len) {
	size_t at = len;
	while (at && title[at - 1] >= '0' && title[at - 1] <= '9') {
		at--;
	}
	if (at == len) {
		return 0;
	}
	at -= at && title[at - 1] == ' ';
	size_t word = at >= 4 && (!strncasecmp(title + at - 4, "disc", 4) || !strncasecmp(title + at - 4, "disk", 4)) ? 4
				  : at >= 2 && !strncasecmp(title + at - 2, "cd", 2)												  ? 2
																													  : 0;
	return word && at > word + 1 && title[at - word - 1] == ' ' ? at - word - 1 : 0;
}

// The title without what is_edition() at its end.
static void plain_title(const char *title, char *out, size_t size) {
	snprintf(out, size, "%s", title);
	for (size_t cut = 1; cut;) {
		size_t len = strlen(out), from = 0;
		while (len && (out[len - 1] == ' ' || out[len - 1] == ',' || out[len - 1] == ':')) {
			len--;
		}
		out[len] = '\0';
		cut = disc_at(out, len);
		if (!cut && len && (out[len - 1] == ')' || out[len - 1] == ']')) {
			char *open = strrchr(out, out[len - 1] == ')' ? '(' : '[');
			cut = open ? (size_t)(open - out) : 0;
			from = cut + 1;
		} else if (!cut) {
			for (size_t i = 1; i + 3 < len; i++) {
				bool dash = !strncmp(out + i, " \xE2\x80\x93 ", 5); // the long one
				if (dash || !strncmp(out + i, " - ", 3)) {
					cut = i;
					from = i + (dash ? 4 : 2);
				}
			}
		}
		if (cut && from && !is_edition(out + from, len - from)) {
			cut = 0;
		}
		if (cut) {
			out[cut] = '\0';
		}
	}
}

// Whether two titles are those of one album. `exact` when also the words about
// the edition are the same.
static bool same_album(const char *a, const char *b, bool *exact) {
	char plain[2][DEEZER_NAME_MAX], key[2][DEEZER_NAME_MAX], head[2][DEEZER_NAME_MAX];
	const char *const title[] = {a, b};
	for (int i = 0; i < 2; i++) {
		plain_title(title[i], plain[i], sizeof(plain[i]));
		deezer_name_key(plain[i], key[i], sizeof(key[i]));
		// The part before a bracket by itself as well: "+ (Live)" and "= (Live)"
		// are the same word to a key, which has no signs.
		char *bracket = strpbrk(plain[i] + (plain[i][0] != '\0'), "([");
		if (bracket) {
			*bracket = '\0';
		}
		deezer_name_key(plain[i], head[i], sizeof(head[i]));
	}
	if (!key[0][0] || strcmp(key[0], key[1]) != 0 || strcmp(head[0], head[1]) != 0) {
		return false;
	}
	deezer_name_key(a, key[0], sizeof(key[0]));
	deezer_name_key(b, key[1], sizeof(key[1]));
	*exact = strcmp(key[0], key[1]) == 0;
	return true;
}

// A title that one artist can have given to several records.
static bool common_title(const char *album, const char *artist_key) {
	static const char *const parts[] = {"greatesthits", "bestof", "collection", "anthology", "essential", "singles"};
	static const char *const wholes[] = {"live", "hits", "unplugged", "acoustic", "remixes", "gold", "ep", "demo", "untitled"};
	char plain[DEEZER_NAME_MAX], key[DEEZER_NAME_MAX];
	plain_title(album, plain, sizeof(plain));
	deezer_name_key(plain, key, sizeof(key));
	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		if (strstr(key, parts[i])) {
			return true;
		}
	}
	for (size_t i = 0; i < sizeof(wholes) / sizeof(wholes[0]); i++) {
		if (strcmp(key, wholes[i]) == 0) {
			return true;
		}
	}
	return strcmp(key, artist_key) == 0;
}

static bool several_artists(const char *key) {
	return strcmp(key, "variousartists") == 0 || strcmp(key, "various") == 0 || strcmp(key, "va") == 0;
}

// The cover of `album` in Deezer's answer: by the artist called `key` or, with
// `names`, by what artist `known` of MusicBrainz's answer goes by; by several for
// an empty key. `titled` is how many are called so, whoever they are by.
static deezer_result_t pick_cover(const json_doc_t *doc, const char *key, const json_doc_t *names, int known,
								  const char *album, int songs, char *url, size_t size, int *titled) {
	int list = json_get(doc, json_root(doc), "data"), best = -1, off = 0;
	bool others = false, tied = false; // another picture at all, and one as good
	*titled = 0;
	url[0] = '\0';
	for (int i = 0; i < json_len(doc, list); i++) {
		int record = json_at(doc, list, i);
		char title[DEEZER_NAME_MAX], artist[DEEZER_NAME_MAX], by[DEEZER_NAME_MAX], cover[256];
		bool exact;
		if (!json_obj_str(doc, record, "title", title, sizeof(title)) || strlen(title) >= sizeof(title) - 1 ||
			!same_album(album, title, &exact)) {
			continue;
		}
		++*titled;
		if (!json_obj_str(doc, json_get(doc, record, "artist"), "name", artist, sizeof(artist)) ||
			!json_obj_str(doc, record, "cover_xl", cover, sizeof(cover))) {
			continue;
		}
		deezer_name_key(artist, by, sizeof(by));
		if (key[0] ? strcmp(by, key) != 0 && !(names && musicbrainz_goes_by(names, known, by)) : !several_artists(by)) {
			continue;
		}
		// As with photos: no id, or that of nothing, is no cover.
		if (strncmp(cover, "https://", 8) != 0 || strstr(cover, "/cover//") ||
			strstr(cover, "/d41d8cd98f00b204e9800998ecf8427e/") || strlen(cover) >= sizeof(cover) - 1) {
			continue;
		}
		// As many songs first, then more of them than are here, as of one that is
		// not all on the card; then the same edition by name; then the nearest.
		int has = (int)json_obj_long(doc, record, "nb_tracks", 0);
		int rank = has < songs ? 0 : (has == songs ? 4 : 2) + exact, far = abs(has - songs);
		bool other = url[0] && strcmp(url, cover) != 0;
		others = others || other;
		if (rank > best || (rank == best && far < off)) {
			best = rank, off = far, tied = false;
			snprintf(url, size, "%s", cover);
		} else if (rank == best && far == off && other) {
			tied = true;
		}
	}
	if (!url[0]) {
		return DEEZER_NOT_FOUND;
	}
	bool counted = best >= 4;
	if (!key[0] ? !counted || tied : others && (!counted || tied) && common_title(album, key)) {
		url[0] = '\0';
		return DEEZER_NOT_FOUND;
	}
	return DEEZER_OK;
}

static bool is_answer(const json_doc_t *doc) {
	int list = json_get(doc, json_root(doc), "data");
	return list >= 0 && doc->toks[list].type == JSON_ARRAY;
}

deezer_result_t deezer_album_cover(const char *artist, const char *album, int songs, char *url, size_t size,
								   deezer_wait_t wait, void *user) {
	char alone[DEEZER_NAME_MAX] = "", key[DEEZER_NAME_MAX] = "", plain[DEEZER_NAME_MAX], query[2 * DEEZER_NAME_MAX + 32];
	url[0] = '\0';
	if (artist && !without_guests(artist, alone, sizeof(alone))) {
		snprintf(alone, sizeof(alone), "%s", artist);
	}
	plain_title(album, plain, sizeof(plain));
	if (!plain[0] || (artist && !alone[0])) {
		return DEEZER_NOT_FOUND;
	}
	deezer_name_key(alone, key, sizeof(key));
	for (char *p = plain; *p; p++) {
		*p = *p == '"' ? ' ' : *p; // it means something in a search
	}
	for (char *p = alone; *p; p++) {
		*p = *p == '"' ? ' ' : *p;
	}

	deezer_result_t result = DEEZER_NOT_FOUND;
	// By its title alone for one by several, and where Deezer has the artist
	// under another name.
	bool foreign = other_script(key);
	for (int by_title = !artist; by_title < 2 && result == DEEZER_NOT_FOUND; by_title++) {
		if (by_title) {
			snprintf(query, sizeof(query), "album:\"%s\"", plain);
		} else {
			snprintf(query, sizeof(query), "artist:\"%s\" album:\"%s\"", alone, plain);
		}
		char *body = ask_deezer(DEEZER_ALBUM_SEARCH, query);
		json_doc_t doc;
		if (!body || !json_parse(body, &doc)) {
			free(body);
			return DEEZER_NETWORK;
		}
		int titled = 0;
		if (!is_answer(&doc)) {
			result = DEEZER_NETWORK;
		} else {
			result = pick_cover(&doc, key, NULL, -1, album, songs, url, size, &titled);
		}
		if (result == DEEZER_NOT_FOUND && foreign && titled) {
			char *named = musicbrainz_find(alone, 5, wait, user);
			json_doc_t names;
			result = DEEZER_ASK_AGAIN;
			if (named && json_parse(named, &names)) {
				int known = musicbrainz_artist(&names, key);
				if (known != MUSICBRAINZ_SILENT) {
					result = known < 0 ? DEEZER_NOT_FOUND
									   : pick_cover(&doc, key, &names, known, album, songs, url, size, &titled);
				}
				json_free(&names);
			}
			free(named);
		}
		json_free(&doc);
		free(body);
		if (!foreign) {
			break;
		}
	}
	return result;
}
