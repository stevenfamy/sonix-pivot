// Artist photos: whether a name on Deezer is the one in the tag, and what is
// asked for. Answers come from here, not from the network.
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/core/json.c"
#include "src/system/library/deezer.c"
#include "src/system/library/theaudiodb.c"

#define MAX_SEARCHES 16
static const char BUSY[] = "503";
static const char *answers[MAX_SEARCHES]; // what each search in turn is told; NULL is no answer
static char asked[MAX_SEARCHES][512];
static int searches;
static int waits, patience; // how many waits before the song is skipped

static bool wait_a_bit(void *user) { return assert(user == &waits), ++waits <= patience; }

char *http_url_encode(const char *in, char *out, size_t size) { return snprintf(out, size, "%s", in), out; }

bool http_get_ex(const char *url, const char *headers, bool error_body, char **out, size_t *out_len, size_t limit,
				 int timeout, int *status) {
	(void)headers, (void)error_body, (void)limit, (void)timeout;
	assert(searches < MAX_SEARCHES);
	snprintf(asked[searches], sizeof asked[0], "%s", url);
	const char *answer = answers[searches++];
	*status = answer == BUSY ? 503 : answer ? 200 : 0;
	if (!answer || answer == BUSY) return false;
	*out = strdup(answer);
	if (out_len) *out_len = strlen(answer);
	return true;
}

static deezer_result_t look(const char *artist, const char *first, const char *second, char *url) {
	answers[0] = first, answers[1] = second, searches = 0;
	return deezer_artist_picture(artist, url, 256, NULL, NULL);
}

// The same for a name in another script, which MusicBrainz is asked about too.
static deezer_result_t look_mb(const char *artist, const char *deezer, const char *mb1, const char *mb2, const char *mb3, char *url) {
	answers[0] = deezer, answers[1] = mb1, answers[2] = mb2, answers[3] = mb3, searches = 0;
	waits = 0, patience = 99;
	return deezer_artist_picture(artist, url, 256, wait_a_bit, &waits);
}

static bool same(const char *a, const char *b) {
	char x[64], y[64];
	deezer_name_key(a, x, sizeof x);
	deezer_name_key(b, y, sizeof y);
	return !strcmp(x, y);
}

#define PIC(h) "https:\\/\\/cdn\\/images\\/artist\\/" h "\\/1000x1000.jpg"
#define ONE(name, fans, h) "{\"id\":1,\"name\":\"" name "\",\"picture_xl\":\"" PIC(h) "\",\"nb_fan\":" fans "}"

int main(void) {
	assert(sizeof LATIN == 0x180 - 0xC0 + 1);
	assert(same("Beyonce", "Beyoncé") && same("SIGUR RÓS", "Sigur Rós") && same("Beatles", "The Beatles"));
	assert(same("GUNS N ROSES", "Guns N’ Roses") && same("Earth, Wind and Fire", "Earth, Wind & Fire"));
	assert(same("Cafe\xCC\x81", "Café")); // the accent as a letter of its own
	assert(same("КИНО", "Кино") && same("宇多田ヒカル", "宇多田ヒカル"));
	assert(!same("Nirvana", "Nirvana (UK)") && !same("宇多田ヒカル", "山田花子"));
	assert(!same("!!!", "???") && !same("!!!", "")); // nothing but signs is still a name
	assert(same("Radiohead\xE2", "Radiohead\xE2")); // cut short in the middle of a quote
	char tiny[4];
	deezer_name_key("Radiohead", tiny, sizeof tiny);
	assert(!strcmp(tiny, "rad"));

	char url[256];
	// The one with the most listeners, of those called that.
	assert(look("Tulus", "{\"data\":[" ONE("Tulus", "474", "aa") "," ONE("Tulus", "49781", "bb") "," ONE("Bernadya", "999999", "cc") "]}", NULL, url) == DEEZER_OK);
	assert(!strcmp(url, "https://cdn/images/artist/bb/1000x1000.jpg") && searches == 1);

	// Somebody else, or nobody: no picture is better than the wrong one.
	assert(look("Radiohead", "{\"data\":[" ONE("Blur", "5", "aa") "]}", NULL, url) == DEEZER_NOT_FOUND);
	assert(look("Radiohead", "{\"data\":[],\"total\":0}", NULL, url) == DEEZER_NOT_FOUND && !url[0]);
	// Deezer's grey head, under both of its addresses.
	assert(look("Radiohead", "{\"data\":[" ONE("Radiohead", "5", "") "]}", NULL, url) == DEEZER_NOT_FOUND);
	assert(look("Radiohead", "{\"data\":[" ONE("Radiohead", "5", "d41d8cd98f00b204e9800998ecf8427e") "]}", NULL, url) == DEEZER_NOT_FOUND);

	// Not an answer: to be asked again another time.
	assert(look("Radiohead", NULL, NULL, url) == DEEZER_NETWORK);
	assert(look("Radiohead", "{\"error\":{\"code\":4,\"message\":\"Quota limit exceeded\"}}", NULL, url) == DEEZER_NETWORK);
	assert(look("Radiohead", "<html>sign in to this Wi-Fi", NULL, url) == DEEZER_NETWORK);

	// A guest is dropped only when the whole name finds nobody.
	const char *none = "{\"data\":[]}", *sza = "{\"data\":[" ONE("SZA", "5", "dd") "]}";
	assert(look("SZA feat. Travis Scott", none, sza, url) == DEEZER_OK && searches == 2);
	assert(strstr(asked[0], "q=SZA feat. Travis Scott") && !strcmp(strstr(asked[1], "q="), "q=SZA"));
	assert(look("SZA (ft. Travis Scott)", none, sza, url) == DEEZER_OK);
	assert(look("SZA; Travis Scott", none, sza, url) == DEEZER_OK);
	assert(look("SZA feat. Travis Scott", none, NULL, url) == DEEZER_NETWORK);
	// These are as often one band's name.
	assert(look("Hall & Oates", none, NULL, url) == DEEZER_NOT_FOUND && searches == 1);
	assert(look("Daft Punk", none, NULL, url) == DEEZER_NOT_FOUND && searches == 1);
	assert(look("", none, NULL, url) == DEEZER_NOT_FOUND && searches == 0);

	// Deezer has many under their Latin name only. MusicBrainz knows that name.
	assert(same("宇多田　ヒカル", "宇多田ヒカル")); // the wide space
	const char *utada = "{\"data\":[" ONE("Hikaru Utada", "42516", "aa") "," ONE("Hikaru Utada", "43", "bb") "," ONE("Ado", "999999", "cc") "]}";
	const char *mb_utada = "{\"artists\":[{\"score\":100,\"name\":\"宇多田ヒカル\",\"sort-name\":\"Utada, Hikaru\",\"aliases\":[{\"name\":\"Hikki\"}]},"
						   "{\"score\":60,\"name\":\"宇多田ヒカル\",\"sort-name\":\"Ado\"}]}";
	assert(look_mb("宇多田ヒカル", utada, mb_utada, NULL, NULL, url) == DEEZER_OK && strstr(url, "/aa/") && searches == 2);
	assert(strstr(asked[1], "https://musicbrainz.org/") && strstr(asked[1], "alias:\"宇多田ヒカル\""));
	// By an alias, on either side.
	const char *jay = "{\"data\":[" ONE("Jay Chou", "59162", "dd") "]}";
	const char *mb_jay = "{\"artists\":[{\"name\":\"周杰倫\",\"sort-name\":\"X\",\"aliases\":[{\"name\":\"周杰伦\"},{\"name\":\"Jay Chou\"}]}]}";
	assert(look_mb("周杰伦", jay, mb_jay, NULL, NULL, url) == DEEZER_OK && strstr(url, "/dd/"));
	// The very name, but without a photo; the other name has one.
	const char *kenshi = "{\"data\":[" ONE("米津玄師", "260", "") "," ONE("Kenshi Yonezu", "71183", "ee") "]}";
	const char *mb_kenshi = "{\"artists\":[{\"name\":\"米津玄師\",\"sort-name\":\"Yonezu, Kenshi\"}]}";
	assert(look_mb("米津玄師", kenshi, mb_kenshi, NULL, NULL, url) == DEEZER_OK && strstr(url, "/ee/"));
	// Deezer's own answer is enough when it has one.
	assert(look_mb("鄧麗君", "{\"data\":[" ONE("鄧麗君", "5", "ff") "]}", NULL, NULL, NULL, url) == DEEZER_OK && searches == 1);
	// One MusicBrainz only finds alike is somebody else, and so is one it does not know.
	assert(look_mb("张三", jay, "{\"artists\":[{\"name\":\"张三弥\",\"sort-name\":\"Chou, Jay\"}]}", NULL, NULL, url) == DEEZER_NOT_FOUND);
	assert(look_mb("张三", jay, "{\"artists\":[]}", NULL, NULL, url) == DEEZER_NOT_FOUND && !url[0]);
	// It is often busy: asked again after a while, but not for ever, and not
	// taken for Deezer or the Wi-Fi failing.
	assert(look_mb("周杰伦", jay, BUSY, BUSY, mb_jay, url) == DEEZER_OK && searches == 4 && waits == 2);
	for (int i = 0; i < MAX_SEARCHES; i++) answers[i] = i ? BUSY : jay;
	searches = waits = 0;
	assert(deezer_artist_picture("周杰伦", url, sizeof url, wait_a_bit, &waits) == DEEZER_ASK_AGAIN && !url[0]);
	assert(searches == 1 + MUSICBRAINZ_TRIES && waits == MUSICBRAINZ_TRIES - 1);
	searches = waits = 0, patience = 1; // the song is skipped
	assert(deezer_artist_picture("周杰伦", url, sizeof url, wait_a_bit, &waits) == DEEZER_ASK_AGAIN && searches == 3);
	assert(look_mb("周杰伦", jay, NULL, mb_jay, NULL, url) == DEEZER_ASK_AGAIN && searches == 2);
	assert(look_mb("周杰伦", jay, "<html>", NULL, NULL, url) == DEEZER_ASK_AGAIN);
	// Nobody on Deezer to choose from: nothing to ask it.
	assert(look_mb("周杰伦", none, NULL, NULL, NULL, url) == DEEZER_NOT_FOUND && searches == 1);
	// With a guest, only the artist is asked about.
	assert(look_mb("周杰伦 feat. 张三", none, jay, mb_jay, NULL, url) == DEEZER_OK && searches == 3);
	// A quote in the name must not end the search's.
	look_mb("周\"杰\\伦", jay, mb_jay, NULL, NULL, url);
	assert(strstr(asked[1], "alias:\"周 杰 伦\""));
	// Latin letters with accents are Latin.
	assert(look("Sơn Tùng M‐TP ế☆", jay, NULL, url) == DEEZER_NOT_FOUND && searches == 1);

	// All of those called that, to choose from: the best known first, and only as
	// many as there is room for.
	artist_picture_t list[3];
	int count = 9;
	const char *many = "{\"data\":[" ONE("Phoenix", "13", "aa") "," ONE("Blur", "999", "bb") "," ONE("Phoenix", "635100", "cc") ","
					   ONE("The Phoenix", "452", "dd") "," ONE("Phoenix", "1600", "") "," ONE("PHOENIX", "1364", "ee") "]}";
	answers[0] = many, searches = 0;
	assert(deezer_artist_pictures("Phoenix", list, 3, &count, NULL, NULL) == DEEZER_OK && count == 3);
	assert(strstr(list[0].url, "/cc/") && strstr(list[1].url, "/ee/") && strstr(list[2].url, "/dd/"));
	assert(!strcmp(list[2].name, "The Phoenix"));
	assert(!strcmp(list[0].preview, list[0].url)); // for want of a small one
	answers[0] = "{\"data\":[{\"name\":\"Phoenix\",\"picture_xl\":\"https://cdn/x\",\"picture_medium\":\"https://cdn/m\",\"nb_fan\":1}]}", searches = 0;
	assert(deezer_artist_pictures("Phoenix", list, 3, &count, NULL, NULL) == DEEZER_OK && count == 1);
	assert(!strcmp(list[0].url, "https://cdn/x") && !strcmp(list[0].preview, "https://cdn/m"));
	answers[0] = NULL, searches = 0;
	assert(deezer_artist_pictures("Phoenix", list, 3, &count, NULL, NULL) == DEEZER_NETWORK && count == 0);

	// TheAudioDB has several of one artist.
	const char *db = "{\"artists\":[{\"strArtist\":\"Phoenix\",\"strArtistThumb\":\"https://db/t.jpg\",\"strArtistFanart\":\"https://db/1.jpg\","
					 "\"strArtistFanart2\":null,\"strArtistFanart3\":\"\",\"strArtistFanart4\":\"http://db/4.jpg\",\"strArtistWideThumb\":\"https://db/w.jpg\"}]}";
	answers[0] = db, searches = 0;
	assert(audiodb_artist_pictures("The Phoenix", list, 3) == 3 && searches == 1);
	assert(!strcmp(list[0].url, "https://db/t.jpg") && !strcmp(list[0].preview, "https://db/t.jpg/small"));
	assert(!strcmp(list[1].url, "https://db/1.jpg") && !strcmp(list[2].url, "https://db/w.jpg"));
	assert(strstr(asked[0], "https://www.theaudiodb.com/") && strstr(asked[0], "s=The Phoenix"));
	answers[0] = db, searches = 0;
	assert(audiodb_artist_pictures("Phoenix", list, 1) == 1);
	// By another of the artist's names, but not somebody else's.
	const char *hikki = "{\"artists\":[{\"strArtist\":\"Hikaru Utada\",\"strArtistAlternate\":\"宇多田ヒカル, Utada\",\"strArtistThumb\":\"https://db/u.jpg\"}]}";
	answers[0] = hikki, searches = 0;
	assert(audiodb_artist_pictures("宇多田ヒカル", list, 3) == 1);
	answers[0] = hikki, searches = 0;
	assert(audiodb_artist_pictures("UTADA", list, 3) == 1);
	answers[0] = hikki, searches = 0;
	assert(audiodb_artist_pictures("Hikaru", list, 3) == 0);
	// Nobody of that name, no answer, and no name.
	answers[0] = "{\"artists\":null}", searches = 0;
	assert(audiodb_artist_pictures("Dewa 19", list, 3) == 0);
	answers[0] = NULL, searches = 0;
	assert(audiodb_artist_pictures("Dewa 19", list, 3) == -1);
	answers[0] = "<html>sign in", searches = 0;
	assert(audiodb_artist_pictures("Dewa 19", list, 3) == -1);
	searches = 0;
	assert(audiodb_artist_pictures("", list, 3) == 0 && searches == 0);

	puts("artistphoto ok");
	return 0;
}
