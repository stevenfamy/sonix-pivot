// Downloading all that is missing: what is asked for, what is kept, what is left
// alone afterwards, and how a run ends. The library and the network are in here.
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define sleep(secs) (slept += (int)(secs))
static int slept;

#include "src/system/core/json.c"
#include "src/system/library/lrclib.c"
#include "src/system/library/lyrics.c"

// In place of the headers that want LVGL or ALSA.
#define ARTISTPHOTO_H
#define GUI_H
#define AUDIO_H
#include "src/system/library/deezer.h"
bool artistphoto_missing(const char *artist, const char *track);
deezer_result_t artistphoto_download(const char *artist, deezer_wait_t wait, void *user);
bool gui_post(void (*cb)(void *), void *user);
double audio_file_duration(const char *path);
#include "src/system/library/fetchall.c"

static char root[256];
static bool offline, wifi_off, exported, own_words;
static char battery[8] = "80";

const char *storage_sd_root(void) { return root; }
bool storage_sd_ready(void) { return !exported; }
bool storage_sd_writable(void) { return true; }
static int holds;
bool usb_card_hold(void) { return !exported && ++holds; }
void usb_card_release(void) { holds--; }
char *read_battery_percent(void) { return battery; }
bool read_battery_charging(void) { return false; }
void wifi_get_status(wifi_status_t *out) { *out = (wifi_status_t){.state = offline || wifi_off ? WIFI_STATE_ON : WIFI_STATE_CONNECTED}; }
bool wifi_get_enabled(void) { return !wifi_off; }
void thread_be_background(const char *name) { (void)name; }
void thread_be_low_priority(const char *name) { (void)name; }
// A thousand times as fast.
static unsigned paused;
static int away_for; // the card is back after so many pauses
void deadline_in_ms(struct timespec *out, unsigned ms) {
	paused += ms;
	if (away_for && --away_for == 0) exported = false;
	clock_gettime(CLOCK_REALTIME, out);
	out->tv_nsec += (long)ms * 1000;
	out->tv_sec += out->tv_nsec / 1000000000;
	out->tv_nsec %= 1000000000;
}
double audio_file_duration(const char *path) { return strstr(path, "long") ? 5000 : 200.4; }
int cue_split_path(const char *path, char *out, size_t size) { return snprintf(out, size, "%s", path), strstr(path, ".cue?") ? 3 : 0; }
char *metadata_read_lyrics(const char *path) { return own_words && strstr(path, "two") ? strdup("words") : NULL; }
bool metadata_track_artist(void) { return false; }
bool metadata_various_artists(const char *name) { return strcmp(name, "Various Artists") == 0; }

static struct { const char *file, *title, *artist, *album_artist; } SONGS[] = {
	{"one", "One", "Ada", "Ada"}, {"two", "Two", "Ada; Bo", "Ada"}, {"three", "Three", "Cy", "Various Artists"},
	{"four", "Four", "Cy", "Cy"}, {"five", "Five", "Cy", "Cy"},		{"a.cue?track=3", "Six", "Cy", "Cy"},
};
enum { SONG_COUNT = 6 };
static const char *const ARTISTS[] = {"Ada", "Bo", "Cy", "Various Artists", "Di"};

void metadata_read(const char *path, song_metadata_t *out) {
	memset(out, 0, sizeof *out);
	for (int i = 0; i < SONG_COUNT; i++) {
		char file[64];
		snprintf(file, sizeof file, "/%s.flac", SONGS[i].file);
		if (strstr(path, file)) {
			strcpy(out->title, SONGS[i].title), strcpy(out->artist, SONGS[i].artist), strcpy(out->album_artist, SONGS[i].album_artist);
		}
	}
}

struct library_index { library_list_t kind; bool stale; };
static int scans; // so many lists are out of date as soon as they are open
library_index_t *library_index_open(library_list_t kind, library_filter_t filter, const char *value, library_order_t order, bool desc) {
	(void)filter, (void)value, (void)order, (void)desc;
	library_index_t *ix = malloc(sizeof *ix);
	ix->kind = kind;
	ix->stale = scans && scans--;
	return ix;
}
bool library_index_stale(const library_index_t *ix) { return ix->stale; }
void library_index_close(library_index_t *ix) { free(ix); }
int library_index_count(const library_index_t *ix) { return ix->kind == LIBRARY_LIST_TRACKS ? SONG_COUNT : 5; }
int library_index_window(const library_index_t *ix, int offset, int count, library_row_cb cb, void *user) {
	int n = 0;
	if (ix->stale) return 0;
	for (int i = offset; i < library_index_count(ix) && n < count; i++, n++) {
		char path[512];
		snprintf(path, sizeof path, "%s/%s%s", root, i < SONG_COUNT ? SONGS[i].file : "", strchr(SONGS[i].file, '?') ? "" : ".flac");
		if (!(ix->kind == LIBRARY_LIST_TRACKS ? cb(SONGS[i].title, path, SONGS[i].artist, user) : cb(ARTISTS[i], NULL, NULL, user))) break;
	}
	return n;
}
int library_for_each(library_list_t kind, library_filter_t filter, const char *value, library_row_cb cb, void *user) {
	assert(kind == LIBRARY_LIST_TRACKS && filter == LIBRARY_FILTER_ALBUM_ARTIST);
	return cb("x", strcmp(value, "Di") == 0 ? "/own/x.flac" : "/x.flac", "", user), 0;
}

// Ada has a photo, Di one of the user's own; Cy is not known to Deezer.
static bool got_bo;
bool artistphoto_missing(const char *artist, const char *track) {
	if (strcmp(artist, "Ada") == 0 || (got_bo && strcmp(artist, "Bo") == 0)) return false;
	return !(track && strstr(track, "/own/"));
}
deezer_result_t artistphoto_download(const char *artist, deezer_wait_t wait, void *user) {
	assert(wait(user));
	if (strcmp(artist, "Bo") == 0) return got_bo = true, DEEZER_OK;
	assert(strcmp(artist, "Cy") == 0);
	return DEEZER_NOT_FOUND;
}

// LRCLIB. `silent` questions get no answer, the first after `wait_secs`.
static char asked[64][512];
static _Atomic int questions;
static int silent, wait_secs;
static _Atomic bool hang, swap;
int http_last_retry_after(void) { return wait_secs; }
const char *http_last_error(void) { return NULL; }
char *http_url_encode(const char *in, char *out, size_t size) { return snprintf(out, size, "%s", in), out; }
bool http_get_ex(const char *url, const char *headers, bool error_body, char **out, size_t *out_len, size_t limit, int timeout, int *code) {
	(void)headers, (void)error_body, (void)out_len, (void)limit, (void)timeout;
	assert(questions < 64 && holds == 0); // the computer never waits for the network
	snprintf(asked[questions++], sizeof asked[0], "%s", url);
	while (hang) usleep(1000);
	if (swap) swap = false, away_for = 1, exported = true;
	if (silent) return silent--, *code = wait_secs ? 429 : 0, false;
	const char *answer = strstr(url, "track_name=One&") ? "{\"trackName\":\"One\",\"syncedLyrics\":\"[00:01.00]la\",\"plainLyrics\":\"la\",\"duration\":200}"
						 : strstr(url, "Two&artist_name=Ada&") ? "{\"trackName\":\"Two\",\"syncedLyrics\":null,\"plainLyrics\":\"lo\"}"
						 : strstr(url, "=Three&") ? "{\"trackName\":\"Three\",\"instrumental\":true,\"plainLyrics\":null}" : NULL;
	if (strstr(url, "=Five&")) return *code = 200, *out = strdup("<html>sign in"), true;
	if (!answer) return *code = 404, false;
	return *code = 200, *out = strdup(answer), true;
}

static int told;
bool gui_post(void (*cb)(void *), void *user) { return cb(user), true; }
static void ended(void *kind) { (void)kind, told++; }

static fetchall_status_t finish(fetchall_kind_t kind) {
	fetchall_status_t s;
	while (fetchall_busy()) usleep(1000);
	fetchall_status(kind, &s);
	assert(s.state == FETCHALL_IDLE && holds == 0);
	return s;
}
static fetchall_status_t go(fetchall_kind_t kind) {
	questions = 0, paused = 0, told = 0;
	fetchall_start(kind);
	return finish(kind);
}
static int count(fetchall_kind_t kind) {
	fetchall_status_t s;
	fetchall_count();
	for (bool on = true; on; usleep(1000)) pthread_mutex_lock(&lock), on = counting, pthread_mutex_unlock(&lock);
	fetchall_status(kind, &s);
	return s.missing;
}
static void put(const char *name, const char *text) {
	char path[512];
	snprintf(path, sizeof path, "%s/%s", root, name);
	FILE *f = fopen(path, "w");
	fputs(text, f), fclose(f);
}
static bool holds_text(const char *name, const char *want) {
	char path[512], got[64] = "";
	snprintf(path, sizeof path, "%s/%s", root, name);
	FILE *f = fopen(path, "r");
	if (!f) return false;
	size_t n = fread(got, 1, sizeof got - 1, f);
	got[n] = '\0', fclose(f);
	return strcmp(got, want) == 0;
}
static void drop(const char *name) {
	char path[512];
	snprintf(path, sizeof path, "%s/%s", root, name);
	unlink(path);
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(root, sizeof root, "%s", argv[1]);
	char dir[300];
	snprintf(dir, sizeof dir, "%s/.local", root), mkdir(dir, 0777);
	const char *files[] = {"one.flac", "two.flac", "three.flac", "four.flac", "five.flac"};
	for (int i = 0; i < 5; i++) put(files[i], "");
	fetchall_set_ended(ended);

	// Words by the title, or as text, are words; a track of a sheet is left out.
	put("Five.lrc", "x");
	assert(count(FETCHALL_LYRICS) == 4 && count(FETCHALL_PHOTOS) == 2);

	fetchall_status_t s = go(FETCHALL_LYRICS);
	assert(s.end == FETCHALL_DONE && s.todo == 4 && s.done == 4 && s.saved == 2 && s.missing == 0 && told == 1);
	assert(holds_text("one.lrc", "[00:01.00]la\n") && holds_text("two.lrc", "lo\n") && holds_text("Five.lrc", "x"));
	assert(strstr(asked[0], "/get?track_name=One&artist_name=Ada&duration=200"));
	assert(strstr(asked[1], "artist_name=Ada; Bo") && strstr(asked[2], "artist_name=Ada&") && questions == 5);
	assert(s.recent_count == 4 && !strcmp(s.recent[0].name, "Four") && s.recent[0].result == FETCHALL_NOT_FOUND);
	assert(s.recent[1].result == FETCHALL_INSTRUMENTAL && s.recent[2].result == FETCHALL_SAVED_PLAIN && s.recent[3].result == FETCHALL_SAVED);

	// Nothing is asked twice; new tags, or a month, and it is.
	s = go(FETCHALL_LYRICS);
	assert(s.end == FETCHALL_DONE && s.todo == 0 && questions == 0);
	SONGS[3].title = "Four again";
	assert(count(FETCHALL_LYRICS) == 1);
	SONGS[3].title = "Four";
	drop("two.lrc"), own_words = true;
	s = go(FETCHALL_LYRICS);
	assert(s.done == 1 && s.recent[0].result == FETCHALL_IN_FILE && questions == 0 && s.saved == 0);
	put(".local/lyrics.none", "1000 0000000000000000\nrubbish\n");
	assert(count(FETCHALL_LYRICS) == 3);

	// No answer: the same song again after a while, for as long as LRCLIB says.
	drop("one.lrc");
	silent = 1, wait_secs = 90;
	s = go(FETCHALL_LYRICS);
	assert(s.end == FETCHALL_DONE && s.done == 4 && s.saved == 1 && paused >= 93000 && paused < 110000 && holds_text("one.lrc", "[00:01.00]la\n"));
	assert(strstr(asked[0], "=One&") && strstr(asked[1], "=One&"));
	wait_secs = 0;

	// It gives up when there never is one, and a page that is no record is none.
	drop("Five.lrc");
	s = go(FETCHALL_LYRICS);
	assert(s.end == FETCHALL_NO_ANSWER && s.done == 0 && s.missing == 1 && s.recent_count == 0 && told == 1);
	assert(count(FETCHALL_LYRICS) == 1); // and nothing was noted against the song

	// A scan starts the list again; another card in the slot is not the same run.
	scans = 2;
	assert(count(FETCHALL_LYRICS) == 1);
	scans = 1, s = go(FETCHALL_LYRICS), assert(s.end == FETCHALL_NO_ANSWER && s.todo == 1);
	silent = 1, wait_secs = 90, swap = true, s = go(FETCHALL_LYRICS);
	assert(s.end == FETCHALL_NO_CARD && questions == 1), exported = false, away_for = wait_secs = 0;

	// What ends a run before it asks anything.
	wifi_off = true, s = go(FETCHALL_LYRICS), assert(s.end == FETCHALL_NO_WIFI && !questions), wifi_off = false;
	offline = true, s = go(FETCHALL_LYRICS), assert(s.end == FETCHALL_NO_WIFI && !questions), offline = false;
	exported = true, s = go(FETCHALL_LYRICS), assert(s.end == FETCHALL_NO_CARD && !questions), exported = false;
	strcpy(battery, "9"), s = go(FETCHALL_LYRICS), assert(s.end == FETCHALL_BATTERY && !questions), strcpy(battery, "!!");

	// Stopped at once for whoever looks; the photos wait for their turn.
	questions = told = 0, hang = true;
	fetchall_start(FETCHALL_LYRICS);
	while (!questions) usleep(1000);
	fetchall_start(FETCHALL_PHOTOS);
	fetchall_status(FETCHALL_PHOTOS, &s);
	assert(s.state == FETCHALL_QUEUED);
	fetchall_stop(FETCHALL_LYRICS);
	fetchall_status(FETCHALL_LYRICS, &s);
	assert(s.state == FETCHALL_IDLE && s.end == FETCHALL_STOPPED);
	hang = false;
	s = finish(FETCHALL_PHOTOS);
	assert(s.end == FETCHALL_DONE && s.done == 2 && s.saved == 1 && got_bo && told == 1);
	fetchall_status(FETCHALL_LYRICS, &s);
	assert(s.end == FETCHALL_STOPPED && s.recent_count == 0);
	puts("fetchall: all passed");
	return 0;
}
