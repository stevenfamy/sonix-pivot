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
#define PIVOT_QUIET lv_color_hex(0x6e6e6e)

static pivothead_t *heads[3]; // music, Stats and its top 50

static void heading_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) return;
	back_btn_cb(e);
}

void pivothead_build(pivothead_t *head, lv_obj_t *screen, gui_config_t *cfg, const char *home, int right) {
	for (int i = 0; i < 3; i++) {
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
	lv_obj_set_pos(strip, 0, settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT - STRIP_HEIGHT);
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
	player_sheet_attach_drag(heading, true);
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

void pivothead_set_heading(pivothead_t *head, const char *tag) {
	char text[128];
	metro_lower(tr(tag), text, sizeof text);
	const lv_font_t *const sizes[] = {fonts_metro_heading(), fonts_metro(true), fonts_metro_fit()};
	const lv_font_t *font = sizes[0];
	for (int i = 0; i < 3; i++) {
		lv_point_t size;
		font = sizes[i];
		lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x <= head->right - HEAD_LEFT) break;
	}
	lv_label_set_text(head->heading, text);
	lv_obj_set_style_text_font(head->heading, font, 0);
	lv_obj_set_height(head->heading, lv_font_get_line_height(font));
	lv_obj_set_pos(head->heading, HEAD_LEFT, HEAD_BASELINE - (lv_font_get_line_height(font) - font->base_line));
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
		lv_obj_set_style_text_color(word, i == lit ? theme()->text_primary : PIVOT_QUIET, 0);
	}
	// Room after the last word, so that it too can come to the left edge.
	lv_obj_update_layout(strip);
	int32_t room = lv_obj_get_width(strip) - PIVOT_LEFT - lv_obj_get_width(lv_obj_get_child(strip, count - 1));
	lv_obj_set_style_pad_right(strip, room > 0 ? room : 0, 0);
	lv_obj_update_layout(strip);
	if (lit >= 0) {
		int32_t x = lv_obj_get_x(lv_obj_get_child(strip, lit));
		lv_obj_scroll_to_x(strip, x, slide ? LV_ANIM_ON : LV_ANIM_OFF);
	}
}

static pivothead_t *on_screen(lv_obj_t *screen) {
	for (int i = 0; screen && i < 3 && heads[i]; i++) {
		if (lv_obj_get_parent(heads[i]->strip) == screen && !lv_obj_is_hidden(heads[i]->strip)) return heads[i];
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
