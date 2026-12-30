#include "lyricsearch.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"

lv_obj_t *lyricsearch_screen;

#define BODY_UP 72 // the heading has no words under it
#define ROW_PAD 10
#define TITLE_TOP 110 // under the ring
#define TITLE_HEIGHT 88
#define WORDS_GAP 14  // over and under the words
#define WORDS_SIDE 14 // the player's own column is as wide
#define WORDS_LINE_SPACE 8
#define APPLY_BOTTOM 22
#define LENGTH_MOST 3600 // the records of a longer track are not sorted by length (lrclib.c)

static pivothead_t head;
static lv_obj_t *list;					  // the song, and the records
static lv_obj_t *preview;				  // the words of one of them
static lv_obj_t *preview_text;			  // inside `preview`
static lv_obj_t *names, *title, *facts;	  // over the words, under the ring
static lv_obj_t *apply;					  // under the words
static int row_width;

static char file_path[1024];
static lrclib_record_t *records;
static int record_count;
static int previewing = -1; // the record whose words are up, -1 on the list
static bool saving;			// the words picked are on their way to the card

static void format_length(int seconds, char *out, size_t size) { snprintf(out, size, "%d:%02d", seconds / 60, seconds % 60); }

// "3:42 · synced · artist · album": what tells one record from the next comes
// first, where the dots of a long line do not reach it.
static void describe(const lrclib_record_t *r, char *out, size_t size) {
	char length[16] = "", kind[64];
	if (r->duration > 0) {
		format_length(r->duration, length, sizeof(length));
	}
	metro_lower(tr(r->synced ? "lyrics_synced" : "lyrics_plain"), kind, sizeof(kind));
	const char *const parts[] = {length, kind, r->artist, r->album};
	out[0] = '\0';
	for (size_t i = 0, used = 0; i < sizeof(parts) / sizeof(parts[0]) && used < size; i++) {
		if (parts[i][0]) {
			used += (size_t)snprintf(out + used, size - used, "%s%s", used ? " · " : "", parts[i]);
		}
	}
}

// The words as they are read: timed lines without their "[01:02.34]" stamps,
// and the tag lines of an LRC file ("[ar:...]") left out. Empty lines are kept,
// with a stamp or without, since they are where the verses break.
static char *readable_text(const char *text) {
	char *out = malloc(strlen(text) + 1);
	if (!out) {
		return NULL;
	}
	char *w = out;
	const char *line = text;
	while (*line) {
		const char *end = strchr(line, '\n');
		size_t len = end ? (size_t)(end - line) : strlen(line);
		const char *p = line;
		const char *stop = line + len;
		bool tag = false;
		while (p < stop && *p == '[') {
			const char *close = memchr(p, ']', (size_t)(stop - p));
			if (!close) {
				break;
			}
			tag |= p[1] < '0' || p[1] > '9';
			p = close + 1;
		}
		while (p < stop && (*p == ' ' || *p == '\t')) {
			p++;
		}
		size_t rest = (size_t)(stop - p);
		if (rest > 0 && p[rest - 1] == '\r') {
			rest--;
		}
		if (rest > 0 || !tag) {
			memcpy(w, p, rest);
			w += rest;
			*w++ = '\n';
		}
		if (!end) {
			break;
		}
		line = end + 1;
	}
	while (w > out && w[-1] == '\n') {
		w--;
	}
	*w = '\0';
	return out;
}

static void show_words(bool on) {
	pivothead_set_hidden(&head, on); // with the heading gone the ring is back
	lv_obj_set_hidden(list, on);
	lv_obj_set_hidden(names, !on);
	lv_obj_set_hidden(preview, !on);
	lv_obj_set_hidden(apply, !on);
}

static void show_list(void) {
	previewing = -1;
	show_words(false);
}

static void show_preview(int index) {
	const lrclib_record_t *r = &records[index];
	char *text = readable_text(r->text);
	if (!text) {
		return;
	}
	previewing = index;
	lv_label_set_text(preview_text, text);
	free(text);

	const char *name = r->track[0] ? r->track : "-";
	const lv_font_t *large = fonts_metro_name(false);
	lv_point_t size;
	lv_text_get_size(&size, name, large, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	if (size.x <= row_width) {
		lv_obj_set_style_text_font(title, large, 0);
		lv_obj_set_style_max_height(title, lv_font_get_line_height(large), 0);
		lv_label_set_text(title, name);
	} else {
		metrolist_name(title, name, row_width, 2);
	}
	char line[420];
	describe(r, line, sizeof(line));
	lv_label_set_text(facts, line);

	lv_obj_scroll_to_y(preview, 0, LV_ANIM_OFF);
	show_words(true);
}

// The ring and the swipe-back from the words go back to the list.
static bool back_guard(void) {
	if (previewing < 0) {
		return false;
	}
	show_list();
	return true;
}

static bool back_peek(void) { return previewing >= 0; }

static void row_clicked_cb(lv_event_t *e) {
	if (!metrolist_dragged()) {
		show_preview((int)(intptr_t)lv_event_get_user_data(e));
	}
}

typedef struct {
	char path[sizeof(file_path)];
	char *text;
	bool ok;
} save_t;

static void saved(void *user) {
	save_t *job = user;
	saving = false;
	if (job->ok) {
		// The page may have been left, or opened for another track, meanwhile.
		if (lv_screen_active() == lyricsearch_screen && strcmp(job->path, file_path) == 0 && !player_sheet_is_open() &&
			!switcher_back_drag_active()) {
			previewing = -1; // past the guard: into the player, not to the list
			back_btn_cb(NULL);
		}
		player_lyrics_reload(job->path);
		toast_success("lyrics_downloaded");
	} else {
		toast_error("lyrics_not_saved");
	}
	free(job->text);
	free(job);
}

static void *save_worker(void *user) {
	save_t *job = user;
	job->ok = lrclib_save(job->path, job->text);
	while (!gui_post(saved, job)) {
		usleep(50 * 1000); // Apply waits for this one
	}
	return NULL;
}

static void apply_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active() || previewing < 0 || saving) {
		return;
	}
	// Copies: the records go with the page, which can be left before a slow card
	// has answered.
	save_t *job = calloc(1, sizeof(*job));
	char *text = strdup(records[previewing].text);
	pthread_t thread;
	if (job && text) {
		job->text = text;
		memcpy(job->path, file_path, sizeof(job->path));
		if (pthread_create(&thread, NULL, save_worker, job) == 0) {
			pthread_detach(thread);
			saving = true;
			return;
		}
	}
	free(text);
	free(job);
	toast_error("lyrics_not_saved");
}

static void add_row(int index) {
	const lrclib_record_t *r = &records[index];
	lv_obj_t *row = metrolist_row(list, LV_SIZE_CONTENT, row_clicked_cb, (void *)(intptr_t)index);
	lv_obj_set_style_pad_ver(row, ROW_PAD, 0);
	lv_obj_set_hidden(row, false);

	lv_obj_t *name, *line;
	metrolist_row_text(row, &name, &line);
	lv_obj_add_style(name, &theme_style_text, 0);
	metrolist_name(name, r->track[0] ? r->track : "-", row_width, 2);
	char text[420];
	describe(r, text, sizeof(text));
	lv_label_set_text(line, text);
}

static bool same_length(const lrclib_record_t *r, int duration) {
	return duration > 0 && duration <= LENGTH_MOST && r->duration > 0 &&
		   LV_ABS(r->duration - duration) <= LRCLIB_DURATION_SLACK;
}

void lyricsearch_open(const char *path, const char *song, int duration, lrclib_record_t *records_in, int count) {
	lrclib_free(records, record_count);
	records = records_in;
	record_count = count;
	snprintf(file_path, sizeof(file_path), "%s", path);

	lv_obj_clean(list);
	char line[300];
	snprintf(line, sizeof(line), "%s", song);
	if (duration > 0) {
		char length[16];
		format_length(duration, length, sizeof(length));
		snprintf(line, sizeof(line), "%s · %s", song, length);
	}
	lv_label_set_text(settingsrow_line(list, ""), line);

	// The search has put those of the song's length first. All of them are made
	// at once: it answers with twenty at the most.
	bool matching = record_count > 0 && same_length(&records[0], duration);
	if (matching) {
		settingsrow_heading(list, "lyrics_same_length");
	}
	for (int i = 0; i < record_count; i++) {
		if (matching && !same_length(&records[i], duration)) {
			settingsrow_heading(list, "lyrics_other_lengths");
			matching = false;
		}
		add_row(i);
	}
	lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
	pivothead_set_heading(&head, "trackmenu_lyrics");
	show_list();

	player_sheet_close(false);
	switch_screen(lyricsearch_screen);
	switcher_set_player_return(lyricsearch_screen);
}

// Left, whichever way: the records go, they are a few hundred kilobytes at most
// but nothing needs them any more.
static void unloaded_cb(lv_event_t *e) {
	(void)e;
	show_list();
	lv_obj_clean(list);
	lv_label_set_text(preview_text, "");
	lrclib_free(records, record_count);
	records = NULL;
	record_count = 0;
}

void lyricsearch_init(gui_config_t *cfg) {
	lv_obj_set_scrollable(lyricsearch_screen, false);
	pivothead_build(&head, lyricsearch_screen, cfg, NULL, cfg->screen_width - cfg->padding);
	list = settingsrow_body(lyricsearch_screen, cfg, settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT - BODY_UP);
	lv_obj_set_style_pad_gap(list, 0, 0);
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;

	names = lv_obj_create(lyricsearch_screen);
	lv_obj_remove_style_all(names);
	lv_obj_set_pos(names, SETTINGSROW_LEFT, TITLE_TOP);
	lv_obj_set_size(names, row_width, TITLE_HEIGHT);
	lv_obj_set_scrollable(names, false);
	lv_obj_set_flex_flow(names, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(names, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	metrolist_row_text(names, &title, &facts);
	lv_obj_add_style(title, &theme_style_text, 0);
	switcher_attach_back_gesture(names);

	apply = dialog_button(lyricsearch_screen, "lyrics_apply", true, apply_cb, NULL);
	lv_obj_set_width(apply, row_width);
	lv_obj_align(apply, LV_ALIGN_BOTTOM_MID, 0, -APPLY_BOTTOM);
	lv_obj_update_layout(apply);

	// The words, as the player shows them.
	int top = TITLE_TOP + TITLE_HEIGHT + WORDS_GAP;
	preview = lv_obj_create(lyricsearch_screen);
	lv_obj_set_style_bg_opa(preview, 0, 0);
	lv_obj_set_style_border_width(preview, 0, 0);
	lv_obj_set_style_radius(preview, 0, 0);
	lv_obj_set_style_pad_ver(preview, 0, 0);
	lv_obj_set_pos(preview, 0, top);
	lv_obj_set_size(preview, lv_pct(100), cfg->screen_height - APPLY_BOTTOM - lv_obj_get_height(apply) - WORDS_GAP - top);
	lv_obj_set_style_pad_hor(preview, WORDS_SIDE, 0);
	lv_obj_set_scroll_dir(preview, LV_DIR_VER);
	switcher_attach_back_gesture(preview);

	preview_text = lv_label_create(preview);
	lv_label_set_long_mode(preview_text, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(preview_text, lv_pct(100));
	lv_obj_set_style_text_align(preview_text, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_line_space(preview_text, WORDS_LINE_SPACE, 0);
	lv_obj_add_style(preview_text, &theme_style_text, 0);
	lv_obj_set_style_text_font(preview_text, &font_ui_26, 0);
	lv_label_set_text(preview_text, "");

	show_list();

	switcher_set_back_guard(lyricsearch_screen, back_guard);
	switcher_set_back_guard_peek(lyricsearch_screen, back_peek);
	lv_obj_add_event_cb(lyricsearch_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}
