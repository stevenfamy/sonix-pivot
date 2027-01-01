// Where a cover is saved, and where it must not be: on a card in a folder of this
// computer. The library, Deezer and the pictures in songs are in here.
#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>

// In place of the headers that want LVGL.
#define COVER_H
#define PLAYER_H
#define GUI_H
#define GUI_HOMEPANEL_H
#define MEDIALIST_H
#define PLAYLISTPAGE_H
#include <stdbool.h>
#include <stddef.h>
typedef struct { void *pixels; } cover_image_t;
typedef enum { COVER_FIT_CONTAIN, COVER_FIT_COVER } cover_fit_t;
bool cover_load_image_memory(const void *data, size_t size, int w, int h, cover_fit_t fit, cover_image_t *out);
void cover_free(cover_image_t *image);
bool cover_has_picture(const char *path);
int cover_album_thumb(const char *path, cover_image_t *out);
bool gui_post(void (*cb)(void *), void *user);
void medialist_covers_added(void);
void playlistpage_covers_added(void);
void homepanel_covers_added(void);
void player_cover_added(const char *folder);

#include "src/gui/nowplaying/albumcover.c"
#include "src/system/library/jpeginfo.c"

static char root[256];
static bool gone;
static int holds, shown;
const char *storage_sd_root(void) { return root; }
bool storage_sd_ready(void) { return !gone; }
bool usb_card_hold(void) { return !gone && ++holds; }
void usb_card_release(void) { holds--; }
bool gui_post(void (*cb)(void *), void *user) { return cb(user), true; }
void medialist_covers_added(void) { shown++; }
void playlistpage_covers_added(void) {}
void homepanel_covers_added(void) {}
void player_cover_added(const char *folder) { assert(strncmp(folder, root, strlen(root)) == 0); }
void cover_free(cover_image_t *image) { image->pixels = NULL; }
int cover_album_thumb(const char *path, cover_image_t *out) { return assert(path && !out), 0; }
int cue_split_path(const char *path, char *out, size_t size) { return snprintf(out, size, "%.*s", (int)strcspn(path, "?"), path), strchr(path, '?') ? 1 : 0; }
bool metadata_various_artists(const char *name) { return strcmp(name, "Various Artists") == 0; }
void library_album_title(const char *value, char *out, size_t size) { snprintf(out, size, "%.*s", (int)strcspn(value, "\x1f"), value); }
void deezer_name_key(const char *name, char *out, size_t size) { // lower case letters will do here
	size_t n = 0;
	for (; *name && n + 1 < size; name++) if (*name != ' ') out[n++] = (char)(*name | 0x20);
	out[n] = '\0';
}

// The songs on the card: "folder/file", the album, artist and album artist.
static struct { const char *file, *album, *artist, *credit; int disc, track; bool picture; } songs[] = {
	{"Ada/One/1.mp3", "One", "Ada", "Ada", 1, 1, false}, {"Ada/One/2.mp3", "One", "Ada", "Ada", 1, 9, false},
	{"Ada/Two/CD1/1.mp3", "Two", "Ada", "Ada", 1, 1, false}, {"Ada/Two/CD1/2.mp3", "Two", "Ada", "Ada", 1, 2, false},
	{"Ada/Two/CD2/1.mp3", "Two", "Ada", "Ada", 2, 3, false},
	{"Mixed/a.mp3", "Three", "Ada", "Ada", 1, 1, false}, {"Mixed/b.mp3", "Four", "Ada", "Ada", 1, 1, false},
	{"root.mp3", "Five", "Ada", "Ada", 1, 1, false},
	{"Ada/Six/1.mp3", "Six", "Ada", "Ada", 1, 1, false}, {"Ada/Six/2.mp3", "Six", "Ada", "Ada", 1, 2, true},
	{"Hits/1.mp3", "Hits", "Ada", "Various Artists", 1, 1, false}, {"Hits/2.mp3", "Hits", "Bo", "Various Artists", 1, 2, false},
	{"Tape/1.mp3", "Tape", "Ada", "", 1, 1, false}, {"Tape/2.mp3", "Tape", "Bo", "", 1, 2, false},
	{"Guest/1.mp3", "Guest", "Ada Bo", "", 1, 1, false}, {"Guest/2.mp3", "Guest", "Ada", "", 1, 2, false},
	// The library joined two albums of one name, each in its own folder.
	{"Ada/Live/1.mp3", "Live", "Ada", "Ada", 1, 1, false}, {"Bo/Live/1.mp3", "Live", "Bo", "Bo", 1, 1, false},
	{"Cue/a.cue?1", "Sheet", "Ada", "Ada", 1, 1, false}, {"Cue/a.cue?2", "Sheet", "Ada", "Ada", 1, 2, false},
	{"Lost/1.mp3", "Unknown album", "Ada", "Ada", 1, 1, false},
};
enum { SONGS = sizeof songs / sizeof *songs };

static bool of(int i, const char *album) { size_t n = strcspn(album, "\x1f"); return strlen(songs[i].album) == n && !strncmp(songs[i].album, album, n); }
int library_for_each(library_list_t kind, library_filter_t filter, const char *value, library_row_cb cb, void *user) {
	assert(kind == LIBRARY_LIST_TRACKS && filter == LIBRARY_FILTER_ALBUM);
	char path[600];
	for (int i = 0; i < SONGS; i++) {
		snprintf(path, sizeof path, "%s/%s", root, songs[i].file);
		if (of(i, value) && !cb("title", path, songs[i].artist, user)) break;
	}
	return 0;
}
int library_folder_tracks(const char *folder) {
	int n = 0;
	for (int i = 0; i < SONGS; i++) {
		char path[600];
		snprintf(path, sizeof path, "%s/%.*s", root, (int)(strrchr(songs[i].file, '/') ? strrchr(songs[i].file, '/') - songs[i].file : 0), songs[i].file);
		n += strcmp(path, folder) == 0;
	}
	return n;
}
int library_album_places(const char *album, uint16_t *disc, uint16_t *track, int max) {
	int n = 0;
	for (int i = 0; i < SONGS && n < max; i++) if (of(i, album)) disc[n] = (uint16_t)songs[i].disc, track[n++] = (uint16_t)songs[i].track;
	return n;
}
void metadata_read(const char *path, song_metadata_t *out) {
	memset(out, 0, sizeof *out);
	for (int i = 0; i < SONGS; i++) if (strstr(path, songs[i].file)) strcpy(out->album_artist, songs[i].credit);
}
bool cover_has_picture(const char *path) {
	char folder[600];
	for (int i = 0; i < SONGS; i++) if (songs[i].picture && strstr(path, songs[i].file)) return true;
	snprintf(folder, sizeof folder, "%.*s", (int)(strrchr(path, '/') - path), path);
	DIR *dir = opendir(folder);
	bool found = false;
	for (struct dirent *e; dir && (e = readdir(dir));) found |= !strcasecmp(e->d_name, "cover.jpg") || !strcasecmp(e->d_name, "folder.png");
	if (dir) closedir(dir);
	return found;
}

// Deezer, its picture, and what happens to the card while it is asked.
static char by[256], title[256], picture[3000];
static int size, http_status = 200, asked;
static size_t picture_len;
static bool undecodable;
static deezer_result_t answer = DEEZER_OK;
static void (*meanwhile)(void);
deezer_result_t deezer_album_cover(const char *artist, const char *album, int count, char *url, size_t url_size, deezer_wait_t wait, void *user) {
	(void)wait, (void)user;
	assert(holds == 0);
	asked++, size = count, snprintf(by, sizeof by, "%s", artist ? artist : "(several)"), snprintf(title, sizeof title, "%s", album);
	snprintf(url, url_size, "https://x/y.jpg");
	return answer;
}
bool http_get_ex(const char *url, const char *headers, bool error_body, char **out, size_t *len, size_t limit, int timeout, int *status) {
	(void)url, (void)headers, (void)error_body, (void)timeout;
	assert(holds == 0 && picture_len < limit);
	if (meanwhile) meanwhile(), meanwhile = NULL;
	*status = http_status;
	if (http_status != 200) return false;
	*out = malloc(picture_len), memcpy(*out, picture, picture_len), *len = picture_len;
	return true;
}
bool cover_load_image_memory(const void *data, size_t n, int w, int h, cover_fit_t fit, cover_image_t *out) {
	(void)data, (void)n, (void)w, (void)h, (void)fit;
	return out->pixels = NULL, !undecodable;
}

static void draw(int side) { // as much of a JPEG as is looked at
	const unsigned char head[] = {0xFF, 0xD8, 0xFF, 0xC0, 0, 17, 8, (unsigned char)(side >> 8), (unsigned char)side, (unsigned char)(side >> 8), (unsigned char)side, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1};
	memset(picture, 7, sizeof picture), memcpy(picture, head, sizeof head);
	picture_len = sizeof picture, memcpy(picture + picture_len - 2, "\xFF\xD9", 2);
}
static char *at(const char *name) { static char path[2][600]; static int i; return i ^= 1, snprintf(path[i], sizeof path[i], "%s/%s", root, name), path[i]; } // two at a time
static long length(const char *name) { struct stat st; return stat(at(name), &st) ? -1 : (long)st.st_size; }
static void put(const char *name) { FILE *f = fopen(at(name), "w"); fputs("mine", f), fclose(f); }
static void drop(const char *name) { assert(unlink(at(name)) == 0); }
static albumcover_result_t get(const char *album, const char *artist) {
	albumcover_result_t r = albumcover_download(album, artist, NULL, NULL);
	assert(holds == 0 && length(".local/cover.part") == -1); // nothing half done is left
	return r;
}
static void users_own(void) { put("Ada/One/COVER.JPG"); }
static void pulled(void) { gone = true; }
static void folder_gone(void) { assert(rename(at("Ada/One"), at("Ada/Away")) == 0); }

int main(int argc, char **argv) {
	assert(argc == 2), snprintf(root, sizeof root, "%s", argv[1]);
	const char *dirs[] = {".local", "Ada", "Ada/One", "Ada/Two", "Ada/Two/CD1", "Ada/Two/CD2", "Ada/Six", "Ada/Live", "Mixed", "Hits", "Tape", "Guest", "Bo", "Bo/Live", "Cue", "Lost"};
	for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) assert(mkdir(at(dirs[i]), 0777) == 0);
	draw(1000);

	// One folder, whose tags tell of nine songs; then it is no longer missing.
	assert(albumcover_missing("One\x1f" "7", "Ada"));
	assert(get("One\x1f" "7", "Ada") == ALBUMCOVER_SAVED && length("Ada/One/cover.jpg") == (long)picture_len && shown == 1);
	assert(!strcmp(by, "Ada") && !strcmp(title, "One") && size == 9);
	assert(!albumcover_missing("One", "Ada"));
	asked = 0, assert(get("One", "Ada") != ALBUMCOVER_SAVED && !asked);
	drop("Ada/One/cover.jpg");

	// A picture of the user's: seen before, or put there while Deezer was asked.
	const char *const own[] = {"Ada/One/Cover.JPG", "Ada/One/folder.png"};
	for (int i = 0; i < 2; i++) {
		put(own[i]), assert(!albumcover_missing("One", "Ada") && get("One", "Ada") != ALBUMCOVER_SAVED);
		assert(length(own[i]) == 4), drop(own[i]);
	}
	meanwhile = users_own, assert(get("One", "Ada") == ALBUMCOVER_MISSED && length("Ada/One/COVER.JPG") == 4);
	// Not even the last step takes a name that is there, nor does a folder of that name hurt.
	put(".local/x"), assert(!put_new(at(".local/x"), at("Ada/One/COVER.JPG")) && length("Ada/One/COVER.JPG") == 4);
	drop(".local/x"), drop("Ada/One/COVER.JPG");
	assert(mkdir(at("Ada/One/cover.jpg"), 0777) == 0 && get("One", "Ada") != ALBUMCOVER_SAVED && rmdir(at("Ada/One/cover.jpg")) == 0);

	// A picture that is none, cut short, too small or too large, or not to be shown.
	picture_len -= 500, assert(get("One", "Ada") == ALBUMCOVER_MISSED), draw(1000);
	picture[0] = '<', assert(get("One", "Ada") == ALBUMCOVER_MISSED), draw(1000);
	picture_len = 3, assert(get("One", "Ada") == ALBUMCOVER_MISSED);
	draw(90), assert(get("One", "Ada") == ALBUMCOVER_MISSED), draw(5000), assert(get("One", "Ada") == ALBUMCOVER_MISSED), draw(1000);
	undecodable = true, assert(get("One", "Ada") == ALBUMCOVER_MISSED), undecodable = false;
	http_status = 0, assert(get("One", "Ada") == ALBUMCOVER_NETWORK), http_status = 404, assert(get("One", "Ada") == ALBUMCOVER_MISSED);
	http_status = 200, answer = DEEZER_NOT_FOUND, assert(get("One", "Ada") == ALBUMCOVER_NOT_FOUND);
	answer = DEEZER_NETWORK, assert(get("One", "Ada") == ALBUMCOVER_NETWORK), answer = DEEZER_OK;
	assert(length("Ada/One/cover.jpg") == -1);

	// A full card, one that is pulled, and a folder that is gone.
	struct rlimit before, full;
	signal(SIGXFSZ, SIG_IGN), getrlimit(RLIMIT_FSIZE, &before), full = before, full.rlim_cur = 1000, setrlimit(RLIMIT_FSIZE, &full);
	assert(get("One", "Ada") == ALBUMCOVER_MISSED && length("Ada/One/cover.jpg") == -1), setrlimit(RLIMIT_FSIZE, &before);
	meanwhile = pulled, assert(get("One", "Ada") == ALBUMCOVER_MISSED && length("Ada/One/cover.jpg") == -1), gone = false;
	meanwhile = folder_gone, assert(get("One", "Ada") == ALBUMCOVER_MISSED && length("Ada/One") == -1);

	// Two discs are one album of five songs; one that got none is filled later.
	assert(get("Two", "Ada") == ALBUMCOVER_SAVED && size == 5 && length("Ada/Two/CD1/cover.jpg") > 0 && length("Ada/Two/CD2/cover.jpg") > 0);
	drop("Ada/Two/CD2/cover.jpg"), put("Ada/Two/CD1/cover.jpg");
	assert(albumcover_missing("Two", "Ada") && get("Two", "Ada") == ALBUMCOVER_SAVED);
	assert(length("Ada/Two/CD1/cover.jpg") == 4 && length("Ada/Two/CD2/cover.jpg") > 4);

	// Two albums in a folder, the root of the card, and one without a name.
	asked = 0;
	assert(!albumcover_missing("Three", "Ada") && !albumcover_missing("Four", "Ada") && !albumcover_missing("Five", "Ada"));
	assert(!albumcover_missing("Unknown album", "Ada") && !albumcover_missing("One", "Unknown Artist"));
	assert(get("Three", "Ada") == ALBUMCOVER_NOT_FOUND && get("Five", "Ada") == ALBUMCOVER_NOT_FOUND && !asked);
	assert(length("Mixed/cover.jpg") == -1 && length("cover.jpg") == -1);

	// Only the second song has a picture, which a list does not look for.
	assert(albumcover_missing("Six", "Ada") && get("Six", "Ada") == ALBUMCOVER_IN_SONGS && !asked && length("Ada/Six/cover.jpg") == -1);

	// By several: with the tag, and without one. A guest does not make it that.
	assert(get("Hits", "Various Artists") == ALBUMCOVER_SAVED && !strcmp(by, "(several)"));
	assert(get("Tape", "Ada") == ALBUMCOVER_SAVED && !strcmp(by, "(several)"));
	assert(get("Guest", "Ada Bo") == ALBUMCOVER_SAVED && !strcmp(by, "Ada"));

	// Two albums of one name that the library shows as one: only the one asked for.
	assert(get("Live", "Ada") == ALBUMCOVER_SAVED && length("Ada/Live/cover.jpg") > 0 && length("Bo/Live/cover.jpg") == -1);
	assert(get("Sheet", "Ada") == ALBUMCOVER_SAVED && length("Cue/cover.jpg") > 0);
	puts("albumsave: all passed");
	return 0;
}
