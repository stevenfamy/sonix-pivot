#include "chapters.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/device/power.h"
#include "src/system/playback/audiobook.h"
#include "src/system/playback/device_state.h"
#include "src/system/core/lang.h"

lv_obj_t *chapters_screen;

// Room for a name on two lines and the grey line under it. A small set of rows
// rides the scroll position, however many chapters there are.
#define ROW_HEIGHT 88
#define ROW_PITCH (ROW_HEIGHT + 4)
#define ROW_POOL 10
#define WATCH_MS 1000

static lv_obj_t *list, *list_body, *empty_label;
static int row_width;

typedef struct {
	lv_obj_t *button, *name, *line;
	int index; // the place in the list, -1 for none
} row_t;
static row_t rows[ROW_POOL];

// What the rows were drawn from.
static bool listing_parts; // a folder book lists its files here instead: each file is a chapter
static int listed_count;
static int playing;		   // the row being listened to, -1 for none
static double book_length; // 0 while it is not known
static unsigned book_serial;

// Only while the page is on screen: the book goes on under it.
static lv_timer_t *watch;

static void format_clock(double seconds, char *out, size_t out_size) {
	if (seconds < 0) {
		seconds = 0;
	}
	long total = (long)seconds;
	long hours = total / 3600;
	long minutes = (total % 3600) / 60;
	long secs = total % 60;

	if (hours > 0) {
		snprintf(out, out_size, "%ld:%02ld:%02ld", hours, minutes, secs);
	} else {
		snprintf(out, out_size, "%ld:%02ld", minutes, secs);
	}
}

// "31 min", "1 h 05 min".
static void format_length(double seconds, char *out, size_t out_size) {
	int minutes = LV_MAX((int)(seconds + 30) / 60, 1);
	if (minutes < 60) {
		snprintf(out, out_size, "%d min", minutes);
	} else {
		snprintf(out, out_size, "%d h %02d min", minutes / 60, minutes % 60);
	}
}

static void chapter_play(int index) {
	double start = 0;
	if (!audiobook_chapter(index, NULL, 0, &start)) {
		return;
	}

	device_state_seek(start);
	// The position is written straight away rather than at the next ten-second
	// tick: jumping to a chapter and then switching the player off immediately
	// is normal with a book.
	audiobook_note_position(start, 0, true);

	player_refresh_now_playing();
	back_btn_cb(NULL); // back to the player, which is where the jump is heard
}

// Starts part `index` of the folder book from its beginning, with the book's
// parts as the queue again, whatever the queue had become.
static void part_play(int index) {
	int count = audiobook_part_count();
	if (index < 0 || index >= count) {
		return;
	}
	char **paths = calloc((size_t)count, sizeof(char *));
	if (!paths) {
		return;
	}
	int filled = 0;
	for (int i = 0; i < count; i++) {
		char path[512];
		if (!audiobook_part(i, NULL, 0, path, sizeof(path)) || !(paths[filled] = strdup(path))) {
			break;
		}
		filled++;
	}
	if (filled == count) {
		device_state_play_list_ordered((const char *const *)paths, count, index);
	}
	for (int i = 0; i < filled; i++) {
		free(paths[i]);
	}
	free(paths);

	player_refresh_now_playing();
	back_btn_cb(NULL);
}

static void row_clicked_cb(lv_event_t *e) {
	const row_t *row = lv_event_get_user_data(e);
	// Another book, or another part of this one, since the rows were drawn: the
	// watch is about to draw them again.
	if (metrolist_dragged() || row->index < 0 || audiobook_serial() != book_serial) {
		return;
	}
	if (listing_parts) {
		part_play(row->index);
	} else {
		chapter_play(row->index);
	}
}

// Where a chapter starts and how long it is, or which of the files a part is:
// how long those are is not known without opening them.
static bool row_texts(int index, char *title, size_t title_size, char *line, size_t line_size) {
	if (listing_parts) {
		snprintf(line, line_size, "%d / %d", index + 1, listed_count);
		return audiobook_part(index, title, title_size, NULL, 0);
	}
	double start = 0, end = book_length;
	if (!audiobook_chapter(index, title, title_size, &start)) {
		return false;
	}
	audiobook_chapter(index + 1, NULL, 0, &end);

	char clock[24], length[24];
	format_clock(start, clock, sizeof(clock));
	format_length(end - start, length, sizeof(length));
	snprintf(line, line_size, end > start ? "%s · %s" : "%s", clock, length);
	return true;
}

static void row_bind(row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	row->index = index;
	char title[192] = "", line[64] = "";
	bool there = index >= 0 && row_texts(index, title, sizeof(title), line, sizeof(line));
	lv_obj_set_hidden(row->button, !there);
	if (!there) {
		return;
	}
	lv_obj_set_y(row->button, index * ROW_PITCH);
	metrolist_name(row->name, title[0] ? title : tr("chapter"), row_width, 2);
	lv_label_set_text(row->line, line);
	lv_obj_remove_style(row->name, &theme_style_accent_text, 0);
	if (index == playing) {
		lv_obj_add_style(row->name, &theme_style_accent_text, 0);
	}
}

static void rows_window(void) {
	int first = lv_obj_get_scroll_y(list) / ROW_PITCH - 1; // one above what is in view
	first = LV_MAX(LV_MIN(first, listed_count - ROW_POOL), 0);
	for (int i = first; i < first + ROW_POOL; i++) {
		row_bind(&rows[i % ROW_POOL], i < listed_count ? i : -1);
	}
}

static void scrolled_cb(lv_event_t *e) {
	(void)e;
	rows_window();
}

// Draws the list as the book is now, unless that is how it is drawn already.
static void list_draw(bool always) {
	device_state_t state;
	device_state_get(&state);
	unsigned serial = audiobook_serial();
	bool parts = audiobook_part_count() > 1;
	int now = parts ? audiobook_part_current() : audiobook_chapter_at(state.progress_current_secs);
	if (!always && serial == book_serial && now == playing && state.progress_total_secs == book_length) {
		return;
	}
	book_serial = serial;
	listing_parts = parts;
	listed_count = parts ? audiobook_part_count() : audiobook_chapter_count();
	playing = now;
	book_length = state.progress_total_secs;

	for (int i = 0; i < ROW_POOL; i++) {
		rows[i].index = -2;
	}
	metrolist_set_height(list, list_body, listed_count * ROW_PITCH);
	rows_window();
	lv_obj_set_hidden(empty_label, listed_count > 0);
}

static void watch_cb(lv_timer_t *timer) {
	(void)timer;
	list_draw(false);
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	lv_label_set_text(empty_label, tr("chapters_empty"));
	list_draw(true);
	// Open on the chapter being listened to rather than at the top, with the one
	// before it above: on a book with sixty chapters, the one that matters is the
	// one playing.
	lv_obj_scroll_to_y(list, LV_MAX(playing - 1, 0) * ROW_PITCH, LV_ANIM_OFF);
	lv_timer_resume(watch);
}

static void unloaded_cb(lv_event_t *e) {
	(void)e;
	lv_timer_pause(watch);
}

static void pressed_cb(lv_event_t *e) {
	(void)e;
	player_sheet_drag_drop();
}

void chapters_open(void) {
	player_sheet_close(false);
	switch_screen(chapters_screen);
	switcher_set_player_return(chapters_screen);
}

void chapters_init(gui_config_t *cfg) {
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;

	lv_obj_add_style(chapters_screen, &theme_style_screen, 0);
	settingsrow_title(chapters_screen, cfg, "chapters");

	list = metrolist_create(chapters_screen, cfg, settingsrow_content_top(cfg), NULL, scrolled_cb, &list_body,
							&empty_label);
	// No player-sheet swipe here, for the queue page's reason: it would slide
	// the sheet over the list being read. The swipe-back still works.
	lv_obj_add_event_cb(list, pressed_cb, LV_EVENT_PRESSED, NULL);
	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &rows[i];
		row->button = metrolist_row(list_body, ROW_HEIGHT, row_clicked_cb, row);
		metrolist_row_text(row->button, &row->name, &row->line);
		row->index = -1;
	}

	watch = lv_timer_create(watch_cb, WATCH_MS, NULL);
	lv_timer_pause(watch);
	power_pause_in_standby(watch);
	lv_obj_add_event_cb(chapters_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(chapters_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}
