#include "musicpivot.h"

#include <string.h>

#include "src/gui/library/medialist.h"
#include "src/gui/library/music.h"
#include "src/gui/library/playlistpage.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/switcher.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"

#define PIVOT_WORDS_MAX (TILE_ORDER_MAX + 1)
#define PIVOT_SETTINGS (-1) // the last word: music settings, whose button is on the tile page

// The Music tiles that are lists, by the ids music.c gives them. The others
// (browse, CoverFlow) are pages of their own.
static const struct {
	const char *id;
	library_list_t kind;
} SECTIONS[] = {
	{"all", LIBRARY_LIST_TRACKS},		{"albums", LIBRARY_LIST_ALBUMS},
	{"artists", LIBRARY_LIST_ARTISTS},	{"album_artists", LIBRARY_LIST_ALBUM_ARTISTS},
	{"genres", LIBRARY_LIST_GENRES},	{"years", LIBRARY_LIST_YEARS},
	{"favourites", LIBRARY_LIST_FAVOURITES}, {"most_played", LIBRARY_LIST_MOST_PLAYED},
	{"playlists", LIBRARY_LIST_PLAYLIST},
};
#define SECTION_COUNT (int)(sizeof(SECTIONS) / sizeof(SECTIONS[0]))

static pivothead_t head;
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
	library_list_t kind = SECTIONS[section_of_tile(tile)].kind;
	if (kind == LIBRARY_LIST_PLAYLIST) {
		playlistpage_open_section(replace);
	} else {
		medialist_open_section(tr(choice->entry.label), kind, replace);
	}
}

// The tile of the section music opens on, -1 when the tile page is to show.
static int start_tile(void) {
	if (!gui_card_available() || library_track_count() == 0) {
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
	return head.strip && !lv_obj_is_hidden(head.strip) ? lv_obj_get_parent(head.strip) : NULL;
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
	lv_obj_clean(head.strip);
	for (int i = 0; i < count; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)words[i]);
	}
}

void musicpivot_show(lv_obj_t *screen, gui_config_t *cfg, library_list_t kind) {
	if (!head.strip) {
		pivothead_build(&head, screen, cfg, "music", MUSICPIVOT_HEAD_RIGHT);
		player_sheet_attach_drag(head.heading, true);
	}
	bool on_screen = lv_obj_get_parent(head.strip) == screen && lv_screen_active() == screen &&
					 !lv_obj_is_hidden(head.strip);
	pivothead_move(&head, screen);
	pivothead_set_hidden(&head, false);
	pivothead_set_heading(&head, "music");
	shown_kind = kind;
	build_words();

	const char *tags[PIVOT_WORDS_MAX];
	int lit = -1;
	for (int i = 0; i < word_count; i++) {
		tags[i] = word_label(words[i]);
		int section = section_of_tile(words[i]);
		if (section >= 0 && SECTIONS[section].kind == kind) {
			lit = i;
			// What music opens on next. Not saved to the flash for this alone:
			// it goes with the next save, which the clock makes every few
			// minutes and at screen off (topbar.c).
			config_set("library", "metro_section", SECTIONS[section].id);
		}
	}
	pivothead_light(&head, tags, lit, on_screen);
}

void musicpivot_hide(lv_obj_t *screen) {
	if (!head.strip || lv_obj_get_parent(head.strip) != screen || lv_obj_is_hidden(head.strip)) return;
	pivothead_set_hidden(&head, true);
}
