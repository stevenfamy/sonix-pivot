#include "pathmove.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/system/audio/audio.h"
#include "src/system/lastfm/lastfm.h"
#include "src/system/library/audiobookdb.h"
#include "src/system/library/cue.h"
#include "src/system/library/filetree.h"
#include "src/system/library/library.h"
#include "src/system/library/lyrics.h"
#include "src/system/library/playcount.h"
#include "src/system/library/playlists.h"
#include "src/system/playback/audiobook.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playhistory.h"
#include "src/system/playback/playlist.h"
#include "src/system/streaming/podcaststate.h"

// What one move takes: the file or folder itself, and what belongs to a file
// and goes with it (companions()). The last one's are kept for the interface.
#define STEPS_MAX 8
typedef struct {
	char from[FILETREE_PATH_MAX], to[FILETREE_PATH_MAX];
	long long note;
	bool done;
} step_t;
static step_t *steps;
static int step_count;

static bool there(const char *path) {
	struct stat st;
	return lstat(path, &st) == 0;
}

static const char *name_of(const char *path) {
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

static int folder_length(const char *path) {
	const char *name = name_of(path);
	return name > path + 1 ? (int)(name - path - 1) : (int)(name - path);
}

static bool same_folder(const char *a, const char *b) {
	return folder_length(a) == folder_length(b) && strncasecmp(a, b, (size_t)folder_length(a)) == 0;
}

bool pathmove_same_name(const char *a, const char *b) {
	struct stat of_a, of_b;
	return same_folder(a, b) && lstat(a, &of_a) == 0 && lstat(b, &of_b) == 0 && of_a.st_dev == of_b.st_dev &&
		   of_a.st_ino == of_b.st_ino && S_ISDIR(of_a.st_mode) == S_ISDIR(of_b.st_mode) &&
		   strcasecmp(name_of(a), name_of(b)) == 0;
}

// The folder's list of names on the card, not only on its way there.
static void sync_folder_of(const char *path) {
	char folder[FILETREE_PATH_MAX];
	snprintf(folder, sizeof(folder), "%.*s", folder_length(path), path);
	int fd = open(folder, O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		fsync(fd);
		close(fd);
	}
}

static void step_add(const char *from, const char *to) {
	if (step_count < STEPS_MAX && strlen(from) < FILETREE_PATH_MAX && strlen(to) < FILETREE_PATH_MAX) {
		step_t *step = &steps[step_count++];
		memset(step, 0, sizeof(*step));
		snprintf(step->from, sizeof(step->from), "%s", from);
		snprintf(step->to, sizeof(step->to), "%s", to);
	}
}

// The name of a CUE sheet in the folder of `path`, one after the other.
static const char *next_sheet(DIR *dir) {
	struct dirent *de;
	while (dir && (de = readdir(dir)) != NULL) {
		if (de->d_name[0] != '.' && cue_is_sheet(de->d_name)) {
			return de->d_name;
		}
	}
	return NULL;
}

static DIR *open_folder_of(const char *path) {
	char folder[FILETREE_PATH_MAX];
	snprintf(folder, sizeof(folder), "%.*s", folder_length(path), path);
	return opendir(folder);
}

// What goes with a file: the tags an episode was downloaded with, which say
// which episode it is; the lyrics beside a song; and into another folder a CUE
// sheet with its audio and the audio with its sheets, since a sheet finds it by
// the name beside it.
static void companions(const char *from, const char *to) {
	struct stat st;
	if (lstat(from, &st) != 0 || !S_ISREG(st.st_mode)) {
		return;
	}
	char a[FILETREE_PATH_MAX + 8], b[FILETREE_PATH_MAX + 8];
	snprintf(a, sizeof(a), "%s.tags", from);
	snprintf(b, sizeof(b), "%s.tags", to);
	if (there(a) && !there(b)) {
		step_add(a, b);
	}
	// The words of a song. Those of a sheet's tracks go by the sheet.
	if (!cue_is_sheet(from) && playlist_is_playable_file(from) && playlist_is_playable_file(to) &&
		lyrics_path_for(from, "lrc", a, sizeof(a)) && lyrics_path_for(to, "lrc", b, sizeof(b)) && there(a) && !there(b)) {
		step_add(a, b);
	}
	if (same_folder(from, to) || (!cue_is_sheet(from) && !playlist_is_playable_file(from))) {
		return;
	}
	cue_sheet_t *cue = malloc(sizeof(*cue));
	char audio[sizeof(cue->audio_path)];
	snprintf(audio, sizeof(audio), "%s", from);
	if (cue && cue_is_sheet(from)) {
		audio[0] = '\0';
		if (cue_parse(from, cue) && !cue->split && same_folder(cue->audio_path, from)) {
			snprintf(audio, sizeof(audio), "%s", cue->audio_path);
			snprintf(b, sizeof(b), "%.*s/%s", folder_length(to), to, name_of(audio));
			step_add(audio, b);
		}
	}
	DIR *dir = cue && audio[0] ? open_folder_of(from) : NULL;
	const char *name;
	while ((name = next_sheet(dir)) != NULL) {
		snprintf(a, sizeof(a), "%.*s/%s", folder_length(from), from, name);
		if (strcasecmp(a, from) != 0 && cue_parse(a, cue) && !cue->split && strcasecmp(cue->audio_path, audio) == 0) {
			snprintf(b, sizeof(b), "%.*s/%s", folder_length(to), to, name);
			step_add(a, b);
		}
	}
	if (dir) {
		closedir(dir);
	}
	free(cue);
}

// The sheets beside a file that has another name now are told of it.
static void retarget_sheets(const char *from, const char *to) {
	struct stat st;
	const char *was = name_of(from), *is = name_of(to);
	if (strcmp(was, is) == 0 || cue_is_sheet(to) || lstat(to, &st) != 0 || !S_ISREG(st.st_mode)) {
		return;
	}
	DIR *dir = open_folder_of(to);
	const char *name;
	while ((name = next_sheet(dir)) != NULL) {
		char sheet[FILETREE_PATH_MAX + NAME_MAX];
		snprintf(sheet, sizeof(sheet), "%.*s/%s", folder_length(to), to, name);
		cue_rename_audio(sheet, was, is);
	}
	if (dir) {
		closedir(dir);
	}
}

// Everything on the card that keeps the path. All of them, whatever becomes of
// one; whether every one took it.
static bool write_down(const char *from, const char *to) {
	bool ok = library_paths_moved(from, to);
	ok &= audiobookdb_paths_moved(from, to);
	ok &= podcaststate_paths_moved(from, to);
	ok &= playlists_paths_moved(from, to);
	return ok;
}

// Capitals only. In two steps: to the card both names are one, and it may take
// the rename for nothing to do.
static bool rename_capitals(const char *from, const char *to) {
	char aside[FILETREE_PATH_MAX + 1];
	snprintf(aside, sizeof(aside), "%s~", from);
	if (there(aside) || rename(from, aside) != 0) {
		return false;
	}
	if (rename(aside, to) == 0) {
		return true;
	}
	rename(aside, from);
	return false;
}

pathmove_result_t pathmove(const char *from, const char *to, void (*advance)(size_t bytes)) {
	free(steps);
	steps = NULL;
	step_count = 0;
	bool capitals = pathmove_same_name(from, to);
	if (strlen(from) >= FILETREE_PATH_MAX || strlen(to) >= FILETREE_PATH_MAX || !there(from) ||
		(there(to) && !capitals) || strcmp(from, to) == 0 || (!capitals && filetree_within(to, from))) {
		return PATHMOVE_FAILED;
	}
	steps = malloc(STEPS_MAX * sizeof(*steps));
	if (!steps) {
		return PATHMOVE_FAILED;
	}
	step_add(from, to);

	struct stat here, target;
	char folder[FILETREE_PATH_MAX];
	snprintf(folder, sizeof(folder), "%.*s", folder_length(to), to);
	bool across = lstat(from, &here) == 0 && stat(folder, &target) == 0 && here.st_dev != target.st_dev;
	if (across && !filetree_copy(from, to, advance)) {
		return PATHMOVE_FAILED;
	}

	library_scan_hold();
	audiobookdb_scan_hold();
	pathmove_finish(); // one that could not be written down, before its name goes on
	pathmove_result_t result = PATHMOVE_DONE;
	// Two whole copies need no note: until it is written down where the paths
	// go, they are where they were.
	if (!across) {
		companions(from, to);
		for (int i = 0; i < step_count; i++) {
			steps[i].note = library_move_note(steps[i].from, steps[i].to);
			if (steps[i].note < 0) {
				// A card that takes no writing: what is kept could not follow.
				fprintf(stderr, "files: '%s' stays: nothing can be written down\n", from);
				result = PATHMOVE_FAILED;
			}
		}
	}
	for (int i = 0; i < step_count && result == PATHMOVE_DONE; i++) {
		step_t *step = &steps[i];
		step->done = across || (capitals ? pathmove_same_name(step->from, step->to) && rename_capitals(step->from, step->to)
										 : !there(step->to) && rename(step->from, step->to) == 0);
		if (step->done) {
			library_follow(step->from, step->to);
		} else if (i == 0) {
			fprintf(stderr, "files: '%s' -> '%s': %s\n", from, to, strerror(errno));
			result = PATHMOVE_FAILED;
		}
	}
	if (result == PATHMOVE_DONE) {
		sync_folder_of(from);
		sync_folder_of(to);
	}
	for (int i = 0; i < step_count; i++) {
		if (steps[i].done) {
			retarget_sheets(steps[i].from, steps[i].to);
		}
		if (!steps[i].done || write_down(steps[i].from, steps[i].to)) {
			library_move_settled(steps[i].note);
		}
	}
	if (across && !filetree_remove(from)) {
		result = PATHMOVE_LEFTOVERS;
	}
	audiobookdb_scan_release();
	library_scan_release();
	return result;
}

static void in_memory(const char *from, const char *to) {
	playlist_paths_moved(from, to);
	device_state_paths_moved(from, to);
	audio_paths_moved(from, to);
	audiobook_paths_moved(from, to);
	playhistory_paths_moved(from, to);
	playcount_paths_moved(from, to);
	lastfm_paths_moved(from, to);
}

void pathmove_settle(void) {
	for (int i = 0; i < step_count; i++) {
		if (steps[i].done) {
			in_memory(steps[i].from, steps[i].to);
		}
	}
	library_follow(NULL, NULL);
	free(steps);
	steps = NULL;
	step_count = 0;
}

char *pathmove_found(void) {
	playlists_songs_moved();
	library_moves_of_queue(); // what is in memory is the queue and the song that plays
	// Each name with its end, old and new by turns, and an empty one after them.
	char from[FILETREE_PATH_MAX], to[FILETREE_PATH_MAX];
	char *moves = NULL;
	size_t used = 0, room = 0;
	for (long long id = 0; (id = library_move_noted(id, from, to, sizeof(from))) != 0;) {
		size_t a = strlen(from) + 1, b = strlen(to) + 1;
		if (used + a + b + 1 > room) {
			char *grown = realloc(moves, room = (used + a + b + 1) * 2);
			if (!grown) {
				break; // the queue finds out when it gets there
			}
			moves = grown;
		}
		memcpy(moves + used, from, a);
		memcpy(moves + used + a, to, b);
		used += a + b;
		moves[used] = '\0';
	}
	library_move_settled(LIBRARY_MOVES_ALL);
	return moves;
}

void pathmove_found_settle(char *moves) {
	for (const char *from = moves, *to; from && *from; from = to + strlen(to) + 1) {
		to = from + strlen(from) + 1;
		in_memory(from, to);
	}
	free(moves);
}

// Whether the folder has the name of `path` letter for letter: stat() finds it
// whatever its capitals.
static bool listed(const char *path) {
	DIR *dir = open_folder_of(path);
	struct dirent *de;
	bool found = false;
	while (dir && !found && (de = readdir(dir)) != NULL) {
		found = strcmp(de->d_name, name_of(path)) == 0;
	}
	if (dir) {
		closedir(dir);
	}
	return found;
}

void pathmove_finish(void) {
	char from[FILETREE_PATH_MAX], to[FILETREE_PATH_MAX];
	const char *root = library_card_root();
	if (!root[0]) {
		return;
	}
	for (long long id = 0; (id = library_move_noted(id, from, to, sizeof(from))) != 0;) {
		// The database came with the card, and whoever wrote it.
		if (!path_spelled_out(from, root) || !path_spelled_out(to, root)) {
			fprintf(stderr, "files: a noted move is not of this card\n");
			library_move_settled(id);
			continue;
		}
		char aside[FILETREE_PATH_MAX + 1];
		snprintf(aside, sizeof(aside), "%s~", from);
		bool capitals = strcasecmp(from, to) == 0;
		if (capitals && !there(from) && !there(to) && there(aside)) {
			rename(aside, to);
		}
		bool moved = there(to) && (capitals ? listed(to) : !there(from));
		printf("files: '%s' -> '%s' was cut short; %s\n", from, to, moved ? "written down now" : "it had not begun");
		if (moved) {
			retarget_sheets(from, to);
		}
		if (!moved || write_down(from, to)) {
			library_move_settled(id);
		}
	}
	library_follow(NULL, NULL);
}
