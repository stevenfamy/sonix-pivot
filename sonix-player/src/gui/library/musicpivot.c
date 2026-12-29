#include "musicpivot.h"

#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/medialist.h"
#include "src/gui/library/music.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"

// The words start level with the rows' covers and names.
#define PIVOT_LEFT 29
#define PIVOT_WORD_GAP 24
#define STRIP_HEIGHT 86
#define HEAD_LEFT 22
#define HEAD_BASELINE 134 // the line the heading stands on; its top is under the status bar
#define PIVOT_QUIET lv_color_hex(0x6e6e6e)

#define PIVOT_WORDS_MAX (TILE_ORDER_MAX + 1)
#define PIVOT_SETTINGS (-1) // the last word: music settings, whose button is on the tile page

// The Music tiles that are lists, by the ids music.c gives them. The others
// (playlists, browse, CoverFlow) are pages of their own.
static const struct {
	const char *id;
	library_list_t kind;
} SECTIONS[] = {
	{"all", LIBRARY_LIST_TRACKS},		{"albums", LIBRARY_LIST_ALBUMS},
	{"artists", LIBRARY_LIST_ARTISTS},	{"album_artists", LIBRARY_LIST_ALBUM_ARTISTS},
	{"genres", LIBRARY_LIST_GENRES},	{"years", LIBRARY_LIST_YEARS},
	{"favourites", LIBRARY_LIST_FAVOURITES}, {"most_played", LIBRARY_LIST_MOST_PLAYED},
};
#define SECTION_COUNT (int)(sizeof(SECTIONS) / sizeof(SECTIONS[0]))

static lv_obj_t *strip;
static lv_obj_t *heading;
static int bar_height;
static int words[PIVOT_WORDS_MAX]; // each word's tile, or PIVOT_SETTINGS
static int word_count;
static library_list_t shown_kind;

static int section_of_tile(int tile) {
	for (int i = 0; tile >= 0 && i < SECTION_COUNT; i++) {
		if (!strcmp(SECTIONS[i].id, music_tile_order.choices[tile].id)) return i;
	}
	return -1;
}

static const char *word_label(int tile) {
	return tile == PIVOT_SETTINGS ? "settings" : music_tile_order.choices[tile].entry.label;
}

bool musicpivot_has(library_list_t kind) {
	for (int i = 0; i < tile_order_count(&music_tile_order, TILE_VISIBLE); i++) {
		int section = section_of_tile(tile_order_at(&music_tile_order, TILE_VISIBLE, i));
		if (section >= 0 && SECTIONS[section].kind == kind) return true;
	}
	return false;
}

static void open_section(int tile, bool replace) {
	const tile_choice_t *choice = &music_tile_order.choices[tile];
	medialist_open_section(tr(choice->entry.label), SECTIONS[section_of_tile(tile)].kind, replace);
}

// The tile of the section music opens on, -1 when the tile page is to show.
static int start_tile(void) {
	if (theme_get_mode() != THEME_MODE_METRO || !gui_card_available() || library_track_count() == 0) {
		return -1;
	}
	const char *ids[TILE_ORDER_MAX];
	int tiles[TILE_ORDER_MAX];
	int count = 0;
	for (int i = 0; i < tile_order_count(&music_tile_order, TILE_VISIBLE); i++) {
		int tile = tile_order_at(&music_tile_order, TILE_VISIBLE, i);
		if (section_of_tile(tile) >= 0) {
			ids[count] = music_tile_order.choices[tile].id;
			tiles[count++] = tile;
		}
	}
	int pick = metro_pick_section(config_get("library", "metro_section", NULL), ids, count);
	return pick < 0 ? -1 : tiles[pick];
}

bool musicpivot_open(bool history) {
	int tile = start_tile();
	if (tile < 0) return false;
	open_section(tile, !history);
	return true;
}

lv_obj_t *musicpivot_page(lv_obj_t *tile_page) {
	if (start_tile() < 0) return tile_page;
	return strip && !lv_obj_is_hidden(strip) ? lv_obj_get_parent(strip) : NULL;
}

static void word_clicked_cb(lv_event_t *e) {
	// A list with rows chosen keeps them: the way out of that is its own close
	// button, not a stray touch up here.
	if (player_sheet_drag_active() || switcher_back_drag_active() || medialist_selecting()) return;
	int tile = (int)(intptr_t)lv_event_get_user_data(e);
	if (tile == PIVOT_SETTINGS) {
		switch_screen(musicsettings_screen);
		return;
	}
	int section = section_of_tile(tile);
	if (section < 0) {
		music_tile_order.choices[tile].entry.action();
	} else if (SECTIONS[section].kind != shown_kind) {
		open_section(tile, true);
	}
}

static void heading_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) return;
	back_btn_cb(e);
}

static void build_heading(lv_obj_t *screen, gui_config_t *cfg) {
	bar_height = cfg->top_bar_height;
	heading = lv_label_create(screen);
	lv_label_set_long_mode(heading, LV_LABEL_LONG_CLIP);
	lv_obj_set_width(heading, MUSICPIVOT_HEAD_RIGHT - HEAD_LEFT);
	lv_obj_add_style(heading, &theme_style_text, 0);
	lv_obj_set_clickable(heading, true);
	lv_obj_add_event_cb(heading, heading_clicked_cb, LV_EVENT_CLICKED, NULL);
	player_sheet_attach_drag(heading, true);
	switcher_attach_back_gesture(heading);
}

// The word Home has for this page, in the largest size that has room.
static void set_heading(void) {
	char text[128];
	metro_lower(tr("music"), text, sizeof text);
	const lv_font_t *const sizes[] = {fonts_metro_heading(), fonts_metro(true), fonts_metro_fit()};
	const lv_font_t *font = sizes[0];
	for (int i = 0; i < 3; i++) {
		lv_point_t size;
		font = sizes[i];
		lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x <= MUSICPIVOT_HEAD_RIGHT - HEAD_LEFT) break;
	}
	lv_label_set_text(heading, text);
	lv_obj_set_style_text_font(heading, font, 0);
	lv_obj_set_height(heading, lv_font_get_line_height(font));
	lv_obj_set_pos(heading, HEAD_LEFT, HEAD_BASELINE - (lv_font_get_line_height(font) - font->base_line));
}

bool musicpivot_heading(lv_obj_t *screen, pageflip_word_t *head, int *strip_top, int *strip_bottom) {
	if (!strip || lv_obj_get_parent(strip) != screen || lv_obj_is_hidden(strip)) return false;
	if (strip_top || strip_bottom) {
		lv_area_t at;
		lv_obj_update_layout(strip);
		lv_obj_get_coords(strip, &at);
		if (strip_top) *strip_top = at.y1 + 10; // below the page's buttons, above the words
		if (strip_bottom) *strip_bottom = at.y2 + 1;
	}
	return !head || pageflip_word_read(heading, bar_height, head);
}

// Fills the strip with the Music tiles in the user's order. Only when they have
// changed: this also runs from a tap on one of the words, which must not be
// deleted under its own event.
static void build_words(void) {
	int now[PIVOT_WORDS_MAX];
	int count = tile_order_count(&music_tile_order, TILE_VISIBLE);
	for (int i = 0; i < count; i++) {
		now[i] = tile_order_at(&music_tile_order, TILE_VISIBLE, i);
	}
	now[count++] = PIVOT_SETTINGS;
	if (count == word_count && !memcmp(now, words, (size_t)count * sizeof(now[0]))) return;

	memcpy(words, now, (size_t)count * sizeof(now[0]));
	word_count = count;
	lv_obj_clean(strip);
	for (int i = 0; i < count; i++) {
		lv_obj_t *word = lv_label_create(strip);
		lv_obj_set_style_text_font(word, fonts_metro_fit(), 0);
		lv_obj_set_clickable(word, true);
		lv_obj_set_ext_click_area(word, PIVOT_WORD_GAP / 2);
		lv_obj_add_event_cb(word, word_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)words[i]);
	}
}

void musicpivot_show(lv_obj_t *screen, gui_config_t *cfg, library_list_t kind) {
	if (!strip) {
		strip = lv_obj_create(screen);
		lv_obj_remove_style_all(strip);
		build_heading(screen, cfg);
		lv_obj_set_size(strip, cfg->screen_width, STRIP_HEIGHT);
		lv_obj_set_pos(strip, 0, settingsrow_content_top(cfg) + MUSICPIVOT_HEIGHT - STRIP_HEIGHT);
		lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW);
		lv_obj_set_style_pad_left(strip, PIVOT_LEFT, 0);
		lv_obj_set_style_pad_column(strip, PIVOT_WORD_GAP, 0);
		lv_obj_set_scroll_dir(strip, LV_DIR_HOR);
		lv_obj_set_scrollbar_mode(strip, LV_SCROLLBAR_MODE_OFF);
		lv_obj_set_scroll_elastic(strip, false);
	}
	bool on_screen = lv_obj_get_parent(strip) == screen && lv_screen_active() == screen && !lv_obj_is_hidden(strip);
	if (lv_obj_get_parent(strip) != screen) {
		lv_obj_set_parent(strip, screen);
		lv_obj_set_parent(heading, screen);
	}
	lv_obj_set_hidden(strip, false);
	lv_obj_set_hidden(heading, false);
	set_heading();
	back_btn_sync_visibility(); // the heading is the way back
	shown_kind = kind;
	build_words();

	lv_obj_t *current = NULL;
	for (int i = 0; i < word_count; i++) {
		lv_obj_t *word = lv_obj_get_child(strip, i);
		int section = section_of_tile(words[i]);
		bool lit = section >= 0 && SECTIONS[section].kind == kind;
		char text[128];
		metro_lower(tr(word_label(words[i])), text, sizeof text);
		lv_label_set_text(word, text);
		lv_obj_set_style_text_color(word, lit ? theme()->text_primary : PIVOT_QUIET, 0);
		if (lit) {
			current = word;
			// What music opens on next. Not saved to the flash for this alone:
			// it goes with the next save, which the clock makes every few
			// minutes and at screen off (topbar.c).
			config_set("library", "metro_section", SECTIONS[section].id);
		}
	}

	// Room after the last word, so that it too can come to the left edge.
	lv_obj_update_layout(strip);
	int32_t last = lv_obj_get_width(lv_obj_get_child(strip, word_count - 1));
	int32_t room = (int32_t)cfg->screen_width - PIVOT_LEFT - last;
	lv_obj_set_style_pad_right(strip, room > 0 ? room : 0, 0);
	lv_obj_update_layout(strip);
	if (current) lv_obj_scroll_to_x(strip, lv_obj_get_x(current), on_screen ? LV_ANIM_ON : LV_ANIM_OFF);
}

void musicpivot_hide(lv_obj_t *screen) {
	if (!strip || lv_obj_get_parent(strip) != screen || lv_obj_is_hidden(strip)) return;
	lv_obj_set_hidden(strip, true);
	lv_obj_set_hidden(heading, true);
	back_btn_sync_visibility();
}
