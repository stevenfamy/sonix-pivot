#include "pivothead.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

// The words start level with the rows' covers and names.
#define PIVOT_LEFT 29
#define PIVOT_WORD_GAP 24
#define STRIP_HEIGHT 86
#define HEAD_LEFT 22
#define HEAD_BASELINE 134 // the line the heading stands on; its top is under the status bar
#define SWIPE_START_PX 12
#define SWIPE_FRACTION 4 // of the width, to change the word
#define SLIDE_MS 180
// music, More, audiobooks, radio, podcasts, Stats and its top 50, two of the
// settings, six of Wireless, details, artist photo; books, files, the
// lyrics found, the podcast import and its files, the DAC, Gearboy and its
// settings, the metronome, the stopwatch, album picks, search, downloads, the artist,
// and one to spare.
#define HEADS 32

static pivothead_t *heads[HEADS];

static void heading_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) return;
	back_btn_cb(e);
}

void pivothead_build(pivothead_t *head, lv_obj_t *screen, gui_config_t *cfg, const char *home, int right) {
	for (int i = 0; i < HEADS; i++) {
		if (!heads[i]) {
			heads[i] = head;
			break;
		}
	}
	head->home = home;
	head->right = right;
	head->bar_height = cfg->top_bar_height;

	lv_obj_t *strip = head->strip = lv_obj_create(screen);
	lv_obj_remove_style_all(strip);
	lv_obj_set_size(strip, cfg->screen_width, STRIP_HEIGHT);
	lv_obj_set_pos(strip, 0, settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT - STRIP_HEIGHT + head->lower);
	lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_left(strip, PIVOT_LEFT, 0);
	lv_obj_set_style_pad_column(strip, PIVOT_WORD_GAP, 0);
	lv_obj_set_scroll_dir(strip, LV_DIR_HOR);
	lv_obj_set_scrollbar_mode(strip, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_scroll_elastic(strip, false);

	lv_obj_t *heading = head->heading = lv_label_create(screen);
	lv_label_set_long_mode(heading, LV_LABEL_LONG_CLIP);
	lv_obj_set_width(heading, right - HEAD_LEFT);
	lv_obj_add_style(heading, &theme_style_text, 0);
	lv_obj_set_clickable(heading, true);
	lv_obj_add_event_cb(heading, heading_clicked_cb, LV_EVENT_CLICKED, NULL);
	switcher_attach_back_gesture(heading);
}

void pivothead_move(pivothead_t *head, lv_obj_t *screen) {
	if (lv_obj_get_parent(head->strip) == screen) return;
	lv_obj_set_parent(head->strip, screen);
	lv_obj_set_parent(head->heading, screen);
}

void pivothead_set_hidden(pivothead_t *head, bool hidden) {
	lv_obj_set_hidden(head->strip, hidden);
	lv_obj_set_hidden(head->heading, hidden);
	back_btn_sync_visibility(); // the heading is the way back
}

// In the largest size that has room, from the one of number `i` on.
static void write_heading(pivothead_t *head, const char *text, int i) {
	const lv_font_t *const sizes[] = {fonts_metro_heading(), fonts_metro(true), fonts_metro_fit()};
	const lv_font_t *font = sizes[i];
	for (; i < 4; i++) {
		lv_point_t size;
		font = i < 3 ? sizes[i] : fonts_metro_heading_least();
		lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x <= head->right - HEAD_LEFT) break;
	}
	lv_label_set_text(head->heading, text);
	lv_obj_set_style_text_font(head->heading, font, 0);
	lv_obj_set_height(head->heading, lv_font_get_line_height(font));
	lv_obj_set_pos(head->heading, HEAD_LEFT, HEAD_BASELINE + head->lower - (lv_font_get_line_height(font) - font->base_line));
}

void pivothead_set_heading(pivothead_t *head, const char *tag) {
	char text[128];
	metro_lower(tr(tag), text, sizeof text);
	write_heading(head, text, 0);
}

void pivothead_set_name(pivothead_t *head, const char *name) {
	char text[512];
	metro_lower(name, text, sizeof text);
	lv_label_set_long_mode(head->heading, LV_LABEL_LONG_DOT);
	write_heading(head, text, 1);
}

void pivothead_add_word(pivothead_t *head, lv_event_cb_t clicked, void *user) {
	lv_obj_t *word = lv_label_create(head->strip);
	lv_obj_set_style_text_font(word, fonts_metro_fit(), 0);
	lv_obj_set_clickable(word, true);
	lv_obj_set_ext_click_area(word, PIVOT_WORD_GAP / 2);
	lv_obj_add_event_cb(word, clicked, LV_EVENT_CLICKED, user);
}

void pivothead_light(pivothead_t *head, const char *const *tags, int lit, bool slide) {
	lv_obj_t *strip = head->strip;
	int count = (int)lv_obj_get_child_count(strip);
	for (int i = 0; i < count; i++) {
		lv_obj_t *word = lv_obj_get_child(strip, i);
		char text[128];
		metro_lower(tr(tags[i]), text, sizeof text);
		lv_label_set_text(word, text);
		lv_obj_set_style_text_color(word, i == lit ? theme()->text_primary : PIVOTHEAD_QUIET, 0);
	}
	// Room after the last word, so that it too can come to the left edge. Words
	// that all fit get none, and stand still.
	lv_obj_update_layout(strip);
	lv_obj_t *last = lv_obj_get_child(strip, count - 1);
	int32_t room = lv_obj_get_width(strip) - PIVOT_LEFT - lv_obj_get_width(last);
	bool fit = lv_obj_get_x(last) <= room;
	lv_obj_set_style_pad_right(strip, fit || room < 0 ? 0 : room, 0);
	lv_obj_update_layout(strip);
	if (lit >= 0) {
		int32_t x = lv_obj_get_x(lv_obj_get_child(strip, lit));
		lv_obj_scroll_to_x(strip, x, slide ? LV_ANIM_ON : LV_ANIM_OFF);
	}
}

static bool swiped;	  // the press that is ending was one, and no tap
static bool tracking; // a press that may be one, or is

bool pivothead_swiped(void) { return swiped; }

static void swiped_clear_cb(void *unused) {
	(void)unused;
	swiped = false;
}

static void slide_x(void *obj, int32_t x) { lv_obj_set_style_translate_x(obj, x, 0); }

void pivothead_slide(lv_obj_t *body, int from) {
	if (tracking && swiped && from) return; // a finger may have the page again
	lv_anim_delete(body, slide_x);
	slide_x(body, from);
	if (!from) return;
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, body);
	lv_anim_set_exec_cb(&a, slide_x);
	lv_anim_set_values(&a, from, 0);
	lv_anim_set_duration(&a, SLIDE_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_start(&a);
}

static void swipe_cb(lv_event_t *e) {
	static lv_point_t start;
	lv_indev_t *indev = lv_indev_active();
	if (!indev) return;
	lv_event_code_t code = lv_event_get_code(e);
	lv_obj_t *body = lv_event_get_current_target(e);
	pivothead_turn_t turn = (pivothead_turn_t)lv_event_get_user_data(e);
	lv_point_t at;
	lv_indev_get_point(indev, &at);
	if (code == LV_EVENT_PRESSED) {
		start = at;
		tracking = true;
		swiped = false;
		if (turn(-1, false)) switcher_back_drag_drop();
		if (turn(1, false)) player_sheet_drag_drop();
		return;
	}
	if (!tracking) return;
	int dx = at.x - start.x, dy = at.y - start.y;
	int step = dx < 0 ? 1 : -1;
	bool there = turn(step, false);
	if (code == LV_EVENT_PRESSING) {
		if (!swiped) {
			if (lv_indev_get_scroll_obj(indev) || (LV_ABS(dy) >= SWIPE_START_PX && LV_ABS(dy) > LV_ABS(dx))) {
				tracking = false; // a scroll
				return;
			}
			if (LV_ABS(dx) < SWIPE_START_PX || LV_ABS(dx) < 2 * LV_ABS(dy)) return;
			if (!there) {
				tracking = false;
				return;
			}
			swiped = true;
			pageflip_finish(); // the finger has the page now
			lv_anim_delete(body, slide_x);
		}
		slide_x(body, there ? dx : 0);
		return;
	}
	tracking = false;
	if (!swiped) return;
	lv_async_call(swiped_clear_cb, NULL); // the CLICKED of this same gesture still has to see it
	if (there && LV_ABS(dx) > lv_obj_get_width(body) / SWIPE_FRACTION) {
		slide_x(body, 0);
		turn(step, true);
	} else {
		pivothead_slide(body, there ? dx : 0);
	}
}

void pivothead_swipe(lv_obj_t *body, pivothead_turn_t turn) {
	static const lv_event_code_t codes[] = {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED,
											LV_EVENT_PRESS_LOST};
	for (int i = 0; i < 4; i++) lv_obj_add_event_cb(body, swipe_cb, codes[i], (void *)turn);
}

static pivothead_t *on_screen(lv_obj_t *screen) {
	for (int i = 0; screen && i < HEADS && heads[i]; i++) {
		if (lv_obj_get_parent(heads[i]->strip) == screen && !lv_obj_is_hidden(heads[i]->heading)) return heads[i];
	}
	return NULL;
}

bool pivothead_read(lv_obj_t *screen, pageflip_word_t *word, int *strip_top, int *strip_bottom) {
	pivothead_t *head = on_screen(screen);
	if (!head) return false;
	if (strip_top || strip_bottom) {
		lv_area_t at;
		lv_obj_update_layout(head->strip);
		lv_obj_get_coords(head->strip, &at);
		if (strip_top) *strip_top = at.y1 + 10; // below the page's buttons, above the words
		if (strip_bottom) *strip_bottom = at.y2 + 1;
	}
	return !word || pageflip_word_read(head->heading, head->bar_height, word);
}

const char *pivothead_home(lv_obj_t *screen) {
	pivothead_t *head = on_screen(screen);
	return head ? head->home : NULL;
}
