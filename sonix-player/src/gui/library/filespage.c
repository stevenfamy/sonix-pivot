#include "filespage.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/imageview.h"
#include "src/gui/library/textview.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pagetimer.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/system.h"
#include "src/system/library/filetree.h"
#include "src/system/library/library.h"
#include "src/system/playback/playlist.h"

lv_obj_t *filespage_screen;

// How deep the page will follow a path, and how many entries it will list from
// one folder. Both are limits against a pathological card rather than against
// any real one: a folder with more than this in it is already unusable as a
// list. What the cap leaves out goes in the log, because a file manager that
// drops entries without saying so is worse than one with a limit.
#define MAX_ENTRIES 2000
#define PATH_MAX_LEN 640
#define FULL_PATH_LEN (PATH_MAX_LEN + NAME_MAX + 2) // a folder and a name in it

// The list is windowed like every other long list here: a fixed pool of rows
// rides the scroll position. It matters more here than elsewhere, because a row
// also costs a stat() on the card to find out how big the file is: this way it
// is one for each row that is really on screen.
#define DIR_PITCH 64 // a folder has no second line
#define FILE_PITCH 92
#define ROW_POOL 12

#define PATH_LINE_HEIGHT 38 // under the words, down to the first row
#define NAME_FIELD_Y 26		// under where the words begin
#define FOOT_HEIGHT 158		// what is being moved, and the button that says "here"
#define MENU_WIDTH 52		// metrolist_row_menu()
#define GLYPH_WIDTH 32

typedef struct {
	char *name;
	bool dir;
	long long size; // SIZE_UNREAD until a row has asked for it
} entry_t;

#define SIZE_UNREAD (-1)
#define SIZE_UNKNOWN (-2)

// The page is a list of a folder, and the same list, of folders alone, is where
// a destination is chosen. A name is typed over it.
typedef enum { MODE_BROWSE, MODE_PICK, MODE_NAME } page_mode_t;
static page_mode_t mode;

static gui_config_t *g_cfg;
static char root_path[PATH_MAX_LEN]; // the card, which is as far up as this goes
static char path[PATH_MAX_LEN];		 // the folder on screen

static entry_t *entries; // folders first
static int entry_count;
static int dir_count;

typedef struct {
	lv_obj_t *button, *glyph, *name, *line, *menu;
	int index;
} row_t;
static row_t rows[ROW_POOL];

static pivothead_t head; // the folders down to this one are its words
static lv_obj_t *path_line;
static lv_obj_t *newdir_btn;
static lv_obj_t *close_btn; // in its place while choosing or naming
static lv_obj_t *file_list, *list_body, *empty_label;
static int list_top;
static int row_width;
static lv_obj_t *nothing_panel; // no card

// The folder the row menu, the name and the destination belong to is the one on
// screen; this is the entry in it.
// Three bytes a character: the card counts a name in those, not in bytes.
static char acting_on[3 * NAME_MAX + 1];

static lv_obj_t *name_layer;
static lv_obj_t *name_field;
static keyboard_t *name_keyboard;
static bool naming_new_folder; // or the entry above is getting another name

typedef enum { OP_MOVE, OP_COPY, OP_DELETE } op_t;

// Choosing a destination: what for, and where the page was.
static op_t pick_op;
static char pick_from[PATH_MAX_LEN];
static int pick_from_scroll;
static lv_obj_t *pick_foot, *pick_name, *pick_here;

static void page_draw(int scroll);

// ---------------------------------------------------------------------------
// what a file is
// ---------------------------------------------------------------------------

// The glyph for a name, by its extension. The same families the transfer page
// draws in a browser, so the card looks the same from both ends.
static const char *ext_of(const char *name) {
	const char *dot = strrchr(name, '.');
	return dot ? dot + 1 : "";
}

static bool ext_in(const char *ext, const char *const *list) {
	for (int i = 0; list[i]; i++) {
		if (strcasecmp(ext, list[i]) == 0) {
			return true;
		}
	}
	return false;
}

static const char *const EXT_AUDIO[] = {"iso", "dff", "dsf", "dts", "ape", "flac", "aif", "aiff", "wav",
										"m4a", "aac", "mp2", "mp3", "ogg", "oga", "wma", "opus", "dsd",
										"wv",  "mpc", "tak", "tta", NULL};
static const char *const EXT_AUDIOBOOK[] = {"m4b", "aa", "aax", NULL};
static const char *const EXT_PLAYLIST[] = {"m3u", "m3u8", "cue", NULL};
static const char *const EXT_IMAGE[] = {"bmp", "png", "jpg", "jpeg", "gif", "webp", NULL};
static const char *const EXT_TEXT[] = {"lrc", "txt", "t", "ini", "nfo", NULL};
static const char *const EXT_FIRMWARE[] = {"upt", NULL};
static const char *const EXT_GAME[] = {"gb", "gbc", "sav", NULL};
static const char *const EXT_BOOK[] = {"epub", NULL};

static const lv_image_dsc_t *glyph_for(const entry_t *entry) {
	if (entry->dir) {
		return &icon_folder;
	}
	const char *ext = ext_of(entry->name);
	if (ext_in(ext, EXT_AUDIO)) {
		return &icon_files_music;
	}
	if (ext_in(ext, EXT_AUDIOBOOK)) {
		return &icon_files_audiobook;
	}
	if (ext_in(ext, EXT_PLAYLIST)) {
		return &icon_files_playlist;
	}
	if (ext_in(ext, EXT_IMAGE)) {
		return &icon_files_image;
	}
	if (ext_in(ext, EXT_TEXT)) {
		return &icon_files_text;
	}
	if (ext_in(ext, EXT_FIRMWARE)) {
		return &icon_files_update;
	}
	if (ext_in(ext, EXT_GAME)) {
		return &icon_files_game;
	}
	if (ext_in(ext, EXT_BOOK)) {
		return &icon_files_book;
	}
	return &icon_file;
}

// A name with any of the extensions above is a file and there is nothing to ask
// the card about. Only names that could go either way are worth a stat -- which
// on exFAT, where readdir fills in no type at all, is what keeps opening a
// folder of eight hundred tracks from being eight hundred stats.
static bool ext_is_known(const char *name) {
	const char *ext = ext_of(name);
	if (strcasecmp(ext, "t") == 0) {
		return false; // or a folder called "E.T"
	}
	return ext[0] && (ext_in(ext, EXT_AUDIO) || ext_in(ext, EXT_AUDIOBOOK) || ext_in(ext, EXT_PLAYLIST) ||
					  ext_in(ext, EXT_IMAGE) || ext_in(ext, EXT_TEXT) || ext_in(ext, EXT_FIRMWARE) ||
					  ext_in(ext, EXT_GAME) || ext_in(ext, EXT_BOOK));
}

// The player's own way of putting a size on screen, the same one the transfer
// page uses.
static void human_size(long long bytes, char *out, size_t size) {
	if (bytes >= 1073741824LL) {
		snprintf(out, size, "%.2f GB", (double)bytes / 1073741824.0);
	} else if (bytes >= 1048576LL) {
		snprintf(out, size, "%.1f MB", (double)bytes / 1048576.0);
	} else if (bytes >= 1024LL) {
		snprintf(out, size, "%lld KB", bytes / 1024);
	} else {
		snprintf(out, size, "%lld B", bytes);
	}
}

// Joins the folder on screen with one of its entries. False when the result
// would not fit, and then it is a refusal and not a shortened path: everything
// here acts on what this builds, and a truncated path names a different file --
// which for the delete below would be a different file deleted.
static bool child_path(const char *name, char *out, size_t size) {
	int wrote = snprintf(out, size, "%s/%s", path, name);
	if (wrote < 0 || (size_t)wrote >= size) {
		out[0] = '\0';
		return false;
	}
	return true;
}

static bool exists(const char *full) {
	struct stat st;
	return lstat(full, &st) == 0;
}

static bool at_root(void) { return strcmp(path, root_path) == 0; }

// ---------------------------------------------------------------------------
// reading a folder
// ---------------------------------------------------------------------------

static void entries_free(void) {
	for (int i = 0; i < entry_count; i++) {
		free(entries[i].name);
	}
	free(entries);
	entries = NULL;
	entry_count = 0;
	dir_count = 0;
}

// Folders first, then by name, the way every list on this device is ordered.
static int entry_cmp(const void *a, const void *b) {
	const entry_t *x = a, *y = b;
	if (x->dir != y->dir) {
		return x->dir ? -1 : 1;
	}
	return strcasecmp(x->name, y->name);
}

static void read_folder(void) {
	entries_free();

	DIR *dir = opendir(path);
	if (!dir) {
		return;
	}

	entries = calloc(MAX_ENTRIES, sizeof(*entries));
	if (!entries) {
		closedir(dir);
		return;
	}

	int skipped = 0;
	struct dirent *de;
	while ((de = readdir(dir)) != NULL) {
		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
			continue;
		}
		// Unlike the music browser, a dot file is shown: a file manager that
		// hides files is not one, and .local is exactly the kind of folder
		// somebody opens this page to look inside. It is no place to put
		// things, though. What stays out is the junk a desktop leaves behind,
		// which is not the user's and never was.
		if (playlist_is_junk_name(de->d_name) || (mode == MODE_PICK && de->d_name[0] == '.')) {
			continue;
		}

		if (entry_count >= MAX_ENTRIES) {
			skipped++;
			continue;
		}

		bool is_dir;
		if (de->d_type == DT_DIR) {
			is_dir = true;
		} else if (de->d_type != DT_UNKNOWN || ext_is_known(de->d_name)) {
			is_dir = false;
		} else {
			// A link to a folder is not one: it may lead off the card.
			char full[FULL_PATH_LEN];
			struct stat st;
			is_dir = child_path(de->d_name, full, sizeof(full)) && lstat(full, &st) == 0 && S_ISDIR(st.st_mode);
		}
		// Nothing but a folder can be a destination, and a list of every track
		// on the card would bury the three that can.
		if (mode == MODE_PICK && !is_dir) {
			continue;
		}

		char *name = strdup(de->d_name);
		if (!name) {
			break;
		}
		entries[entry_count++] = (entry_t){name, is_dir, SIZE_UNREAD};
		dir_count += is_dir;
	}
	closedir(dir);

	if (skipped > 0) {
		fprintf(stderr, "files: '%s' holds more than %d entries, %d not listed\n", path, MAX_ENTRIES, skipped);
	}

	qsort(entries, (size_t)entry_count, sizeof(*entries), entry_cmp);
}

// ---------------------------------------------------------------------------
// moving, copying and deleting
//
// All three can take a while. A copy is bounded by how big the file is, which
// on a music card is half a gigabyte often enough; a folder of a thousand files
// is a thousand to delete. So the work happens on a thread with the modal up:
// the alternative is an interface frozen for a minute.
//
// The page asks after it on a timer instead of being told through gui_post().
// That queue can be full, and the modal has nothing else to take it down.
// ---------------------------------------------------------------------------

// Written before the thread starts and read by it and by op_finished().
static struct {
	op_t op;
	char source[FULL_PATH_LEN];
	char target[FULL_PATH_LEN]; // name and all; empty for a delete
} job;

// How far along it is, in bytes rather than in files: a folder holding one
// album and a hundred cover thumbnails would otherwise stand at 1% and then
// jump to the end. A total of zero means "no bar", which is right for a rename,
// for a delete, and for the moment before the bytes have been counted.
static pthread_mutex_t op_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t op_total_bytes;
static uint64_t op_done_bytes;
static bool op_over, op_ok;

static lv_timer_t *op_timer; // there for as long as a job runs

#define OP_POLL_MS 200

static void op_finished(bool ok) {
	gui_modal_hide();
	static const char *const DONE[] = {"files_moved", "files_copied", "files_deleted"};
	static const char *const FAILED[] = {"files_could_not_move_it", "files_could_not_copy_it",
										 "files_could_not_delete_it"};
	if (ok) {
		toast_success(DONE[job.op]);
	} else {
		gui_notify_popup(FAILED[job.op]);
	}
	// One of the player's databases, or the folder holding them, may be gone
	// from where it was: the open copy has to let go of it.
	storage_card_files_recheck();
	if (lv_screen_active() == filespage_screen) {
		page_draw(lv_obj_get_scroll_y(file_list));
	}
}

static void op_modal(void) {
	static const char *const DOING[] = {"moving", "copying", "deleting"};
	gui_modal_show(NULL, theme()->accent, DOING[job.op], strrchr(job.source, '/') + 1);
}

static void op_poll_cb(lv_timer_t *timer) {
	pthread_mutex_lock(&op_lock);
	uint64_t total = op_total_bytes, done = op_done_bytes;
	bool over = op_over, ok = op_ok;
	pthread_mutex_unlock(&op_lock);

	if (over) {
		lv_timer_delete(timer);
		op_timer = NULL;
		op_finished(ok);
		return;
	}
	// The low battery notice uses the same modal, and takes it down after.
	if (!gui_modal_visible()) {
		op_modal();
	}
	gui_modal_progress(total > 0 ? (int)(done * 100 / total) : -1);
}

static void op_advance(size_t bytes) {
	pthread_mutex_lock(&op_lock);
	op_done_bytes += bytes;
	pthread_mutex_unlock(&op_lock);
}

static bool op_copy(void) {
	uint64_t total = filetree_bytes(job.source);
	pthread_mutex_lock(&op_lock);
	op_total_bytes = total;
	pthread_mutex_unlock(&op_lock);
	return filetree_copy(job.source, job.target, op_advance);
}

static bool op_move(void) {
	// Looked at again right before: rename() takes the place of what is there.
	if (exists(job.target)) {
		return false;
	}
	// Within one card a move is a rename and costs nothing. Across a boundary
	// there is no shortcut: it becomes a copy and then a delete, in that order,
	// so a failure halfway leaves the original where it was.
	if (rename(job.source, job.target) == 0) {
		return true;
	}
	return errno == EXDEV && op_copy() && filetree_remove(job.source);
}

static void *op_worker(void *threaded) {
	if (threaded) {
		thread_be_background("filesop");
	}
	bool ok;
	if (job.op == OP_DELETE) {
		ok = filetree_remove(job.source);
		// Music that was in the library leaves it with the files, at once,
		// rather than at the next look for changes. Asked even after a failure:
		// what did go, went. Only tracks the index holds are touched, which
		// means only what is in the folders chosen for the scan.
		const char *const gone[] = {job.source};
		library_forget_deleted(gone, 1);
	} else {
		ok = job.op == OP_MOVE ? op_move() : op_copy();
	}
	filetree_set_busy(false);

	pthread_mutex_lock(&op_lock);
	op_ok = ok;
	op_over = true;
	pthread_mutex_unlock(&op_lock);
	return NULL;
}

// `target` is empty for a delete. The last look at the paths before anything
// changes on the card, whoever built them: both under the card's root and
// neither the root itself, and nothing into itself.
static void op_start(op_t op, const char *source, const char *target) {
	bool source_fits = filetree_within(source, root_path) && strcmp(source, root_path) != 0;
	bool target_fits = op == OP_DELETE || (filetree_within(target, root_path) && strcmp(target, root_path) != 0 &&
										   !filetree_within(target, source));
	if (op_timer || !source_fits || !target_fits) {
		fprintf(stderr, "files: refused to touch '%s' -> '%s'\n", source, target);
		return;
	}

	// In this order: see storage_export().
	filetree_set_busy(true);
	if (!gui_card_available()) {
		filetree_set_busy(false);
		gui_notify_no_card();
		return;
	}

	job.op = op;
	snprintf(job.source, sizeof(job.source), "%s", source);
	snprintf(job.target, sizeof(job.target), "%s", target);
	op_total_bytes = 0;
	op_done_bytes = 0;
	op_over = false;

	op_modal();
	op_timer = lv_timer_create(op_poll_cb, OP_POLL_MS, NULL);

	pthread_t thread;
	if (pthread_create(&thread, NULL, op_worker, &job) == 0) {
		pthread_detach(thread);
	} else {
		op_worker(NULL); // here rather than not at all, and accept the pause
	}
}

// ---------------------------------------------------------------------------
// the words: the way down from the card
// ---------------------------------------------------------------------------

// Goes to a folder. One above the folder on screen opens with the way back down
// in view, rather than at the top of a list of five hundred artists.
static void folder_go(const char *to) {
	char left[NAME_MAX + 1] = "";
	size_t n = strlen(to);
	if (filetree_within(path, to) && path[n] == '/') {
		const char *name = path + n + 1;
		snprintf(left, sizeof(left), "%.*s", (int)strcspn(name, "/"), name);
	}
	snprintf(path, sizeof(path), "%s", to);
	page_draw(0);

	for (int i = 0; left[0] && i < dir_count; i++) {
		if (strcmp(entries[i].name, left) == 0) {
			if ((i + 1) * DIR_PITCH > lv_obj_get_height(file_list)) {
				lv_obj_scroll_to_y(file_list, (i - 1) * DIR_PITCH, LV_ANIM_OFF);
			}
			break;
		}
	}
}

// The first `length` bytes of the path are the folder a word stands for.
static void word_clicked_cb(lv_event_t *e) {
	size_t length = (size_t)(uintptr_t)lv_event_get_user_data(e);
	if (metrolist_dragged() || length >= strlen(path)) {
		return;
	}
	char to[PATH_MAX_LEN];
	snprintf(to, sizeof(to), "%.*s", (int)length, path);
	folder_go(to);
}

static void word_add(const char *text, size_t length) {
	pivothead_add_word(&head, word_clicked_cb, (void *)(uintptr_t)length);
	lv_obj_t *word = lv_obj_get_child(head.strip, -1);
	lv_label_set_text(word, text);
	lv_obj_set_style_text_color(word, length == strlen(path) ? theme()->text_primary : PIVOTHEAD_QUIET, 0);
}

static void words_draw(void) {
	char card[128];
	metro_lower(tr("system_sd_card"), card, sizeof(card));

	// The same twice: large, a word for every folder, and small, all of it.
	static char line[sizeof(card) + 3 * PATH_MAX_LEN];
	size_t used = (size_t)snprintf(line, sizeof(line), "%s", card);
	lv_obj_clean(head.strip);
	word_add(card, strlen(root_path));
	for (const char *at = path + strlen(root_path); *at == '/';) {
		const char *name = at + 1;
		size_t length = strcspn(name, "/");
		char text[NAME_MAX + 1];
		snprintf(text, sizeof(text), "%.*s", (int)length, name);
		at = name + length;
		word_add(text, (size_t)(at - path));
		used += (size_t)snprintf(line + used, sizeof(line) - used, " / %s", text);
	}

	// The strip stands at its end, with as much of the way there as has room;
	// a name wider than the page is read from its beginning.
	lv_obj_t *strip = head.strip;
	lv_obj_set_style_pad_right(strip, SETTINGSROW_LEFT, 0);
	lv_obj_update_layout(strip);
	lv_obj_t *last = lv_obj_get_child(strip, -1);
	int32_t start = lv_obj_get_x(last);
	int32_t end = start + lv_obj_get_width(last) + 2 * SETTINGSROW_LEFT - lv_obj_get_width(strip);
	lv_obj_scroll_to_x(strip, LV_MAX(LV_MIN(start, end), 0), LV_ANIM_OFF);

	// Too long, it loses its first folders: the last ones say where one is.
	const lv_font_t *font = fonts_metro(false);
	const char *from = line;
	static char shown[sizeof(line) + 8];
	snprintf(shown, sizeof(shown), "%s", line);
	for (;;) {
		lv_point_t size;
		lv_text_get_size(&size, shown, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		const char *next = strstr(from, " / ");
		if (size.x <= row_width || !next) {
			break;
		}
		from = next + 3;
		snprintf(shown, sizeof(shown), "\xE2\x80\xA6 / %s", from);
	}
	lv_label_set_text(path_line, at_root() ? "" : shown);
}

// ---------------------------------------------------------------------------
// the rows
// ---------------------------------------------------------------------------

static int entry_y(int index) {
	return index < dir_count ? index * DIR_PITCH : dir_count * DIR_PITCH + (index - dir_count) * FILE_PITCH;
}

static int entry_at(int y) {
	int dirs = dir_count * DIR_PITCH;
	return y < dirs ? y / DIR_PITCH : dir_count + (y - dirs) / FILE_PITCH;
}

static void row_bind(row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	row->index = index;
	bool there = index >= 0 && index < entry_count;
	lv_obj_set_hidden(row->button, !there);
	if (!there) {
		return;
	}

	entry_t *entry = &entries[index];
	lv_obj_set_y(row->button, entry_y(index));
	lv_obj_set_height(row->button, entry->dir ? DIR_PITCH : FILE_PITCH);

	lv_image_set_src(row->glyph, glyph_for(entry));
	// What can be entered stands out from what cannot.
	lv_obj_set_style_image_recolor(row->glyph, entry->dir ? theme()->text_primary : theme()->text_secondary, 0);
	lv_obj_set_style_image_recolor_opa(row->glyph, LV_OPA_COVER, 0);

	bool menu = mode != MODE_PICK;
	lv_obj_set_hidden(row->menu, !menu);
	metrolist_name(row->name, entry->name,
				   row_width - GLYPH_WIDTH - METROLIST_GAP - (menu ? MENU_WIDTH + METROLIST_GAP : 0), 2);

	if (!entry->dir && entry->size == SIZE_UNREAD) {
		char full[FULL_PATH_LEN];
		struct stat st;
		bool known = child_path(entry->name, full, sizeof(full)) && lstat(full, &st) == 0 && !S_ISDIR(st.st_mode);
		entry->size = known ? (long long)st.st_size : SIZE_UNKNOWN;
	}
	lv_obj_set_hidden(row->line, entry->size < 0);
	if (entry->size >= 0) {
		char text[24];
		human_size(entry->size, text, sizeof(text));
		lv_label_set_text(row->line, text);
	}
}

static void rows_window(void) {
	int first = entry_at(lv_obj_get_scroll_y(file_list)) - 1; // one of overdraw above
	first = LV_MAX(LV_MIN(first, entry_count - ROW_POOL), 0);
	for (int i = first; i < first + ROW_POOL; i++) {
		row_bind(&rows[i % ROW_POOL], i < entry_count ? i : -1);
	}
}

static void list_scrolled_cb(lv_event_t *e) {
	(void)e;
	if (entries) { // not while the page is left, with its rows as they were
		rows_window();
	}
}

static entry_t *row_entry(const row_t *row) {
	return metrolist_dragged() || row->index < 0 || row->index >= entry_count ? NULL : &entries[row->index];
}

static void row_clicked_cb(lv_event_t *e) {
	const entry_t *entry = row_entry(lv_event_get_user_data(e));
	if (!entry) {
		return;
	}

	char full[PATH_MAX_LEN];
	if (!child_path(entry->name, full, sizeof(full))) {
		gui_notify_popup("files_too_deep");
		return;
	}
	// A folder may be called "Live.wav", which was taken for a file unasked.
	struct stat st;
	if (entry->dir || (lstat(full, &st) == 0 && S_ISDIR(st.st_mode))) {
		folder_go(full);
		return;
	}

	// A text file opens to be read and a picture to be looked at. Any other
	// file has nothing to open into, and the tap does nothing: the menu is what
	// the three dots are for, and a row that opens a menu when pressed anywhere
	// is a row that opens one every time a scroll ends on it.
	const char *ext = ext_of(entry->name);
	if (ext_in(ext, EXT_TEXT)) {
		if (!textview_open(full)) {
			gui_notify_popup("files_text_unreadable");
		}
	} else if (ext_in(ext, EXT_IMAGE)) {
		imageview_open(full);
	}
}

// ---------------------------------------------------------------------------
// what can be done with an entry
// ---------------------------------------------------------------------------

static void delete_confirmed(void *user) {
	(void)user;
	char full[FULL_PATH_LEN];
	if (!acting_on[0]) {
		return; // the card it was on is gone
	}
	if (child_path(acting_on, full, sizeof(full))) {
		op_start(OP_DELETE, full, "");
	} else {
		gui_notify_popup("files_too_deep");
	}
}

static void menu_delete_action(void *user) {
	(void)user;
	// The name goes in the question, because on a list of forty rows the one the
	// menu belongs to is not obvious by the time the dialog is up. Formatted
	// here and passed as the title: confirm_show() puts its message through
	// tr(), and a file name is not a translation key.
	char question[sizeof(acting_on) + 64];
	snprintf(question, sizeof(question), tr("files_delete_x_question"), acting_on);
	confirm_show(question, NULL, "delete", delete_confirmed, NULL);
}

static void pick_show(op_t op) {
	pick_op = op;
	snprintf(pick_from, sizeof(pick_from), "%s", path);
	pick_from_scroll = lv_obj_get_scroll_y(file_list);
	mode = MODE_PICK;
	snprintf(path, sizeof(path), "%s", root_path);
	page_draw(0);
}

static void menu_move_action(void *user) {
	(void)user;
	pick_show(OP_MOVE);
}

static void menu_copy_action(void *user) {
	(void)user;
	pick_show(OP_COPY);
}

static void name_show(bool new_folder) {
	naming_new_folder = new_folder;
	mode = MODE_NAME;
	lv_textarea_set_text(name_field, new_folder ? "" : acting_on);
	keyboard_reset(name_keyboard);
	keyboard_set_field(name_keyboard, name_field);
	page_draw(lv_obj_get_scroll_y(file_list));
}

static void menu_rename_action(void *user) {
	(void)user;
	name_show(false);
}

static void newdir_btn_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		name_show(true);
	}
}

static void row_menu_cb(lv_event_t *e) {
	const entry_t *entry = row_entry(lv_event_get_user_data(e));
	if (!entry) {
		return;
	}
	snprintf(acting_on, sizeof(acting_on), "%s", entry->name);

	static const popover_item_t items[] = {
		{"rename", menu_rename_action, NULL, false},
		{"files_move_to", menu_move_action, NULL, false},
		{"files_copy_to", menu_copy_action, NULL, false},
		{"delete", menu_delete_action, NULL, false},
	};
	popover_show(lv_event_get_current_target(e), items, 4);
}

// Back to the folder as it was, from a name or a destination.
static void browse_again(void) {
	int scroll = lv_obj_get_scroll_y(file_list);
	if (mode == MODE_PICK) {
		snprintf(path, sizeof(path), "%s", pick_from);
		scroll = pick_from_scroll;
	}
	mode = MODE_BROWSE;
	page_draw(scroll);
}

static void close_btn_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		browse_again();
	}
}

static void pick_here_cb(lv_event_t *e) {
	(void)e;
	char source[FULL_PATH_LEN], target[FULL_PATH_LEN];
	int wrote = snprintf(source, sizeof(source), "%s/%s", pick_from, acting_on);
	if (wrote < 0 || (size_t)wrote >= sizeof(source) || !child_path(acting_on, target, sizeof(target))) {
		gui_notify_popup("files_too_deep");
		return;
	}
	if (strcmp(path, pick_from) == 0) {
		gui_notify_popup("files_it_is_already_there");
		return;
	}
	// A move would make the folder unreachable, a copy would not end.
	if (filetree_within(path, source)) {
		gui_notify_popup("files_move_into_itself");
		return;
	}
	if (exists(target)) {
		gui_notify_popup("files_name_taken");
		return;
	}
	browse_again();
	op_start(pick_op, source, target);
}

// A name that would step outside the folder on screen, or overwrite the parent,
// is not a name: everything here joins `path` with a slash, and a '/' in the
// middle of that is a path and not a file name.
static bool name_is_usable(const char *name) {
	return name[0] && strcmp(name, ".") != 0 && strcmp(name, "..") != 0 && strchr(name, '/') == NULL;
}

// Whether `target` is `from` itself under other capitals, which a card takes for
// the same name.
static bool only_case_differs(const char *from, const char *target) {
	struct stat a, b;
	return strcmp(from, target) != 0 && strcasecmp(from, target) == 0 && lstat(from, &a) == 0 &&
		   lstat(target, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

// By way of another name: a card asked to rename a file to itself does nothing.
// That name shows in the list, should the power go in between.
static bool rename_case(const char *from, const char *target) {
	char between[FULL_PATH_LEN];
	int wrote = snprintf(between, sizeof(between), "%s~", from);
	if (wrote < 0 || (size_t)wrote >= sizeof(between) || exists(between) || rename(from, between) != 0) {
		return false;
	}
	if (rename(between, target) == 0) {
		return true;
	}
	rename(between, from);
	return false;
}

static void name_accept_cb(lv_event_t *e) {
	(void)e;
	if (!gui_card_available()) {
		page_draw(0);
		return;
	}

	const char *name = lv_textarea_get_text(name_field);
	char target[FULL_PATH_LEN];
	if (!name_is_usable(name) || !child_path(name, target, sizeof(target))) {
		gui_notify_popup("files_name_invalid");
		return;
	}

	// Neither a rename nor a new folder may quietly take the place of something
	// that is already there, which for a rename would be a file deleted by
	// typing.
	char from[FULL_PATH_LEN];
	bool has_from = !naming_new_folder && child_path(acting_on, from, sizeof(from));
	bool recased = has_from && only_case_differs(from, target);
	if (exists(target) && !recased) {
		gui_notify_popup("files_name_taken");
		return;
	}

	if (naming_new_folder) {
		if (mkdir(target, 0777) != 0) {
			gui_notify_popup("files_create_failed");
		}
	} else {
		if (has_from && (recased ? rename_case(from, target) : rename(from, target) == 0)) {
			storage_card_files_recheck(); // a renamed database is a missing one
		} else {
			gui_notify_popup("files_could_not_rename_it");
		}
	}
	browse_again();
}

// ---------------------------------------------------------------------------
// the page
// ---------------------------------------------------------------------------

static void card_back(void) { page_draw(0); }

static bool card_drawn; // whether the page shows a card

// The list goes with its card, or it would be used on the next one put in.
static void watch_cb(lv_timer_t *timer) {
	(void)timer;
	if (card_drawn && !gui_card_available()) {
		page_draw(0);
	}
}

// Reads the folder and draws it, scrolled to `scroll` as far as it goes.
static void page_draw(int scroll) {
	bool card = gui_card_available();
	card_drawn = card;
	if (!card) {
		mode = MODE_BROWSE;
		acting_on[0] = '\0';
		snprintf(path, sizeof(path), "%s", root_path);
	}
	// The folder may have gone with whatever changed the card meanwhile.
	while (card && !at_root() && !exists(path)) {
		*strrchr(path, '/') = '\0';
		if (mode == MODE_NAME) {
			mode = MODE_BROWSE; // the name was for something in there
		}
	}

	pivothead_set_heading(&head, mode == MODE_BROWSE ? "file_explorer"
						  : mode == MODE_NAME		 ? (naming_new_folder ? "files_new_folder" : "rename")
						  : pick_op == OP_MOVE		 ? "files_move_to"
													 : "files_copy_to");
	words_draw();
	lv_obj_set_hidden(newdir_btn, !card || mode != MODE_BROWSE);
	lv_obj_set_hidden(close_btn, mode == MODE_BROWSE);
	lv_obj_set_hidden(name_layer, mode != MODE_NAME);
	lv_obj_set_hidden(pick_foot, mode != MODE_PICK);
	lv_label_set_text(pick_name, acting_on);
	settingsrow_set_name(pick_here, pick_op == OP_MOVE ? "files_move_here" : "files_copy_here");

	if (!card) {
		entries_free();
		gridpage_show_no_card(file_list, nothing_panel, card_back);
		return;
	}
	gridpage_show_empty(file_list, nothing_panel, false);

	read_folder();
	for (int i = 0; i < ROW_POOL; i++) {
		rows[i].index = -2;
	}
	lv_label_set_text(empty_label, tr("files_this_folder_is_empty"));
	lv_obj_set_hidden(empty_label, entry_count > 0 || mode == MODE_PICK);
	lv_obj_set_height(file_list, g_cfg->screen_height - list_top - (mode == MODE_PICK ? FOOT_HEIGHT : 0));
	metrolist_set_height(file_list, list_body, entry_y(entry_count));
	lv_obj_scroll_to_y(file_list, scroll, LV_ANIM_OFF);
	rows_window();
}

// The way back goes up a folder while there is one to go up to, and off the page
// from the card's root -- which is the same thing the music browser does. From a
// name it leads to the folder, and so it does from the root of a destination.
static bool back_guard(void) {
	if (mode == MODE_NAME || (mode == MODE_PICK && at_root())) {
		browse_again();
		return true;
	}
	if (at_root()) {
		return false;
	}
	char up[PATH_MAX_LEN];
	snprintf(up, sizeof(up), "%s", path);
	*strrchr(up, '/') = '\0';
	folder_go(up);
	return true;
}

static bool back_guard_peek(void) { return mode != MODE_BROWSE || !at_root(); }

static bool just_opened; // drawn by filespage_open(): not again once it is there

static void loaded_cb(lv_event_t *e) {
	(void)e;
	if (!just_opened) {
		page_draw(lv_obj_get_scroll_y(file_list));
	}
	just_opened = false;
}

// The rows stay as they are, for the picture a swipe back to them takes.
static void unloaded_cb(lv_event_t *e) {
	(void)e;
	entries_free();
}

void filespage_open(void) {
	mode = MODE_BROWSE;
	snprintf(path, sizeof(path), "%s", root_path);
	page_draw(0);
	just_opened = lv_screen_active() != filespage_screen;
	switch_screen(filespage_screen);
}

static void build_name_layer(int top) {
	name_layer = lv_obj_create(filespage_screen);
	lv_obj_remove_style_all(name_layer);
	lv_obj_set_size(name_layer, g_cfg->screen_width, g_cfg->screen_height - top);
	lv_obj_set_pos(name_layer, 0, top);
	lv_obj_add_style(name_layer, &theme_style_screen, 0);
	lv_obj_set_style_bg_opa(name_layer, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(name_layer, false);

	name_field = lv_textarea_create(name_layer);
	lv_textarea_set_one_line(name_field, true);
	lv_textarea_set_max_length(name_field, NAME_MAX);
	lv_textarea_set_placeholder_text(name_field, tr("name"));
	lv_obj_set_size(name_field, row_width, 62);
	lv_obj_set_scrollbar_mode(name_field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_pos(name_field, SETTINGSROW_LEFT, NAME_FIELD_Y);
	lv_obj_add_style(name_field, &theme_style_card, 0);
	lv_obj_set_style_radius(name_field, 0, 0);
	lv_obj_set_style_border_width(name_field, 0, 0);
	lv_obj_set_style_shadow_width(name_field, 0, 0);
	lv_obj_set_style_pad_all(name_field, 14, 0);
	lv_obj_set_style_text_font(name_field, fonts_metro_line(), 0);
	keyboard_style_caret(name_field);

	switcher_attach_back_gesture(name_layer);
	name_keyboard = keyboard_create(name_layer, g_cfg->screen_width, 316, name_field, NULL, "ok", name_accept_cb, NULL);
}

static void build_pick_foot(void) {
	pick_foot = lv_obj_create(filespage_screen);
	lv_obj_remove_style_all(pick_foot);
	lv_obj_set_size(pick_foot, row_width, FOOT_HEIGHT);
	lv_obj_set_pos(pick_foot, SETTINGSROW_LEFT, g_cfg->screen_height - FOOT_HEIGHT);
	lv_obj_set_scrollable(pick_foot, false);

	pick_name = lv_label_create(pick_foot);
	lv_label_set_long_mode(pick_name, LV_LABEL_LONG_DOT);
	lv_obj_set_size(pick_name, lv_pct(100), lv_font_get_line_height(fonts_metro_line()));
	lv_obj_set_y(pick_name, 20);
	lv_obj_add_style(pick_name, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(pick_name, fonts_metro_line(), 0);

	lv_obj_t *button = dialog_button(pick_foot, "files_move_here", true, pick_here_cb, NULL);
	lv_obj_align(button, LV_ALIGN_BOTTOM_LEFT, 0, -SETTINGSROW_LEFT);
	pick_here = lv_obj_get_child(button, 0);
}

void filespage_init(gui_config_t *cfg) {
	g_cfg = cfg;
	snprintf(root_path, sizeof(root_path), "%s", cfg->sd_root_path ? cfg->sd_root_path : "/");
	snprintf(path, sizeof(path), "%s", root_path);
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;
	int page_top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;
	list_top = page_top + PATH_LINE_HEIGHT;

	lv_obj_set_scrollable(filespage_screen, false); // or a page swiped right takes its heading along
	lv_obj_add_style(filespage_screen, &theme_style_screen, 0);
	pivothead_build(&head, filespage_screen, cfg, "file_explorer", cfg->screen_width - cfg->padding - METROLIST_BUTTON);
	player_sheet_attach_drag(head.heading, true);

	path_line = lv_label_create(filespage_screen);
	lv_label_set_long_mode(path_line, LV_LABEL_LONG_DOT);
	lv_obj_set_size(path_line, row_width, lv_font_get_line_height(fonts_metro(false)));
	lv_obj_set_pos(path_line, SETTINGSROW_LEFT, page_top);
	lv_obj_add_style(path_line, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(path_line, fonts_metro(false), 0);

	// The one thing on this page that is about the folder rather than about an
	// entry in it, so it is a corner button and not a row of the menu.
	newdir_btn = metrolist_button(filespage_screen, cfg, 0, &icon_folder_new, newdir_btn_cb);
	close_btn = metrolist_button(filespage_screen, cfg, 0, &icon_close, close_btn_cb);

	file_list = metrolist_create(filespage_screen, cfg, list_top, NULL, list_scrolled_cb, &list_body, &empty_label);
	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &rows[i];
		row->button = metrolist_row(list_body, FILE_PITCH, row_clicked_cb, row);
		row->glyph = lv_image_create(row->button);
		lv_obj_add_style(row->glyph, &theme_style_icon, 0);
		metrolist_row_text(row->button, &row->name, &row->line);
		row->menu = metrolist_row_menu(row->button, row_menu_cb, row);
		row->index = -1;
	}
	nothing_panel = gridpage_empty_panel(filespage_screen, cfg, &icon_sd_card, "sd_card_missing", NULL);

	build_pick_foot();
	int32_t words_top = lv_obj_get_style_y(head.strip, LV_PART_MAIN);
	build_name_layer(words_top);
	lv_obj_move_foreground(head.heading); // whose longer letters reach into that

	lv_obj_add_event_cb(filespage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(filespage_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
	pagetimer_bind(lv_timer_create(watch_cb, 1000, NULL), filespage_screen, NULL);
	switcher_set_back_guard(filespage_screen, back_guard);
	switcher_set_back_guard_peek(filespage_screen, back_guard_peek);
}
