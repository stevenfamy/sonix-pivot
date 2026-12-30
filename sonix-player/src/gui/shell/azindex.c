#include "azindex.h"

#include <stdlib.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/device/power.h"

#define BUCKETS LIBRARY_INDEX_BUCKETS
#define HIDE_MS 1500 // it covers the three dots of a row, so not for long

#define SQUARE_SIZE 64
#define SQUARE_RIGHT 15 // from the edge of the screen
#define TOP 8			// of the square and of the letters, under the top of the list

#define COLUMNS 5
#define TILE_WIDTH 78
#define TILE_HEIGHT 84
#define TILE_GAP 8
#define TILES_LEFT 29

static const char *const TEXT[BUCKETS] = {"#", "a", "b", "c", "d", "e", "f", "g", "h", "i",
										  "j", "k", "l", "m", "n", "o", "p", "q", "r", "s",
										  "t", "u", "v", "w", "x", "y", "z", "\xE2\x80\xA6"};

struct azindex {
	lv_obj_t *list;
	void (*jump)(void *user, int bucket);
	void *user;

	lv_obj_t *square;
	int letter; // the bucket it shows
	bool enabled;
	int first[BUCKETS];
};

// One page is on screen at a time, so there is one of each.
static azindex_t *shown; // whose square is up
static lv_timer_t *hide_timer;
static lv_obj_t *grid; // the letters, built when they are opened and deleted after
static azindex_t *grid_of;

static void square_hide(void) {
	if (shown) {
		lv_obj_set_hidden(shown->square, true);
		shown = NULL;
	}
	lv_timer_pause(hide_timer);
}

static void hide_timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (shown && lv_obj_has_state(shown->square, LV_STATE_PRESSED)) {
		return; // not from under the finger
	}
	square_hide();
}

void azindex_flash(azindex_t *ix, int row) {
	if (!ix || !ix->enabled) {
		return;
	}
	// The bucket that starts last at or above the row, whichever way the list runs.
	int letter = 0;
	int start = -1;
	for (int i = 0; i < BUCKETS; i++) {
		if (ix->first[i] > start && ix->first[i] <= row) {
			start = ix->first[i];
			letter = i;
		}
	}
	if (letter != ix->letter) {
		ix->letter = letter;
		lv_label_set_text_static(ix->square, TEXT[letter]);
	}
	if (shown != ix) {
		square_hide();
		shown = ix;
		lv_obj_set_hidden(ix->square, false);
	}
	lv_timer_reset(hide_timer);
	lv_timer_resume(hide_timer);
}

// ---------------------------------------------------------------------------
// All the letters
// ---------------------------------------------------------------------------

lv_obj_t *azindex_grid(void) { return grid; }

bool azindex_close(void) {
	if (!grid) {
		return false;
	}
	lv_obj_delete(grid);
	grid = NULL;
	grid_of = NULL;
	return true;
}

static void grid_paint(void) {
	for (int i = 0; i < BUCKETS; i++) {
		lv_obj_t *tile = lv_obj_get_child(grid, i);
		bool any = grid_of->first[i] >= 0;
		lv_obj_set_style_bg_color(tile, any ? theme()->accent : lv_color_hex(0x1f1f1f), 0);
		lv_obj_set_style_text_color(tile, any ? lv_color_white() : PIVOTHEAD_QUIET, 0);
	}
}

static void grid_clicked_cb(lv_event_t *e) {
	lv_indev_t *indev = lv_indev_active();
	if (metrolist_dragged() || !indev) {
		return;
	}
	azindex_t *ix = lv_event_get_user_data(e);
	lv_point_t at;
	lv_area_t area;
	lv_indev_get_point(indev, &at);
	lv_obj_get_coords(grid, &area);
	// The gaps belong to the letters beside them; the rest of the page closes.
	int x = at.x - area.x1 - TILES_LEFT + TILE_GAP / 2;
	int y = at.y - area.y1 - TOP + TILE_GAP / 2;
	int bucket = BUCKETS;
	if (x >= 0 && y >= 0 && x < COLUMNS * (TILE_WIDTH + TILE_GAP)) {
		bucket = y / (TILE_HEIGHT + TILE_GAP) * COLUMNS + x / (TILE_WIDTH + TILE_GAP);
	}
	if (bucket < BUCKETS && ix->first[bucket] < 0) {
		return;
	}
	azindex_close();
	if (bucket < BUCKETS) {
		ix->jump(ix->user, bucket);
		// The letter that was asked for, also where the end of the list or the
		// start of a line of covers leaves another one at the top.
		if (ix->first[bucket] >= 0) {
			azindex_flash(ix, ix->first[bucket]);
		}
	}
}

// A letter in the corner of a block.
static lv_obj_t *block_create(lv_obj_t *parent, int width, int height, int left, int above) {
	lv_obj_t *block = lv_label_create(parent);
	lv_obj_set_size(block, width, height);
	lv_obj_set_style_pad_left(block, left, 0);
	lv_obj_set_style_pad_top(block, above, 0);
	lv_obj_set_style_text_font(block, fonts_metro_heading_least(), 0);
	lv_obj_set_style_bg_opa(block, LV_OPA_COVER, 0);
	return block;
}

static void square_clicked_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	square_hide();
	azindex_close();
	grid_of = lv_event_get_user_data(e);

	lv_obj_t *list = grid_of->list;
	grid = lv_obj_create(lv_obj_get_parent(list));
	lv_obj_remove_style_all(grid);
	lv_obj_add_style(grid, &theme_style_screen, 0);
	lv_obj_set_pos(grid, lv_obj_get_x(list), lv_obj_get_y(list));
	lv_obj_set_size(grid, lv_obj_get_width(list), lv_obj_get_height(list));
	lv_obj_set_scrollable(grid, false);
	lv_obj_add_event_cb(grid, grid_clicked_cb, LV_EVENT_CLICKED, grid_of);
	switcher_attach_back_gesture(grid);
	player_sheet_attach_drag(grid, true);

	for (int i = 0; i < BUCKETS; i++) {
		lv_obj_t *tile = block_create(grid, TILE_WIDTH, TILE_HEIGHT, 8, 24);
		lv_label_set_text_static(tile, TEXT[i]);
		lv_obj_set_pos(tile, TILES_LEFT + i % COLUMNS * (TILE_WIDTH + TILE_GAP),
					   TOP + i / COLUMNS * (TILE_HEIGHT + TILE_GAP));
	}
	grid_paint();
}

// ---------------------------------------------------------------------------

void azindex_set_rows(azindex_t *ix, const int first[LIBRARY_INDEX_BUCKETS], int count) {
	if (!ix) {
		return;
	}
	ix->enabled = first && count >= AZINDEX_MIN_ROWS;
	if (ix->enabled) {
		memcpy(ix->first, first, sizeof(ix->first));
	}
	if (shown == ix) {
		square_hide();
	}
	if (grid_of == ix) {
		if (ix->enabled) {
			grid_paint();
		} else {
			azindex_close();
		}
	}
}

static void screen_unloaded_cb(lv_event_t *e) {
	azindex_t *ix = lv_event_get_user_data(e);
	if (shown == ix) {
		square_hide();
	}
	if (grid_of == ix) {
		azindex_close();
	}
}

azindex_t *azindex_create(lv_obj_t *list, void (*jump)(void *user, int bucket), void *user) {
	azindex_t *ix = calloc(1, sizeof(*ix));
	if (!ix) {
		return NULL;
	}
	ix->list = list;
	ix->jump = jump;
	ix->user = user;

	// On the list and not over it: a drag that starts on the square is one on the
	// list, and scrolls it, goes back or brings the player in.
	ix->square = block_create(list, SQUARE_SIZE, SQUARE_SIZE, 10, 2);
	lv_label_set_text_static(ix->square, TEXT[0]);
	lv_obj_add_style(ix->square, &theme_style_accent_bg, 0);
	lv_obj_set_style_text_color(ix->square, lv_color_white(), 0);
	lv_obj_set_floating(ix->square, true);
	lv_obj_align(ix->square, LV_ALIGN_TOP_RIGHT, lv_obj_get_style_pad_right(list, 0) - SQUARE_RIGHT, TOP);
	lv_obj_set_scrollable(ix->square, false);
	lv_obj_set_clickable(ix->square, true);
	lv_obj_set_event_bubble(ix->square, true);
	lv_obj_set_hidden(ix->square, true);
	lv_obj_add_event_cb(ix->square, square_clicked_cb, LV_EVENT_CLICKED, ix);
	lv_obj_add_event_cb(lv_obj_get_screen(list), screen_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, ix);

	if (!hide_timer) {
		hide_timer = lv_timer_create(hide_timer_cb, HIDE_MS, NULL);
		lv_timer_pause(hide_timer);
		power_pause_in_standby(hide_timer);
	}
	return ix;
}
