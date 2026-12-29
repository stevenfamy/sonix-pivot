#include "dialog.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

#define BAND_PAD 28 // level with the names of the settings
#define BUTTON_HEIGHT 64
#define BLOCK_GAP 4 // the quick panel's
#define MENU_WIDTH 340
#define MENU_ROW_HEIGHT 66

void dialog_veil(lv_obj_t *veil) {
	lv_obj_remove_style_all(veil);
	lv_obj_set_size(veil, lv_pct(100), lv_pct(100));
	lv_obj_set_pos(veil, 0, 0);
	lv_obj_set_style_bg_color(veil, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(veil, LV_OPA_60, 0);
	lv_obj_set_scrollable(veil, false);
	lv_obj_set_clickable(veil, true);
	lv_obj_set_hidden(veil, true);
}

void dialog_band(lv_obj_t *band) {
	lv_obj_remove_style_all(band);
	lv_obj_set_size(band, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_add_style(band, &theme_style_card, 0);
	lv_obj_set_style_pad_all(band, BAND_PAD, 0);
	lv_obj_set_style_pad_row(band, 14, 0);
	lv_obj_set_scrollable(band, false);
	lv_obj_set_clickable(band, true); // a tap on it is not a tap beside it
	lv_obj_set_event_bubble(band, false);
	lv_obj_set_flex_flow(band, LV_FLEX_FLOW_COLUMN);
	lv_obj_center(band);
}

static lv_obj_t *band_label(lv_obj_t *band, const char *text, lv_style_t *ink, const lv_font_t *font) {
	lv_obj_t *label = lv_label_create(band);
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_add_style(label, ink, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_label_set_text(label, tr(text));
	return label;
}

lv_obj_t *dialog_title(lv_obj_t *band, const char *text) {
	lv_obj_t *label = band_label(band, text, &theme_style_text, fonts_metro_row());
	settingsrow_set_name(label, text);
	return label;
}

lv_obj_t *dialog_text(lv_obj_t *band, const char *text) {
	return band_label(band, text, &theme_style_text_dim, fonts_metro_line());
}

void dialog_notice(lv_obj_t *band) {
	dialog_band(band);
	lv_obj_set_style_pad_column(band, 20, 0);
	lv_obj_set_flex_flow(band, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(band, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
}

lv_obj_t *dialog_notice_text(lv_obj_t *band) {
	lv_obj_t *label = band_label(band, "", &theme_style_text, fonts_metro_line());
	lv_obj_set_flex_grow(label, 1);
	return label;
}

void dialog_bar(lv_obj_t *bar) {
	lv_obj_remove_style_all(bar);
	lv_obj_set_size(bar, lv_pct(100), 6);
	lv_obj_add_style(bar, &theme_style_slider_track, LV_PART_MAIN);
	lv_obj_add_style(bar, &theme_style_accent_bg, LV_PART_INDICATOR);
}

lv_obj_t *dialog_buttons(lv_obj_t *band) {
	lv_obj_t *buttons = lv_obj_create(band);
	lv_obj_remove_style_all(buttons);
	lv_obj_set_size(buttons, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_margin_top(buttons, 8, 0);
	lv_obj_set_style_pad_column(buttons, BLOCK_GAP, 0);
	lv_obj_set_scrollable(buttons, false);
	lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
	return buttons;
}

void dialog_block_accent(lv_obj_t *button, bool accent) {
	lv_obj_remove_style(button, &theme_style_accent_bg, 0);
	if (accent) {
		lv_obj_add_style(button, &theme_style_accent_bg, 0);
	}
}

void dialog_block(lv_obj_t *button, bool accent) {
	lv_obj_remove_style_all(button);
	lv_obj_add_style(button, &theme_style_tile, 0);
	lv_obj_add_style(button, &theme_style_tile_pressed, LV_STATE_PRESSED);
	dialog_block_accent(button, accent);
	lv_obj_set_scrollable(button, false);
}

lv_obj_t *dialog_block_label(lv_obj_t *button, const char *text) {
	lv_obj_t *label = lv_label_create(button);
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_color(label, lv_color_white(), 0);
	lv_obj_set_style_text_font(label, fonts_metro_line(), 0);
	settingsrow_set_name(label, text);
	lv_obj_center(label);
	return label;
}

lv_obj_t *dialog_button(lv_obj_t *parent, const char *text, bool accent, lv_event_cb_t cb, void *user) {
	lv_obj_t *button = lv_btn_create(parent);
	dialog_block(button, accent);
	lv_obj_set_size(button, lv_pct(100), BUTTON_HEIGHT);
	lv_obj_set_flex_grow(button, lv_obj_get_style_flex_flow(parent, 0) == LV_FLEX_FLOW_ROW); // shares a row
	lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, user);
	dialog_block_label(button, text);
	return button;
}

void dialog_menu(lv_obj_t *menu) {
	lv_obj_remove_style_all(menu);
	lv_obj_set_size(menu, MENU_WIDTH, LV_SIZE_CONTENT);
	lv_obj_set_style_max_height(menu, lv_pct(94), 0);
	lv_obj_set_style_pad_row(menu, BLOCK_GAP, 0);
	lv_obj_set_flex_flow(menu, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scroll_dir(menu, LV_DIR_VER);
	lv_obj_set_clickable(menu, true); // the gaps are not beside it
	lv_obj_set_event_bubble(menu, false);
}

lv_obj_t *dialog_menu_row(lv_obj_t *menu, const char *text, bool chosen, lv_event_cb_t cb, void *user) {
	lv_obj_t *row = lv_btn_create(menu);
	dialog_block(row, chosen);
	// One line, or taller for a text that needs two.
	lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_min_height(row, MENU_ROW_HEIGHT, 0);
	lv_obj_set_style_pad_ver(row, 12, 0);
	lv_obj_set_style_pad_hor(row, 18, 0);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, user);

	settingsrow_name(row, text);
	return row;
}
