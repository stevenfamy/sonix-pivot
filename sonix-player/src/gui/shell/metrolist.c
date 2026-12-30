#include "metrolist.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"

bool metrolist_dragged(void) {
	return pivothead_swiped() || player_sheet_drag_active() || switcher_back_drag_active();
}

static lv_obj_t *picture_button(lv_obj_t *parent, int size, const lv_image_dsc_t *icon, lv_event_cb_t clicked,
								void *user) {
	lv_obj_t *button = lv_button_create(parent);
	lv_obj_remove_style_all(button);
	lv_obj_set_size(button, size, size);
	lv_obj_add_event_cb(button, clicked, LV_EVENT_CLICKED, user);

	lv_obj_t *image = lv_image_create(button);
	lv_image_set_src(image, icon);
	lv_obj_add_style(image, &theme_style_icon, 0);
	lv_obj_center(image);
	return button;
}

lv_obj_t *metrolist_button(lv_obj_t *screen, gui_config_t *cfg, int slot, const lv_image_dsc_t *icon,
						   lv_event_cb_t clicked) {
	lv_obj_t *button = picture_button(screen, METROLIST_BUTTON, icon, clicked, NULL);
	lv_obj_align(button, LV_ALIGN_TOP_RIGHT, -cfg->padding - slot * (METROLIST_BUTTON + 6), cfg->padding + cfg->top_bar_height);
	return button;
}

lv_obj_t *metrolist_create(lv_obj_t *screen, gui_config_t *cfg, int top, pivothead_turn_t turn, lv_event_cb_t scrolled,
						   lv_obj_t **body_out, lv_obj_t **empty_out) {
	lv_obj_t *list = lv_obj_create(screen);
	lv_obj_set_size(list, lv_pct(100), cfg->screen_height - top);
	lv_obj_set_pos(list, 0, top);
	lv_obj_set_style_bg_opa(list, 0, 0);
	lv_obj_set_style_border_width(list, 0, 0);
	lv_obj_set_style_radius(list, 0, 0);
	lv_obj_set_style_pad_hor(list, SETTINGSROW_LEFT, 0);
	lv_obj_set_style_pad_ver(list, 0, 0);
	lv_obj_set_scroll_dir(list, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
	if (scrolled) {
		lv_obj_add_event_cb(list, scrolled, LV_EVENT_SCROLL, NULL);
	}

	lv_obj_t *body = lv_obj_create(list);
	lv_obj_remove_style_all(body);
	lv_obj_set_size(body, lv_pct(100), 1);
	lv_obj_set_pos(body, 0, 0);
	lv_obj_set_scrollable(body, false);
	lv_obj_set_event_bubble(body, true);

	lv_obj_t *empty = lv_label_create(list);
	lv_label_set_text(empty, "");
	lv_obj_set_width(empty, lv_pct(100));
	lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(empty, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(empty, fonts_metro_line(), 0);
	lv_obj_set_y(empty, METROLIST_GAP);
	lv_obj_set_hidden(empty, true);

	// Not bubbling to the screen, which has a drag of its own for the player.
	switcher_attach_back_gesture(list);
	player_sheet_attach_drag(list, true);
	if (turn) {
		pivothead_swipe(list, turn);
	}

	*body_out = body;
	*empty_out = empty;
	return list;
}

void metrolist_place(lv_obj_t *list, gui_config_t *cfg, lv_obj_t *screen, int top) {
	if (lv_obj_get_parent(list) == screen) {
		return;
	}
	lv_obj_set_parent(list, screen);
	lv_obj_set_pos(list, 0, top);
	lv_obj_set_height(list, cfg->screen_height - top);
}

lv_obj_t *metrolist_row(lv_obj_t *body, int height, lv_event_cb_t clicked, void *user) {
	lv_obj_t *row = lv_button_create(body);
	settingsrow_plain(row);
	lv_obj_set_height(row, height);
	lv_obj_set_style_pad_ver(row, 0, 0);
	lv_obj_set_style_pad_column(row, METROLIST_GAP, 0);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_hidden(row, true);
	lv_obj_add_event_cb(row, clicked, LV_EVENT_CLICKED, user);
	return row;
}

void metrolist_row_text(lv_obj_t *row, lv_obj_t **name_out, lv_obj_t **line_out) {
	lv_obj_t *box = lv_obj_create(row);
	lv_obj_remove_style_all(box);
	lv_obj_set_height(box, LV_SIZE_CONTENT);
	lv_obj_set_flex_grow(box, 1);
	lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scrollable(box, false);
	lv_obj_set_clickable(box, false); // the row's own press

	lv_obj_t *name = lv_label_create(box);
	lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
	lv_obj_set_width(name, lv_pct(100));

	lv_obj_t *line = lv_label_create(box);
	lv_label_set_long_mode(line, LV_LABEL_LONG_DOT);
	lv_obj_set_size(line, lv_pct(100), lv_font_get_line_height(fonts_metro(false)));
	lv_obj_add_style(line, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(line, fonts_metro(false), 0);

	*name_out = name;
	*line_out = line;
}

static void keep_cb(lv_event_t *e) { lv_event_stop_bubbling(e); }

lv_obj_t *metrolist_row_menu(lv_obj_t *row, lv_event_cb_t clicked, void *user) {
	lv_obj_t *button = picture_button(row, 52, &icon_ellipsis_vertical, clicked, user);
	// A swipe may start on it, a tap on it is not one on the row.
	lv_obj_set_event_bubble(button, true);
	lv_obj_add_event_cb(button, keep_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(button, keep_cb, LV_EVENT_LONG_PRESSED, NULL);
	return button;
}

void metrolist_set_height(lv_obj_t *list, lv_obj_t *body, int height) {
	lv_obj_set_height(body, LV_MAX(height, 1));
	lv_obj_update_layout(list);
	lv_obj_readjust_scroll(list, LV_ANIM_OFF);
}

lv_obj_t *metrolist_row_bar(lv_obj_t *line) {
	lv_obj_t *bar = lv_bar_create(lv_obj_get_parent(line));
	lv_obj_remove_style_all(bar);
	lv_obj_set_size(bar, lv_pct(100), 4);
	lv_obj_set_style_margin_top(bar, 6, 0);
	lv_obj_set_clickable(bar, false);
	lv_bar_set_range(bar, 0, 1000);
	lv_obj_add_style(bar, &theme_style_tile, 0);
	lv_obj_add_style(bar, &theme_style_accent_bg, LV_PART_INDICATOR);
	lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
	return bar;
}

void metrolist_bar_set(lv_obj_t *bar, double position, double duration) {
	lv_obj_set_hidden(bar, duration <= 0);
	if (duration > 0) {
		lv_bar_set_value(bar, (int)(LV_MIN(position / duration, 1.0) * 1000), LV_ANIM_OFF);
	}
}

void metrolist_name(lv_obj_t *label, const char *text, int width, int lines) {
	lv_point_t size;
	lv_text_get_size(&size, text, fonts_metro_row(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	bool fits = size.x <= width;
	const lv_font_t *font = fits ? fonts_metro_row() : fonts_metro_line();
	int most = fits ? 1 : lines;
	lv_obj_set_style_text_font(label, font, 0);
	// A cap and not a height is what puts the dots at the end of the last line.
	lv_obj_set_style_max_height(
		label, most * lv_font_get_line_height(font) + (most - 1) * lv_obj_get_style_text_line_space(label, LV_PART_MAIN), 0);
	lv_label_set_text(label, text);
}
