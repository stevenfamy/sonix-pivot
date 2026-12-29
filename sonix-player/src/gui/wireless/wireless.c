#include "wireless.h"

#include <stdint.h>

#include "src/gui/bluetooth/btsettings.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/wireless/airplay.h"
#include "src/gui/wireless/dlna.h"
#include "src/gui/wireless/sonixlink.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/gui/wireless/wifitransfer.h"

#define CORNER_BTN_SIZE 56
#define CORNER_GAP 6
#define CORNER_BUTTONS 3 // the most a word has: Bluetooth
#define CORNER_TOP 80	 // level with the heading's letters
#define ROW_MIN_HEIGHT 72

#define WORDS 6
static const char *const word_tags[WORDS] = {"wi_fi", "bluetooth", "airplay", "transfer", "sonixlink", "dlna"};
static lv_obj_t *const *const screens[WORDS] = {&wifisettings_screen, &btsettings_screen, &airplay_screen,
												&wifitransfer_screen, &sonixlink_screen,  &dlna_screen};
static pivothead_t heads[WORDS];
static lv_obj_t *bodies[WORDS];

// -1 for a screen that is not one of the words.
static int word_of(lv_obj_t *screen) {
	for (int i = 0; i < WORDS; i++) {
		if (*screens[i] == screen) {
			return i;
		}
	}
	return -1;
}

void wireless_open(lv_obj_t *screen) {
	int from = word_of(lv_screen_active()), to = word_of(screen);
	if (from < 0 || to < 0) {
		switch_screen(screen);
		return;
	}
	if (to == from || wifitransfer_page_hold(screen)) {
		return;
	}
	switch_screen_beside(screen);
	pivothead_light(&heads[to], word_tags, from, false); // the strip as it was,
	pivothead_light(&heads[to], word_tags, to, true);	  // to move on from there
	pivothead_slide(bodies[to], (to > from ? 1 : -1) * lv_obj_get_width(bodies[to]) / 3);
}

static bool turn(int step, bool now) {
	int from = word_of(lv_screen_active()), to = from + step;
	bool there = from >= 0 && to >= 0 && to < WORDS;
	if (there && now) {
		wireless_open(*screens[to]);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	wireless_open(*screens[(intptr_t)lv_event_get_user_data(e)]);
}

static void words_loaded_cb(lv_event_t *e) {
	int word = (int)(intptr_t)lv_event_get_user_data(e);
	pivothead_set_heading(&heads[word], "wireless");
	pivothead_light(&heads[word], word_tags, word, false);
}

lv_obj_t *wireless_body(gui_config_t *cfg, lv_obj_t *screen) {
	int word = word_of(screen);
	lv_obj_set_scrollable(screen, false); // or a page swiped right takes its heading along
	// The same room on every word, or the heading would change size on the way.
	pivothead_build(&heads[word], screen, cfg, "wireless",
					cfg->screen_width - cfg->padding - CORNER_BUTTONS * (CORNER_BTN_SIZE + CORNER_GAP));
	for (int i = 0; i < WORDS; i++) {
		pivothead_add_word(&heads[word], word_clicked_cb, (void *)(intptr_t)i);
	}
	bodies[word] = settingsrow_body(screen, cfg, settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT);
	pivothead_swipe(bodies[word], turn);
	lv_obj_add_event_cb(screen, words_loaded_cb, LV_EVENT_SCREEN_LOADED, (void *)(intptr_t)word);
	lv_obj_add_event_cb(screen, words_loaded_cb, LV_EVENT_REFRESH, (void *)(intptr_t)word);
	return bodies[word];
}

lv_obj_t *wireless_corner_button(lv_obj_t *screen, gui_config_t *cfg, int slot, const lv_image_dsc_t *glyph,
								 lv_obj_t **icon_out) {
	lv_obj_t *button = lv_button_create(screen);
	lv_obj_remove_style_all(button);
	lv_obj_set_size(button, CORNER_BTN_SIZE, CORNER_BTN_SIZE);
	lv_obj_align(button, LV_ALIGN_TOP_RIGHT, -cfg->padding - slot * (CORNER_BTN_SIZE + CORNER_GAP), CORNER_TOP);

	lv_obj_t *icon = lv_image_create(button);
	lv_image_set_src(icon, glyph);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_center(icon);
	if (icon_out) {
		*icon_out = icon;
	}
	return button;
}

void wireless_row_text(lv_obj_t *row, const char *name, const char *state, bool lit) {
	lv_obj_set_style_min_height(row, ROW_MIN_HEIGHT, 0);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(row, 14, 0);

	lv_obj_t *box = lv_obj_create(row);
	lv_obj_remove_style_all(box);
	lv_obj_set_height(box, LV_SIZE_CONTENT);
	lv_obj_set_flex_grow(box, 1);
	lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scrollable(box, false);
	lv_obj_set_clickable(box, false); // the row's own press

	lv_obj_t *label = lv_label_create(box);
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, fonts_metro_row(), 0);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	// One line: the dots only come at the end of the last line there is room for.
	lv_obj_set_size(label, lv_pct(100), lv_font_get_line_height(fonts_metro_row()));
	lv_label_set_text(label, name);
	if (!state) {
		return;
	}

	char lower[128];
	metro_lower(state, lower, sizeof(lower));
	lv_obj_t *line = lv_label_create(box);
	lv_obj_set_width(line, lv_pct(100));
	lv_obj_add_style(line, lit ? &theme_style_accent_text : &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(line, fonts_metro_line(), 0);
	lv_label_set_text(line, lower);
}
