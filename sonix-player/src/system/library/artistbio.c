#include "artistbio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "src/system/core/json.h"
#include "src/system/core/md5.h"
#include "src/system/core/utils.h"
#include "src/system/device/usb.h"
#include "src/system/net/http.h"

#define BIO_DIR ".local/bios"
#define BIO_FORMAT "sonix-bio 2" // another number, and all that is kept is asked again
#define BIO_KEEP_SECS (180L * 24 * 3600)
#define BIO_NONE_SECS (30L * 24 * 3600) // one without a text
#define BIO_TIMEOUT_SECS 15
#define BIO_NAME_MAX 256
// Of one name. Each is another question, a second apart.
#define BIO_NAMESAKES 6
// An artist with all the links there are to them, or a hundred of their records.
#define BIO_MAX_BYTES (256 * 1024)

#define MB_ARTIST "https://musicbrainz.org/ws/2/artist/%s?fmt=json&inc=url-rels"
// Without the bootlegs, of which the famous have hundreds.
#define MB_RECORDS                                                                                                     \
	"https://musicbrainz.org/ws/2/release-group?fmt=json&limit=100&type=album%%7Cep"                                   \
	"&release-group-status=website-default&artist=%s"
#define WIKIDATA "https://www.wikidata.org/w/api.php?action=wbgetentities&format=json&props=sitelinks&sitefilter=%swiki%%7Cenwiki&ids=%s"
#define WIKIPEDIA                                                                                                      \
	"https://%s.wikipedia.org/w/api.php?action=query&format=json&formatversion=2&redirects=1"                          \
	"&prop=extracts%%7Cdescription%%7Cpageprops&ppprop=disambiguation&exintro=1&explaintext=1&exchars=1200%s&titles=%s"

const char *artistbio_language(const char *name) {
	static const struct {
		const char *name, *code;
	} languages[] = {{"Italiano", "it"}, {"Deutsch", "de"},	   {"Français", "fr"},	   {"Español", "es"},
					 {"Japanese", "ja"}, {"Nederlands", "nl"}, {"Polski", "pl"},	   {"Russian", "ru"},
					 {"Chinese", "zh"},	 {"Čeština", "cs"},	   {"Português BR", "pt"}};
	for (size_t i = 0; name && i < sizeof(languages) / sizeof(languages[0]); i++) {
		if (strcmp(name, languages[i].name) == 0) {
			return languages[i].code;
		}
	}
	return "en";
}

// ---------------------------------------------------------------------------
// text
// ---------------------------------------------------------------------------

// The length of a tag such as "<b>" or "</span>" at `p`; 0 when it is none, as in
// "<3".
static size_t tag_length(const char *p) {
	const char *name = p + 1 + (p[1] == '/');
	if (!((*name >= 'a' && *name <= 'z') || (*name >= 'A' && *name <= 'Z'))) {
		return 0;
	}
	size_t len = strcspn(p, ">\n");
	return p[len] == '>' ? len + 1 : 0;
}

// Whether the text up to `end` is a whole sentence, maybe in quotes or brackets.
static bool sentence_ends(const char *text, const char *end) {
	static const char *const stops[] = {".", "!", "?", ":", "\u2026", "\u3002", "\uff01", "\uff1f"};
	static const char *const closing[] = {"\"", "'", ")", "]", "\u201d", "\u2019", "\u00bb", "\u300d", "\u300f", "\uff09"};
	for (size_t i = 0; i < sizeof(closing) / sizeof(closing[0]); i++) {
		size_t len = strlen(closing[i]);
		if ((size_t)(end - text) > len && memcmp(end - len, closing[i], len) == 0) {
			end -= len;
			i = (size_t)-1; // there may be another before it
		}
	}
	for (size_t i = 0; i < sizeof(stops) / sizeof(stops[0]); i++) {
		size_t len = strlen(stops[i]);
		if ((size_t)(end - text) >= len && memcmp(end - len, stops[i], len) == 0) {
			return true;
		}
	}
	return false;
}

// Plain text out of what should be that already: no tags, no entities, no
// control characters, one space where there are several, and no more than one
// line break, which `lines` allows after a sentence: some articles have them in
// the middle of one. Cut short it ends in a whole character.
static void clean(char *text, bool lines) {
	static const struct {
		const char *entity, *is;
	} entities[] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&nbsp;", " "}};
	char *out = text;
	char gap = '\0'; // what goes before the next letter
	for (const char *p = text; *p;) {
		size_t skip = *p == '<' ? tag_length(p) : 0;
		if (skip) {
			p += skip;
			continue;
		}
		char c = *p++;
		for (size_t i = 0; c == '&' && i < sizeof(entities) / sizeof(entities[0]); i++) {
			size_t len = strlen(entities[i].entity);
			if (strncmp(p - 1, entities[i].entity, len) == 0) {
				c = entities[i].is[0];
				p += len - 1;
				break;
			}
		}
		if ((unsigned char)c <= ' ' || c == 0x7F) {
			if (c == '\n' && lines && sentence_ends(text, out)) {
				gap = '\n';
			} else if (!gap) {
				gap = ' ';
			}
			continue;
		}
		if (gap && out > text) {
			*out++ = gap;
		}
		gap = '\0';
		*out++ = c;
	}
	*out = '\0';
	if (lines && out - text > 3 && strcmp(out - 3, "...") == 0) {
		memcpy(out - 3, "\u2026", 3); // one letter: a line may end between two dots
	}
	// The first byte of the last character, and how many it should have.
	char *last = out;
	while (last > text && ((unsigned char)*--last & 0xC0) == 0x80) {
	}
	unsigned char lead = (unsigned char)*last;
	int need = lead < 0xC0 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
	if (out - last < need) {
		*last = '\0';
	}
}

static bool get_clean(const json_doc_t *doc, int object, const char *key, char *out, size_t size) {
	out[0] = '\0';
	json_obj_str(doc, object, key, out, size);
	clean(out, false);
	return out[0] != '\0';
}

// ---------------------------------------------------------------------------
// the card
// ---------------------------------------------------------------------------

static void kept_path(const char *root, const char *artist, char *out, size_t size) {
	char key[BIO_NAME_MAX], hash[MD5_HEX_LEN];
	deezer_name_key(artist, key, sizeof(key));
	md5_hex(key, strlen(key), hash);
	snprintf(out, size, "%s/" BIO_DIR "/%s.txt", root, hash);
}

static bool read_line(FILE *f, char *out, size_t size) {
	char line[512];
	if (!fgets(line, sizeof(line), f)) {
		return false;
	}
	line[strcspn(line, "\n")] = '\0';
	snprintf(out, size, "%.*s", (int)size - 1, line);
	return true;
}

bool artistbio_kept(const char *root, const char *artist, const char *language, artistbio_t *out, bool *fresh) {
	memset(out, 0, sizeof(*out));
	*fresh = false;
	char path[400], format[32], asked[8], person[8];
	kept_path(root, artist, path, sizeof(path));
	FILE *f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	bool ok = read_line(f, format, sizeof(format)) && strcmp(format, BIO_FORMAT) == 0 &&
			  read_line(f, asked, sizeof(asked)) && strcmp(asked, language) == 0 &&
			  read_line(f, out->site, sizeof(out->site)) && read_line(f, out->title, sizeof(out->title)) &&
			  read_line(f, out->summary, sizeof(out->summary)) && read_line(f, out->place, sizeof(out->place)) &&
			  read_line(f, out->from, sizeof(out->from)) && read_line(f, out->to, sizeof(out->to)) &&
			  read_line(f, person, sizeof(person));
	struct stat st;
	if (ok && fstat(fileno(f), &st) == 0) {
		out->person = person[0] == '1';
		out->text[fread(out->text, 1, sizeof(out->text) - 1, f)] = '\0';
		clean(out->text, true);
		// The clock may have been set since, in either direction.
		*fresh = labs((long)(time(NULL) - st.st_mtime)) < (out->text[0] ? BIO_KEEP_SECS : BIO_NONE_SECS);
	}
	fclose(f);
	if (!ok) {
		memset(out, 0, sizeof(*out));
	}
	return ok;
}

static void keep(const char *root, const char *artist, const char *language, const artistbio_t *bio) {
	char path[400], temp[410];
	kept_path(root, artist, path, sizeof(path));
	snprintf(temp, sizeof(temp), "%s.part", path);
	if (!usb_card_hold()) {
		return;
	}
	char dir[320];
	snprintf(dir, sizeof(dir), "%s/.local", root);
	mkdir(dir, 0777);
	snprintf(dir, sizeof(dir), "%s/" BIO_DIR, root);
	mkdir(dir, 0777);
	FILE *f = fopen(temp, "wb");
	if (f) {
		fprintf(f, BIO_FORMAT "\n%s\n%s\n%s\n%s\n%s\n%s\n%s\n%d\n%s", language, bio->site, bio->title, bio->summary,
				bio->place, bio->from, bio->to, bio->person, bio->text);
		file_put_in_place(f, temp, path);
	}
	usb_card_release();
}

// ---------------------------------------------------------------------------
// the services
// ---------------------------------------------------------------------------

// An album's title without what an edition of it adds: "Nevermind (Deluxe)".
static void album_key(const char *title, char *out, size_t size) {
	char plain[BIO_NAME_MAX];
	snprintf(plain, sizeof(plain), "%s", title);
	char *end = strpbrk(plain, "([");
	if (end && end > plain) {
		*end = '\0';
	}
	deezer_name_key(plain, out, size);
}

// The albums on the card, by album_key().
#define BIO_ALBUMS 64
typedef struct {
	char key[BIO_ALBUMS][96];
	int count;
} owned_t;

// How many of them are by the artist `id`; -1 for no answer.
static int albums_by(const char *id, const owned_t *owned, deezer_wait_t wait, void *user) {
	char address[sizeof(MB_RECORDS) + 40];
	snprintf(address, sizeof(address), MB_RECORDS, id);
	char *body = musicbrainz_ask(address, BIO_MAX_BYTES, wait, user);
	json_doc_t doc;
	int count = -1;
	if (body && json_parse(body, &doc)) {
		int list = json_get(&doc, json_root(&doc), "release-groups");
		bool counted[BIO_ALBUMS] = {false};
		count = list < 0 ? -1 : 0;
		for (int i = 0; i < json_len(&doc, list); i++) {
			char title[BIO_NAME_MAX], key[sizeof(owned->key[0])];
			if (!json_obj_str(&doc, json_at(&doc, list, i), "title", title, sizeof(title))) {
				continue;
			}
			album_key(title, key, sizeof(key));
			for (int a = 0; a < owned->count; a++) {
				if (!counted[a] && strcmp(key, owned->key[a]) == 0) {
					counted[a] = true;
					count++;
				}
			}
		}
		json_free(&doc);
	}
	free(body);
	return count;
}

// MusicBrainz's own number for `artist`.
static deezer_result_t find_id(const char *artist, char *const *albums, int album_count, char *id, size_t id_size,
							   deezer_wait_t wait, void *user) {
	char *body = musicbrainz_find(artist, 10, wait, user);
	json_doc_t doc;
	if (!body || !json_parse(body, &doc)) {
		free(body);
		return DEEZER_NETWORK;
	}
	char ids[BIO_NAMESAKES + 1][40], key[BIO_NAME_MAX];
	int count = 0;
	deezer_name_key(artist, key, sizeof(key));
	int list = json_get(&doc, json_root(&doc), "artists");
	// Those called that, or else those who go by it as well: Radiohead is also
	// another name of the band they were before.
	for (int also = 0; also < 2 && count == 0; also++) {
		for (int i = 0; i < json_len(&doc, list) && count <= BIO_NAMESAKES; i++) {
			int one = json_at(&doc, list, i);
			char name[BIO_NAME_MAX], called[BIO_NAME_MAX] = "";
			if (json_obj_str(&doc, one, "name", name, sizeof(name))) {
				deezer_name_key(name, called, sizeof(called));
			}
			if ((strcmp(called, key) == 0 || (also && musicbrainz_goes_by(&doc, one, key))) &&
				json_obj_str(&doc, one, "id", ids[count], sizeof(ids[0])) &&
				strspn(ids[count], "0123456789abcdef-") == strlen(ids[count])) {
				count++;
			}
		}
	}
	json_free(&doc);
	free(body);
	if (list < 0) {
		return DEEZER_NETWORK;
	}

	owned_t owned = {.count = 0};
	for (int i = 0; count > 1 && i < album_count && owned.count < BIO_ALBUMS; i++) {
		char *to = owned.key[owned.count];
		album_key(albums[i], to, sizeof(owned.key[0]));
		owned.count += to[0] != '\0';
	}
	int best = count == 1 ? 0 : -1, most = 0;
	for (int i = 0; owned.count && i < count && i < BIO_NAMESAKES; i++) {
		int have = albums_by(ids[i], &owned, wait, user);
		if (have < 0) {
			return DEEZER_NETWORK;
		}
		if (have >= most && have > 0) {
			best = have > most ? i : -1; // two with as many may be either
			most = have;
		}
	}
	if (best < 0) {
		return DEEZER_NOT_FOUND;
	}
	snprintf(id, id_size, "%s", ids[best]);
	return DEEZER_OK;
}

static void get_year(const json_doc_t *doc, int span, const char *key, char out[8]) {
	char date[16] = "";
	json_obj_str(doc, span, key, date, sizeof(date));
	bool year = strspn(date, "0123456789") == 4;
	snprintf(out, 8, "%.4s", year ? date : "");
}

// Where they are from, since when, and the number Wikidata has them under, ""
// for none.
static deezer_result_t read_artist(const char *id, artistbio_t *out, char *item, size_t item_size, deezer_wait_t wait,
								   void *user) {
	char address[sizeof(MB_ARTIST) + 40];
	snprintf(address, sizeof(address), MB_ARTIST, id);
	char *body = musicbrainz_ask(address, BIO_MAX_BYTES, wait, user);
	json_doc_t doc;
	if (!body || !json_parse(body, &doc)) {
		free(body);
		return DEEZER_NETWORK;
	}
	int root = json_root(&doc);
	char town[72], country[72], type[16] = "";
	get_clean(&doc, json_get(&doc, root, "begin-area"), "name", town, sizeof(town));
	get_clean(&doc, json_get(&doc, root, "area"), "name", country, sizeof(country));
	json_obj_str(&doc, root, "type", type, sizeof(type));
	out->person = strcmp(type, "Person") == 0;
	// A band is from the town in the country. A person may be from Manhattan and
	// count as an artist of Japan: the two do not go together then.
	if (town[0] && (out->person || strcmp(town, country) == 0)) {
		country[0] = '\0';
	}
	snprintf(out->place, sizeof(out->place), "%s%s%s", town, town[0] && country[0] ? ", " : "", country);
	int span = json_get(&doc, root, "life-span");
	get_year(&doc, span, "begin", out->from);
	get_year(&doc, span, "end", out->to);

	item[0] = '\0';
	int relations = json_get(&doc, root, "relations");
	for (int i = 0; i < json_len(&doc, relations) && !item[0]; i++) {
		int one = json_at(&doc, relations, i);
		char address_of[128];
		if (!json_obj_str(&doc, one, "type", type, sizeof(type)) || strcmp(type, "wikidata") != 0 ||
			!json_obj_str(&doc, json_get(&doc, one, "url"), "resource", address_of, sizeof(address_of))) {
			continue;
		}
		const char *number = strrchr(address_of, '/');
		if (number && number[1] == 'Q' && number[2] && strspn(number + 2, "0123456789") == strlen(number + 2)) {
			snprintf(item, item_size, "%s", number + 1);
		}
	}
	json_free(&doc);
	free(body);
	return DEEZER_OK;
}

// An answer of one of the Wikimedia sites. One that is none of theirs -- a
// hotspot's sign-in page, an error -- does not count.
static char *ask_wiki(const char *address, const char *must_have, json_doc_t *doc) {
	char *body = NULL;
	int status = 0;
	if (!http_get_ex(address, NULL, false, &body, NULL, BIO_MAX_BYTES, BIO_TIMEOUT_SECS, &status)) {
		return NULL;
	}
	if (json_parse(body, doc)) {
		if (json_get(doc, json_root(doc), must_have) >= 0) {
			return body;
		}
		json_free(doc);
	}
	free(body);
	return NULL;
}

// The names of the articles about `item`, in the language and in English.
static deezer_result_t read_titles(const char *item, const char *language, char titles[2][200]) {
	char address[sizeof(WIKIDATA) + 64], path[96];
	snprintf(address, sizeof(address), WIKIDATA, language, item);
	json_doc_t doc;
	char *body = ask_wiki(address, "entities", &doc);
	if (!body) {
		return DEEZER_NETWORK;
	}
	for (int i = 0; i < 2; i++) {
		snprintf(path, sizeof(path), "entities.%s.sitelinks.%swiki", item, i ? "en" : language);
		titles[i][0] = '\0';
		json_obj_str(&doc, json_path(&doc, json_root(&doc), path), "title", titles[i], sizeof(titles[i]));
	}
	json_free(&doc);
	free(body);
	return DEEZER_OK;
}

static deezer_result_t read_article(const char *language, const char *title, artistbio_t *out) {
	char encoded[3 * 200], address[sizeof(WIKIPEDIA) + sizeof(encoded) + 32];
	http_url_encode(title, encoded, sizeof(encoded));
	// The Chinese one is written in both scripts, and the interface in this.
	snprintf(address, sizeof(address), WIKIPEDIA, language, strcmp(language, "zh") ? "" : "&variant=zh-cn", encoded);
	json_doc_t doc;
	char *body = ask_wiki(address, "query", &doc);
	if (!body) {
		return DEEZER_NETWORK;
	}
	int page = json_path(&doc, json_root(&doc), "query.pages.0");
	out->text[0] = '\0';
	if (json_path(&doc, page, "pageprops.disambiguation") < 0) { // a list of everything called that
		json_obj_str(&doc, page, "extract", out->text, sizeof(out->text));
		clean(out->text, true);
	}
	if (out->text[0]) {
		get_clean(&doc, page, "description", out->summary, sizeof(out->summary));
		get_clean(&doc, page, "title", out->title, sizeof(out->title));
		snprintf(out->site, sizeof(out->site), "%s", language);
	}
	json_free(&doc);
	free(body);
	return out->text[0] ? DEEZER_OK : DEEZER_NOT_FOUND;
}

static deezer_result_t ask(const char *artist, const char *language, char *const *albums, int album_count,
						   artistbio_t *out, deezer_wait_t wait, void *user) {
	char id[40], item[24], titles[2][200];
	deezer_result_t result = find_id(artist, albums, album_count, id, sizeof(id), wait, user);
	if (result != DEEZER_OK) {
		return result;
	}
	result = read_artist(id, out, item, sizeof(item), wait, user);
	if (result != DEEZER_OK || !item[0]) {
		return result;
	}
	result = read_titles(item, language, titles);
	for (int i = 0; result == DEEZER_OK && i < 2 && !out->text[0]; i++) {
		if (titles[i][0] && (!i || strcmp(language, "en") != 0) &&
			read_article(i ? "en" : language, titles[i], out) == DEEZER_NETWORK) {
			result = DEEZER_NETWORK;
		}
	}
	return result;
}

deezer_result_t artistbio_ask(const char *root, const char *artist, const char *language, char *const *albums,
							  int album_count, artistbio_t *out, deezer_wait_t wait, void *user) {
	memset(out, 0, sizeof(*out));
	deezer_result_t result = ask(artist, language, albums, album_count, out, wait, user);
	if (result == DEEZER_OK || result == DEEZER_NOT_FOUND) {
		keep(root, artist, language, out);
	} else {
		memset(out, 0, sizeof(*out));
	}
	fprintf(stderr, "artistbio: '%s': %s\n", artist,
			result == DEEZER_NETWORK	 ? "no answer"
			: result == DEEZER_NOT_FOUND ? "unknown, or one of several"
			: out->text[0]				 ? "found"
										 : "no article");
	return result;
}
