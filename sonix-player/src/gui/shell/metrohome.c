#include "metrohome.h"

#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/music.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

// Room on the left for the album art strip; the words start after it.
#define METRO_STRIP_W 96
#define METRO_TOP_PAD 12
#define METRO_ROW_GAP 6

// Each row holds these two children, in this order.
#define ROW_WORD_CHILD 0
#define ROW_SUBTITLE_CHILD 1

static lv_obj_t *metro_view;
static lv_obj_t *metro_list;

static void action_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return; // a swipe across the row, not a tap on it
	}
	void (*action)(void) = (void (*)(void))lv_event_get_user_data(e);
	action();
}

static lv_obj_t *find_row(const char *label_tag) {
	if (!metro_list) return NULL;
	uint32_t count = lv_obj_get_child_count(metro_list);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *row = lv_obj_get_child(metro_list, i);
		const char *tag = lv_obj_get_user_data(row);
		if (tag && !strcmp(tag, label_tag)) return row;
	}
	return NULL;
}

void metrohome_set_subtitle(lv_obj_t *view, const char *label_tag, const char *text) {
	(void)view;
	lv_obj_t *row = find_row(label_tag);
	if (row) lv_label_set_text(lv_obj_get_child(row, ROW_SUBTITLE_CHILD), text);
}

// "ALL TRACKS ALBUMS ARTISTS ..." from the sections a page shows, in its order.
static void set_section_subtitle(const char *label_tag, tile_order_t *order) {
	const char *names[TILE_ORDER_MAX];
	int count = tile_order_count(order, TILE_VISIBLE);
	if (count > TILE_ORDER_MAX) count = TILE_ORDER_MAX;
	for (int i = 0; i < count; i++) {
		names[i] = tr(order->choices[tile_order_at(order, TILE_VISIBLE, i)].entry.label);
	}
	char text[256];
	metro_join_upper(names, count, text, sizeof text);
	metrohome_set_subtitle(metro_view, label_tag, text);
}

static void refresh_subtitles(void) {
	set_section_subtitle("music", &music_tile_order);
	set_section_subtitle("more", &app_tile_order);
}

static void screen_loaded_cb(lv_event_t *e) {
	(void)e;
	if (theme_get_mode() != THEME_MODE_METRO) return;
	refresh_subtitles();
}

static void add_row(const grid_entry_t *entry) {
	lv_obj_t *row = lv_obj_create(metro_list);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
	lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_scrollable(row, false);
	// Presses go on to the view, which carries the player and back swipes.
	lv_obj_set_event_bubble(row, true);
	lv_obj_set_user_data(row, (void *)entry->label);

	char text[128];
	lv_obj_t *word = lv_label_create(row);
	metro_lower(tr(entry->label), text, sizeof text);
	lv_label_set_text(word, text);
	lv_label_set_long_mode(word, LV_LABEL_LONG_CLIP);
	lv_obj_set_width(word, lv_pct(100));
	lv_obj_add_style(word, &theme_style_text, 0);
	lv_obj_set_style_text_font(word, fonts_metro(true), 0);

	lv_obj_t *subtitle = lv_label_create(row);
	lv_label_set_text(subtitle, "");
	lv_label_set_long_mode(subtitle, LV_LABEL_LONG_CLIP);
	lv_obj_set_width(subtitle, lv_pct(100));
	lv_obj_add_style(subtitle, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(subtitle, fonts_metro(false), 0);

	// The entries array is the caller's and short-lived: keep only what the
	// tap needs, as the grid's tiles do.
	if (entry->target) {
		lv_obj_add_event_cb(row, switch_screen_cb, LV_EVENT_CLICKED, *entry->target);
	} else if (entry->action) {
		lv_obj_add_event_cb(row, action_cb, LV_EVENT_CLICKED, (void *)entry->action);
	} else {
		lv_obj_add_style(word, &theme_style_text_dim, 0);
	}
}

void metrohome_set_entries(lv_obj_t *view, const grid_entry_t *entries, int count) {
	(void)view;
	if (!metro_list) return;
	lv_obj_clean(metro_list);
	for (int i = 0; i < count; i++) {
		add_row(&entries[i]);
	}
	refresh_subtitles();
}

lv_obj_t *metrohome_build(lv_obj_t *screen, gui_config_t *cfg) {
	lv_obj_t *view = lv_obj_create(screen);
	lv_obj_remove_style_all(view);
	lv_obj_set_size(view, cfg->screen_width, cfg->screen_height - cfg->top_bar_height);
	lv_obj_set_pos(view, 0, cfg->top_bar_height);
	lv_obj_set_style_bg_color(view, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(view, LV_OPA_COVER, 0);
	lv_obj_set_scroll_dir(view, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(view, LV_SCROLLBAR_MODE_ACTIVE);
	lv_obj_set_scroll_elastic(view, false);

	lv_obj_t *list = lv_obj_create(view);
	lv_obj_remove_style_all(list);
	lv_obj_set_size(list, cfg->screen_width - METRO_STRIP_W, LV_SIZE_CONTENT);
	lv_obj_set_pos(list, METRO_STRIP_W, 0);
	lv_obj_set_style_pad_top(list, METRO_TOP_PAD, 0);
	lv_obj_set_style_pad_bottom(list, METRO_TOP_PAD, 0);
	lv_obj_set_style_pad_row(list, METRO_ROW_GAP, 0);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scrollable(list, false);
	lv_obj_set_event_bubble(list, true);

	metro_view = view;
	metro_list = list;

	player_sheet_attach_drag(view, true);
	switcher_attach_back_gesture(view);
	lv_obj_add_event_cb(screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);

	lv_obj_set_hidden(view, true);
	return view;
}

void metrohome_release_artwork(void) {}
