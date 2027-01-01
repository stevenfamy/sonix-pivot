// Album covers from Deezer: which record on Deezer is the one on the card, and
// what is asked for. Answers come from here, not from the network.
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/core/json.c"
#include "src/system/library/deezer.c"

#define MAX_SEARCHES 16
static const char *answers[MAX_SEARCHES];
static char asked[MAX_SEARCHES][1024];
static int searches;

char *http_url_encode(const char *in, char *out, size_t size) { return snprintf(out, size, "%s", in), out; }

bool http_get_ex(const char *url, const char *headers, bool error_body, char **out, size_t *out_len, size_t limit,
				 int timeout, int *status) {
	(void)headers, (void)error_body, (void)limit, (void)timeout, (void)out_len;
	assert(searches < MAX_SEARCHES);
	snprintf(asked[searches], sizeof asked[0], "%s", url);
	const char *answer = answers[searches++];
	*status = answer ? 200 : 0;
	if (!answer) return false;
	*out = strdup(answer);
	return true;
}

static bool same(const char *a, const char *b) {
	bool exact, back;
	bool yes = same_album(a, b, &exact);
	assert(yes == same_album(b, a, &back) && (!yes || exact == back));
	return yes;
}

static char url[256];
static deezer_result_t look(const char *artist, const char *album, int songs, const char *first, const char *second, const char *third) {
	answers[0] = first, answers[1] = second, answers[2] = third, searches = 0;
	deezer_result_t result = deezer_album_cover(artist, album, songs, url, sizeof url, NULL, NULL);
	assert((result == DEEZER_OK) == (url[0] != '\0'));
	return result;
}
// The same, for which picture; "" for none.
static const char *cover(const char *artist, const char *album, int songs, const char *answer) {
	static char id[40];
	id[0] = '\0';
	deezer_result_t result = look(artist, album, songs, answer, NULL, NULL);
	assert(searches == 1);
	if (result == DEEZER_OK) sscanf(url, "https://cdn/images/cover/%39[^/]", id);
	return id;
}
#define IS(got, want) assert(strcmp(got, want) == 0)

// As Deezer answers, without what is not read.
#define ALBUM(title, by, songs, h)                                                                                     \
	"{\"id\":1,\"title\":\"" title "\",\"cover_xl\":\"https:\\/\\/cdn\\/images\\/cover\\/" h                           \
	"\\/1000x1000-000000-80-0-0.jpg\",\"md5_image\":\"" h "\",\"nb_tracks\":" songs                                     \
	",\"record_type\":\"album\",\"artist\":{\"id\":2,\"name\":\"" by "\",\"picture_xl\":\"https:\\/\\/cdn\\/no.jpg\"}}"
#define DATA(x) "{\"data\":[" x "],\"total\":9}"

int main(void) {
	// The edition and the disc may be missing on one side, or differ.
	assert(same("OK Computer", "OK Computer") && same("ok computer", "OK Computer!"));
	assert(same("Rumours (Deluxe Edition)", "Rumours") && same("Rumours [Remastered]", "Rumours (2004 Remaster)"));
	assert(same("Rumours - Remastered 2011", "Rumours") && same("Rumours \xE2\x80\x93 Deluxe Edition", "Rumours"));
	assert(same("Thriller 25th Anniversary", "Thriller 25th Anniversary") && same("Thriller (25th Anniversary Edition)", "Thriller"));
	assert(same("Nevermind (Deluxe Edition) [2011 Remaster]", "Nevermind") && same("Red (Collector's Edition)", "Red"));
	assert(same("The Wall (Disc 1)", "The Wall") && same("The Wall CD2", "The Wall") && same("The Wall - Disc 2", "Wall"));
	assert(same("The Wall [CD 1] (Remastered)", "The Wall") && same("The Wall, Disc 1", "The Wall"));
	assert(same("Björk (2CD Deluxe Edition)", "Bjork") && same("1989", "1989 (Deluxe)"));
	// Everything else is another record.
	assert(!same("Unplugged", "Unplugged (Live)") && !same("Rumours", "Rumours Live") && !same("Rumours", "Rumours (Live Edition)"));
	assert(!same("Red", "Red (Taylor's Version)") && !same("1989 (Deluxe)", "1989 (Taylor's Version) [Deluxe]"));
	assert(!same("Greatest Hits", "Greatest Hits II") && !same("Weezer", "Weezer (Green Album)") && !same("Discovery", "Disc"));
	assert(!same("Now 50", "Now 51") && !same("Now 50 CD1", "Now 51 CD1") && !same("Chicago", "Chicago 2"));
	assert(!same("Frozen (Original Score)", "Frozen") && !same("Hits (1999)", "Hits") && !same("X (Acoustic Version)", "X"));
	assert(!same("Abba CD", "Abba") && !same("MABCD 2", "MAB") && !same("", "") && !same("Kid A", "Kid A Mnesia"));
	// Nothing but signs, which a key leaves out.
	assert(same("÷", "÷ (Deluxe)") && !same("÷ (Deluxe)", "+ (Deluxe)") && !same("÷", "×") && !same("+ (Live)", "= (Live)"));
	assert(same("(Deluxe Edition)", "(Deluxe Edition)") && !same("(Deluxe Edition)", "(Remastered)"));
	// Other scripts, by every letter.
	assert(same("夜明けの歌", "夜明けの歌 (Deluxe Edition)") && !same("夜明けの歌", "夜明けの唄"));
	assert(same("รักแรกพบ", "รักแรกพบ [Remastered]") && !same("รักแรกพบ", "รักแรก"));
	assert(!same("夜明けの歌 (初回限定盤)", "夜明けの歌")); // has a sleeve of its own

	// What Deezer said on 2027-01-01 to Queen's "Greatest Hits", in its order.
	const char *queen = DATA(ALBUM("Greatest Hits II", "Queen", "17", "9a") "," ALBUM("Greatest Hits", "Queen", "17", "38") ","
		ALBUM("Greatest Hits", "Foo Fighters", "16", "26") "," ALBUM("Greatest Hits III", "Queen", "17", "ab") ","
		ALBUM("Greatest Hits", "Queensr\\u00ffche", "16", "a1") "," ALBUM("Queen Greatest Hits", "The Bohemian Champions", "17", "3f"));
	IS(cover("Queen", "Greatest Hits", 17, queen), "38");
	assert(strstr(asked[0], "/search/album?limit=25&q=artist:\"Queen\" album:\"Greatest Hits\""));
	IS(cover("Queen", "Greatest Hits (Remastered)", 3, queen), "38"); // only one is called so
	IS(cover("Foo Fighters", "Greatest Hits", 17, queen), "26");
	IS(cover("Queensryche", "Greatest Hits", 16, queen), "a1");
	IS(cover("Blur", "Greatest Hits", 17, queen), "");
	IS(cover("Queen", "Greatest Hits III", 17, queen), "ab");

	// Two of one name by one artist: the number of songs has to say which.
	const char *petty = DATA(ALBUM("Greatest Hits", "Tom Petty", "18", "93") "," ALBUM("Greatest Hits", "Tom Petty", "25", "08"));
	IS(cover("Tom Petty", "Greatest Hits", 25, petty), "08");
	IS(cover("Tom Petty", "Greatest Hits", 7, petty), "");
	const char *weezer = DATA(ALBUM("Weezer", "Weezer", "10", "b1") "," ALBUM("Weezer", "Weezer", "10", "9e") "," ALBUM("Weezer", "Weezer", "13", "ed"));
	IS(cover("Weezer", "Weezer", 10, weezer), ""); // blue or green
	IS(cover("Weezer", "Weezer", 13, weezer), "ed");
	IS(cover("Weezer", "Weezer", 12, weezer), "");
	IS(cover("Weezer", "Weezer", 9, DATA(ALBUM("Weezer", "Weezer", "10", "b1") "," ALBUM("Weezer", "Weezer", "10", "b1"))), "b1");
	// Of an ordinary album's editions the one with as many songs, else a whole
	// one rather than the single, else the same words.
	const char *bad = DATA(ALBUM("Bad", "Michael Jackson", "1", "51") "," ALBUM("Bad (Remastered)", "Michael Jackson", "11", "ba") ","
		ALBUM("Bad 25th Anniversary", "Michael Jackson", "27", "25"));
	IS(cover("Michael Jackson", "Bad", 11, bad), "ba");
	IS(cover("Michael Jackson", "Bad", 4, bad), "ba");
	IS(cover("Michael Jackson", "Bad", 1, bad), "51");
	IS(cover("Michael Jackson", "Bad", 30, bad), "ba");
	const char *live = DATA(ALBUM("Alive (Live)", "Ada", "9", "11") "," ALBUM("Alive", "Ada", "8", "22"));
	IS(cover("Ada", "Alive", 9, live), "22");
	IS(cover("Ada", "Alive (Live)", 8, live), "11");
	IS(cover("The Ada", "alive (Deluxe Edition)", 8, live), "22");

	// By several: the title and the number of songs, and no second one.
	const char *now = DATA(ALBUM("Love Songs", "Elton John", "20", "e1") "," ALBUM("Love Songs", "Various Artists", "20", "aa") ","
		ALBUM("Love Songs", "Various Artists", "40", "bb"));
	IS(cover(NULL, "Love Songs", 20, now), "aa");
	assert(strstr(asked[0], "q=album:\"Love Songs\""));
	IS(cover(NULL, "Love Songs", 21, now), "");
	IS(cover(NULL, "Love Songs", 20, DATA(ALBUM("Love Songs", "Various Artists", "20", "aa") "," ALBUM("Love Songs", "VA", "20", "bb"))), "");
	IS(cover("Elton John", "Love Songs", 20, now), "e1");

	// Guests in the artist's tag; quotes, which end a search.
	IS(cover("Ada feat. Bo", "Alive", 8, live), "22");
	assert(strstr(asked[0], "artist:\"Ada\" "));
	IS(cover("Ada", "Ali\"ve", 8, live), "22");
	assert(strstr(asked[0], "album:\"Ali ve\""));
	look("Ada", "Alive (Deluxe Edition) [2011 Remaster]", 8, live, NULL, NULL);
	assert(strstr(asked[0], "album:\"Alive\"")); // Deezer's may lack the words

	// No cover there, no answer, something else.
	IS(cover("Ada", "Alive", 8, DATA(ALBUM("Alive", "Ada", "8", "d41d8cd98f00b204e9800998ecf8427e") "," ALBUM("Alive", "Ada", "8", ""))), "");
	IS(cover("Ada", "Alive", 8, DATA("")), "");
	IS(cover("Ada", "Alive", 8, DATA("{\"title\":\"Alive\"},{\"title\":7,\"artist\":[]},{\"title\":\"Alive\",\"artist\":\"Ada\"},3,null")), "");
	assert(look("Ada", "Alive", 8, NULL, NULL, NULL) == DEEZER_NETWORK);
	assert(look("Ada", "Alive", 8, "<html>sign in", NULL, NULL) == DEEZER_NETWORK);
	assert(look("Ada", "Alive", 8, "{\"error\":{\"code\":4,\"message\":\"Quota limit exceeded\"}}", NULL, NULL) == DEEZER_NETWORK);
	assert(look("", "Alive", 8, NULL, NULL, NULL) == DEEZER_NOT_FOUND && look("Ada", "", 8, NULL, NULL, NULL) == DEEZER_NOT_FOUND && !searches);

	// An artist Deezer has in Latin letters: by the title, and then the name has
	// to be one MusicBrainz knows.
	const char *dawn = DATA(ALBUM("夜明けの歌", "Ado", "8", "99") "," ALBUM("夜明けの歌", "Hanako Yamada", "8", "77"));
	const char *mb = "{\"artists\":[{\"name\":\"山田花子\",\"sort-name\":\"Yamada, Hanako\"}]}";
	assert(look("山田花子", "夜明けの歌", 8, DATA(""), dawn, mb) == DEEZER_OK && strstr(url, "/77/") && searches == 3);
	assert(strstr(asked[1], "q=album:\"夜明けの歌\"") && strstr(asked[2], "https://musicbrainz.org/"));
	assert(look("山田花子", "夜明けの歌", 8, dawn, mb, NULL) == DEEZER_OK && strstr(url, "/77/") && searches == 2);
	assert(look("山田花子", "夜明けの歌", 8, DATA(ALBUM("夜明けの歌", "山田花子", "8", "66")), NULL, NULL) == DEEZER_OK && searches == 1);
	assert(look("山田花子", "夜明けの歌", 8, DATA(""), DATA(""), NULL) == DEEZER_NOT_FOUND && searches == 2);
	assert(look("山田花子", "夜明けの歌", 8, DATA(""), dawn, "{\"artists\":[]}") == DEEZER_NOT_FOUND);
	assert(look("山田花子", "夜明けの歌", 8, DATA(""), dawn, NULL) == DEEZER_ASK_AGAIN);
	const char *thai = DATA(ALBUM("รักแรกพบ", "Palmy", "10", "44"));
	assert(look("ปาล์มมี่", "รักแรกพบ", 10, thai, "{\"artists\":[{\"name\":\"ปาล์มมี่\",\"sort-name\":\"Palmy\"}]}", NULL) == DEEZER_OK && strstr(url, "/44/"));
	assert(look("ปาล์มมี่", "รักแรก", 10, thai, thai, NULL) == DEEZER_NOT_FOUND && searches == 2);

	puts("albumcover: all passed");
	return 0;
}
