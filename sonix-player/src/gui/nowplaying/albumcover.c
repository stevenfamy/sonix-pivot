#include "albumcover.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "src/gui/library/medialist.h"
#include "src/gui/library/playlistpage.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/homepanel.h"
#include "src/system/core/utils.h"
#include "src/system/device/system.h"
#include "src/system/device/usb.h"
#include "src/system/library/cue.h"
#include "src/system/library/jpeginfo.h"
#include "src/system/library/library.h"
#include "src/system/library/metadata.h"
#include "src/system/net/http.h"

#define COVER_NAME "cover.jpg"
#define COVER_PART ".local/cover.part" // beside the music it would be seen, if only for a moment
#define COVER_MAX_BYTES (2 * 1024 * 1024)
#define COVER_TIMEOUT_SECS 15
#define COVER_SIDE_LEAST 200
#define COVER_SIDE_MOST 1200
#define TEST_SIDE 120
// ponytail: an album of more is a pile of songs, and is left alone.
#define SONGS_MOST 500
#define FOLDERS_MOST 40

// The songs of an album, by folder.
typedef struct {
	char **paths;
	int count, room;
	bool failed;
	bool mixed;		  // not all by one artist, whom a guest does not change
	char artist[256]; // the shortest of their artists, which is the one without guests
} songs_t;

typedef struct {
	char *path[FOLDERS_MOST];
	int count;
	bool in_songs; // one was left out for a picture that one of its songs has
} folders_t;

static bool take_song(const char *name, const char *path, const char *artist, void *user) {
	(void)name;
	songs_t *songs = user;
	if (songs->count == songs->room) {
		char **grown = songs->room < SONGS_MOST ? realloc(songs->paths, (size_t)(songs->room + 50) * sizeof(*grown)) : NULL;
		if (!grown) {
			songs->failed = true;
			return false;
		}
		songs->paths = grown;
		songs->room += 50;
	}
	if (!(songs->paths[songs->count] = strdup(path ? path : ""))) {
		songs->failed = true;
		return false;
	}
	artist = artist ? artist : "";
	if (songs->count++ == 0) {
		snprintf(songs->artist, sizeof(songs->artist), "%s", artist);
		return true;
	}
	char one[256], other[256];
	deezer_name_key(songs->artist, one, sizeof(one));
	deezer_name_key(artist, other, sizeof(other));
	size_t one_len = strlen(one), other_len = strlen(other);
	if (strncmp(one, other, one_len < other_len ? one_len : other_len) != 0 || !one_len != !other_len) {
		songs->mixed = true;
	}
	if (other_len < one_len) {
		snprintf(songs->artist, sizeof(songs->artist), "%s", artist);
	}
	return true;
}

static void songs_free(songs_t *songs) {
	for (int i = 0; i < songs->count; i++) {
		free(songs->paths[i]);
	}
	free(songs->paths);
}

static size_t folder_len(const char *path) {
	const char *slash = strrchr(path, '/');
	return slash ? (size_t)(slash - path) : 0;
}

// Whether any song in the folder of song `first` has a picture, or only that one.
static bool any_picture(const songs_t *songs, int first, size_t len, bool all) {
	char sheet[1024], before[1024] = "";
	for (int i = first; i < (all ? songs->count : first + 1); i++) {
		if (folder_len(songs->paths[i]) != len || strncmp(songs->paths[i], songs->paths[first], len) != 0) {
			continue;
		}
		if (cue_split_path(songs->paths[i], sheet, sizeof(sheet)) > 0) { // they share one file
			if (strcmp(sheet, before) == 0) {
				continue;
			}
			snprintf(before, sizeof(before), "%s", sheet);
		}
		if (cover_has_picture(songs->paths[i])) {
			return true;
		}
	}
	return false;
}

static bool same_name(const char *a, const char *b) {
	char one[256], other[256];
	deezer_name_key(a, one, sizeof(one));
	deezer_name_key(b, other, sizeof(other));
	return strcmp(one, other) == 0 || (metadata_various_artists(a) && metadata_various_artists(b));
}

// Who the tags of a song credit its album to, "" when they do not say.
static void read_credit(const char *path, char *out, size_t size) {
	song_metadata_t tags;
	metadata_read(path, &tags);
	snprintf(out, size, "%s", tags.album_artist);
}

// The folders of `songs` that can take a cover. With `artist`, whose the cover
// will be, all of it is made sure of: every song is looked into, not only the
// first, and no folder is somebody else's album of that name, which the library
// joins on demand.
static void find_folders(const songs_t *songs, const char *artist, folders_t *out) {
	char first[256] = "", credit[256];
	if (artist && songs->count) {
		read_credit(songs->paths[0], first, sizeof(first));
	}
	const char *root = storage_sd_root();
	size_t root_len = strlen(root);
	memset(out, 0, sizeof(*out));
	for (int i = 0; i < songs->count && out->count < FOLDERS_MOST; i++) {
		const char *path = songs->paths[i];
		size_t len = folder_len(path);
		int here = 0;
		bool seen = len <= root_len || strncmp(path, root, root_len) != 0 || path[root_len] != '/';
		for (int j = 0; j < songs->count && !seen; j++) {
			bool same = folder_len(songs->paths[j]) == len && strncmp(songs->paths[j], path, len) == 0;
			seen = same && j < i;
			here += same;
		}
		char *folder = seen ? NULL : strndup(path, len);
		if (!folder) {
			continue;
		}
		bool takes = library_folder_tracks(folder) == here;
		if (takes && artist) {
			read_credit(path, credit, sizeof(credit));
			takes = credit[0] ? same_name(credit, artist) : !songs->mixed || !first[0];
		}
		if (takes && any_picture(songs, i, len, artist != NULL)) {
			takes = false;
			out->in_songs = true;
		}
		if (takes) {
			out->path[out->count++] = folder;
		} else {
			free(folder);
		}
	}
}

static void folders_free(folders_t *folders) {
	for (int i = 0; i < folders->count; i++) {
		free(folders->path[i]);
	}
}

static bool is_unknown(const char *name) {
	char key[256];
	deezer_name_key(name, key, sizeof(key));
	return !key[0] || !strcmp(key, "unknown") || !strcmp(key, "unknownartist") || !strcmp(key, "unknownalbum");
}

static bool read_songs(const char *album, const char *artist, songs_t *out) {
	char title[256];
	memset(out, 0, sizeof(*out));
	library_album_title(album, title, sizeof(title));
	if (is_unknown(title) || is_unknown(artist)) {
		return false;
	}
	library_for_each(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_ALBUM, album, take_song, out);
	return !out->failed && out->count > 0;
}

bool albumcover_missing(const char *album, const char *artist) {
	songs_t songs;
	folders_t folders = {0};
	if (read_songs(album, artist, &songs)) {
		find_folders(&songs, NULL, &folders);
	}
	int count = folders.count;
	songs_free(&songs);
	folders_free(&folders);
	return count > 0;
}

// How many songs the album has, as far as its numbers tell: of one with only
// track 9 on the card, nine at least.
static int album_size(const char *album, int count) {
	uint16_t disc[SONGS_MOST], track[SONGS_MOST];
	int places = library_album_places(album, disc, track, SONGS_MOST), sum = 0;
	for (int i = 0; i < places && i < SONGS_MOST; i++) {
		int most = track[i]; // on its disc, counted at the disc's first song
		for (int j = 0; j < places && j < SONGS_MOST && most; j++) {
			if (disc[j] == disc[i]) {
				most = j < i ? 0 : track[j] > most ? track[j] : most;
			}
		}
		sum += most < 200 ? most : 0; // 101 and 201 stand for a disc, not for so many
	}
	return sum > count && sum <= 2 * count + 30 ? sum : count;
}

// Whole, of a size to be expected, and one the player can show.
static bool is_cover(const char *data, size_t len) {
	jpeg_info_t info;
	cover_image_t image;
	if (len < 128 || len >= COVER_MAX_BYTES || memcmp(data, "\xFF\xD8\xFF", 3) != 0 ||
		memcmp(data + len - 2, "\xFF\xD9", 2) != 0 || !jpeg_info_memory(data, len, &info) || info.width < COVER_SIDE_LEAST ||
		info.height < COVER_SIDE_LEAST || info.width > COVER_SIDE_MOST || info.height > COVER_SIDE_MOST ||
		!cover_load_image_memory(data, len, TEST_SIDE, TEST_SIDE, COVER_FIT_COVER, &image)) {
		return false;
	}
	cover_free(&image);
	return true;
}

// In any case of its letters: the card may be one where they count.
static bool has_cover_file(const char *folder) {
	DIR *dir = opendir(folder);
	if (!dir) {
		return true; // nowhere to put one
	}
	bool found = false;
	for (struct dirent *entry; !found && (entry = readdir(dir));) {
		found = strcasecmp(entry->d_name, COVER_NAME) == 0;
	}
	closedir(dir);
	return found;
}

// Gives `temp` the name `path`, unless something has that name.
static bool put_new(const char *temp, const char *path) {
#ifdef SYS_renameat2
	// In one step, so that not even a file that comes at this moment is lost.
	if (syscall(SYS_renameat2, AT_FDCWD, temp, AT_FDCWD, path, 1 /* RENAME_NOREPLACE */) == 0) {
		return true;
	}
	if (errno != ENOSYS && errno != EINVAL) { // else one that does not know it
		return false;
	}
#endif
	return access(path, F_OK) != 0 && errno == ENOENT && rename(temp, path) == 0;
}

// Written in full elsewhere on the card first, so one pulled halfway leaves no
// half picture in the folder.
static bool save(const char *folder, const char *data, size_t len) {
	char temp[320], path[1100];
	snprintf(temp, sizeof(temp), "%s/" COVER_PART, storage_sd_root());
	if (snprintf(path, sizeof(path), "%s/" COVER_NAME, folder) >= (int)sizeof(path) || has_cover_file(folder)) {
		return false;
	}
	FILE *f = file_create_new(temp);
	if (!f) {
		return false;
	}
	bool ok = fwrite(data, 1, len, f) == len && fflush(f) == 0 && fsync(fileno(f)) == 0;
	ok = fclose(f) == 0 && ok;
	if (!ok || !put_new(temp, path)) {
		unlink(temp);
		return false;
	}
	return true;
}

// On the interface thread: whatever showed that there is none asks again.
static void show_new(void *folder) {
	medialist_covers_added();
	playlistpage_covers_added();
	homepanel_covers_added();
	player_cover_added(folder);
	free(folder);
}

static albumcover_result_t save_all(const char *album, const char *artist, const char *data, size_t len) {
	albumcover_result_t result = ALBUMCOVER_MISSED;
	songs_t songs = {0};
	folders_t folders = {0};
	if (!usb_card_hold()) {
		return result;
	}
	// Once more: a while has gone by, and it may be another card.
	if (storage_sd_ready() && read_songs(album, artist, &songs)) {
		find_folders(&songs, artist, &folders);
	}
	for (int i = 0; i < folders.count; i++) {
		if (!save(folders.path[i], data, len)) {
			continue;
		}
		result = ALBUMCOVER_SAVED;
		if (gui_post(show_new, folders.path[i])) {
			folders.path[i] = NULL; // freed there
		}
	}
	usb_card_release();
	if (result == ALBUMCOVER_SAVED) {
		cover_album_thumb(songs.paths[0], NULL); // ready for the lists, as after a scan
	}
	songs_free(&songs);
	folders_free(&folders);
	return result;
}

albumcover_result_t albumcover_download(const char *album, const char *artist, deezer_wait_t wait, void *user) {
	songs_t songs;
	folders_t folders = {0};
	if (read_songs(album, artist, &songs)) {
		find_folders(&songs, artist, &folders);
	}
	char title[256], by[256] = "", url[256];
	library_album_title(album, title, sizeof(title));
	if (!metadata_various_artists(artist)) {
		snprintf(by, sizeof(by), "%s", artist);
	}
	// Without an album artist the album goes by that of its first song, who on a
	// compilation may well have a record of that name too.
	if (by[0] && folders.count) {
		char credit[256];
		read_credit(songs.paths[0], credit, sizeof(credit));
		if (!credit[0]) {
			snprintf(by, sizeof(by), "%s", songs.mixed ? "" : songs.artist);
		}
	}
	int size = folders.count ? album_size(album, songs.count) : 0;
	// No folder after all, though its first song had looked like it: as good as
	// not found, unless the card went meanwhile.
	albumcover_result_t none = !songs.count || songs.failed || !storage_sd_ready() ? ALBUMCOVER_MISSED
							   : folders.in_songs								? ALBUMCOVER_IN_SONGS
																				: ALBUMCOVER_NOT_FOUND;
	bool any = folders.count > 0;
	songs_free(&songs);
	folders_free(&folders);
	if (!any) {
		return none;
	}

	deezer_result_t found = deezer_album_cover(by[0] ? by : NULL, title, size, url, sizeof(url), wait, user);
	if (found != DEEZER_OK) {
		return found == DEEZER_NOT_FOUND ? ALBUMCOVER_NOT_FOUND : found == DEEZER_NETWORK ? ALBUMCOVER_NETWORK : ALBUMCOVER_MISSED;
	}
	char *data = NULL;
	size_t len = 0;
	int status = 0;
	if (!http_get_ex(url, NULL, false, &data, &len, COVER_MAX_BYTES, COVER_TIMEOUT_SECS, &status)) {
		// Cut short, or refused: that is this one picture and not the network.
		return status == 0 || status == 429 || status >= 500 ? ALBUMCOVER_NETWORK : ALBUMCOVER_MISSED;
	}
	albumcover_result_t result = is_cover(data, len) ? save_all(album, artist, data, len) : ALBUMCOVER_MISSED;
	free(data);
	return result;
}
