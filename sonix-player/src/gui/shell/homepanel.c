#include "homepanel.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/medialist.h"
#include "src/gui/library/mosaic.h"
#include "src/gui/library/smartpage.h"
#include "src/gui/nowplaying/artistphoto.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pageflip.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/gui/streaming/globe.h"
#include "src/gui/streaming/radio_globe.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/power.h"
#include "src/system/playback/device_state.h"
#include "src/system/streaming/radio.h"

#define PANEL_W 408
#define HOME_PUSH 320 // Home's words start at 96: 8 px into what is left of it
#define PAD_LEFT 20
#define PAD_TOP 8
#define PAD_BOTTOM 24
#define TILE 112
#define TILE_GAP 8
#define NOW_COVER 104
#define NOW_GAP 14
#define NOW_WORDS_W (PANEL_W - PAD_LEFT - TILE_GAP - NOW_COVER - NOW_GAP)
#define HEADING_ABOVE 18
#define HEADING_BELOW 8

#define RECENT 6
#define TILES (LIBRARY_PINS_MAX + RECENT)
_Static_assert(TILES <= COVERLOADER_HOME_COUNT, "a cover slot for every square");

#define DRAG_COMMIT_PX 10
#define OPEN_FRACTION 3
#define FLICK_MIN_PX 40
#define FLICK_SPEED_PX_S 500

#define POLL_MS 200
#define SETTLE_MS 800	 // without a touch, before anything is read for a closed panel
#define KEEP_MS 20000	 // the squares are kept for this long after Home is left
#define MISSING_OPA LV_OPA_40

static lv_obj_t *home_screen, *home_view;
static lv_obj_t *panel, *body, *strip;
static lv_obj_t *now_heading, *now_box, *now_cover, *now_globe, *now_title, *now_artist;
static lv_obj_t *pins_heading, *pins_grid, *pins_hint;
static lv_obj_t *recent_heading, *recent_grid;

static bool is_open;
static lv_draw_buf_t *page_picture; // Home, while the panel slides over it

// ---------------------------------------------------------------------------
// Reading what there is to show, off the interface thread
// ---------------------------------------------------------------------------

typedef struct {
	library_pin_t items[TILES]; // the pins, then the albums
	int pins, count;
	unsigned revision;
	char *sleeves[LIBRARY_PINS_MAX]; // of a playlist, for its mosaic (mosaic_give())
	unsigned lists; // library_lists_revision() of those
	bool same_lists; // they are still those of the content before, and not read
} content_t;

typedef struct {
	lv_obj_t *box;
	lv_obj_t *image; // over the name, once there is one; the mosaic of a playlist
	cover_image_t art;
	bool waiting;
} tile_t;

static void content_free(content_t *content) {
	for (int i = 0; content && i < LIBRARY_PINS_MAX; i++) {
		free(content->sleeves[i]);
	}
	free(content);
}

static bool drag_tracking, drag_committed, drag_clicks_off;

static content_t *shown; // what the squares stand for; NULL when they are freed
static tile_t tiles[TILES];
static lv_obj_t *mosaic_loading;
static bool reading;

static void show_content(content_t *next);

static void content_read(void *user) {
	content_t *next = user;
	reading = false;
	if (drag_tracking) {
		content_free(next); // read again after the drag: the finger may be on a square
		return;
	}
	show_content(next);
}

// Its picture is a mosaic. A list that is gone has only its name.
static bool has_mosaic(const library_pin_t *pin) {
	return !pin->missing && (pin->kind == LIBRARY_PIN_PLAYLIST || pin->kind == LIBRARY_PIN_SMART);
}

static char *read_sleeves(const library_pin_t *pin) {
	char paths[MOSAIC_MAX][512];
	int count = 0;
	library_smart_t smart;
	if (pin->kind == LIBRARY_PIN_PLAYLIST) {
		count = library_playlist_sleeves(pin->value, paths, MOSAIC_MAX);
	} else if (library_smart_get(atoi(pin->value), &smart)) {
		count = library_smart_sleeves(&smart, paths, MOSAIC_MAX);
	}
	size_t size = 1;
	for (int i = 0; i < count; i++) {
		size += strlen(paths[i]) + 1;
	}
	char *all = count > 0 ? malloc(size) : NULL, *at = all;
	for (int i = 0; all && i < count; i++) {
		at = stpcpy(at, paths[i]) + 1;
	}
	if (all) {
		*at = '\0';
	}
	return all;
}

static void *reader(void *arg) {
	content_t *next = arg;
	thread_be_low_priority("home panel");
	// Not again with every half minute that plays: a smart playlist may have the
	// whole library to sort.
	unsigned lists = library_lists_revision();
	next->same_lists = next->lists == lists;
	next->lists = lists;
	next->pins = library_pins(next->items);
	next->count = next->pins + library_recent_albums(next->items + next->pins, RECENT);
	for (int i = 0; i < next->pins; i++) {
		library_pin_t *pin = &next->items[i];
		char photo[sizeof(pin->path)];
		if (pin->kind == LIBRARY_PIN_ARTIST) {
			bool has = !pin->missing && artistphoto_on_card(pin->value, pin->path, photo, sizeof(photo));
			snprintf(pin->path, sizeof(pin->path), "%s", has ? photo : "");
		} else if (has_mosaic(pin) && !next->same_lists) {
			next->sleeves[i] = read_sleeves(pin);
		}
	}
	while (!gui_post(content_read, next)) {
		usleep(100 * 1000); // or nothing would be read again
	}
	return NULL;
}

static void read_content(unsigned revision) {
	content_t *next = calloc(1, sizeof(*next));
	if (!next) {
		return;
	}
	next->revision = revision;
	next->lists = shown ? shown->lists : 0;
	pthread_t thread;
	if (pthread_create(&thread, NULL, reader, next) != 0) {
		free(next);
		return;
	}
	pthread_detach(thread);
	reading = true;
}

// ---------------------------------------------------------------------------
// The squares
// ---------------------------------------------------------------------------

static bool swiped(void) { return player_sheet_drag_active() || switcher_back_drag_active(); }

static void put_away_under_player(void);

static void open_pin(const library_pin_t *pin) {
	if (pin->missing) {
		gui_notify_popup("pin_missing");
		return;
	}
	switch (pin->kind) {
	case LIBRARY_PIN_SONG:
		player_play_file(pin->value);
		switch_screen(player_screen);
		put_away_under_player();
		break;
	case LIBRARY_PIN_ALBUM:
		medialist_open_album(pin->name, pin->value, NULL);
		break;
	case LIBRARY_PIN_ARTIST:
		medialist_open_artist_filtered(pin->value, library_artist_has_tracks(pin->value, LIBRARY_FILTER_ARTIST)
													   ? LIBRARY_FILTER_ARTIST
													   : LIBRARY_FILTER_ALBUM_ARTIST);
		break;
	case LIBRARY_PIN_PLAYLIST:
		medialist_open(pin->value, LIBRARY_LIST_PLAYLIST, LIBRARY_FILTER_NONE, pin->value);
		break;
	case LIBRARY_PIN_SMART: {
		library_smart_t smart;
		if (library_smart_get(atoi(pin->value), &smart)) {
			medialist_open(smartpage_name(&smart), LIBRARY_LIST_TRACKS, LIBRARY_FILTER_SMART, pin->value);
		}
		break;
	}
	}
}

static void tile_clicked_cb(lv_event_t *e) {
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	if (!swiped() && shown && i < shown->count) {
		library_pin_t pin = shown->items[i];
		open_pin(&pin);
	}
}

static library_pin_t held;

static void unpin(void *user) {
	(void)user;
	library_pin_remove(held.kind, held.value);
}

static const char *pin_name(const library_pin_t *pin) {
	return pin->name[0] == LIBRARY_SMART_GIVEN ? tr(pin->name + 1) : pin->name;
}

static void tile_held_cb(lv_event_t *e) {
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	if (swiped() || !shown || i >= shown->pins) {
		return;
	}
	lv_indev_wait_release(lv_indev_active()); // which the drag does not hear of
	drag_tracking = false;
	held = shown->items[i];
	confirm_show("unpin_from_home", pin_name(&held), "remove", unpin, NULL);
}

// The largest size at which no word of the name is broken in two.
static const lv_font_t *name_font(const char *name, int width) {
	const lv_font_t *const fonts[] = {&font_ui_18, &font_ui_16, &font_ui_14};
	size_t i = 0;
	for (const char *word = name; *word && i < 2;) {
		size_t len = strcspn(word, " ");
		lv_point_t size;
		char one[64];
		snprintf(one, sizeof(one), "%.*s", (int)len, word);
		lv_text_get_size(&size, one, fonts[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x > width) {
			i++;
		} else {
			word += len + strspn(word + len, " ");
		}
	}
	return fonts[i];
}

static void tile_build(int i) {
	const library_pin_t *pin = &shown->items[i];
	tile_t *tile = &tiles[i];
	bool album = i >= shown->pins;
	tile->box = lv_obj_create(album ? recent_grid : pins_grid);
	lv_obj_remove_style_all(tile->box);
	lv_obj_set_size(tile->box, TILE, TILE);
	lv_obj_add_style(tile->box, &theme_style_accent_bg, 0);
	lv_obj_set_style_opa(tile->box, LV_OPA_50, LV_STATE_PRESSED);
	if (pin->missing) {
		lv_obj_set_style_opa(tile->box, MISSING_OPA, 0);
	}
	lv_obj_set_scrollable(tile->box, false);
	lv_obj_set_event_bubble(tile->box, true);
	lv_obj_add_event_cb(tile->box, tile_clicked_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
	if (!album) {
		lv_obj_add_event_cb(tile->box, tile_held_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
	}

	lv_obj_t *name = lv_label_create(tile->box);
	lv_obj_add_style(name, &theme_style_text, 0);
	const lv_font_t *font = name_font(pin_name(pin), TILE - 12);
	lv_obj_set_style_text_font(name, font, 0);
	lv_obj_set_pos(name, 6, 6);
	lv_obj_set_width(name, TILE - 12);
	lv_obj_set_style_max_height(name, 4 * lv_font_get_line_height(font), 0);
	lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
	lv_label_set_text(name, pin_name(pin));

	if (has_mosaic(pin)) {
		tile->image = mosaic_create(tile->box, TILE, "", COVERLOADER_MOSAIC_HOME);
		if (tile->image) {
			// The sleeves alone: without any, the name stays in sight.
			lv_image_set_src(tile->image, NULL);
			lv_obj_set_style_bg_opa(tile->image, LV_OPA_TRANSP, 0);
		}
		return;
	}
	tile->image = lv_image_create(tile->box);
	if (tile->art.pixels) {
		tile->art.dsc.data = tile->art.pixels;
		lv_image_set_src(tile->image, &tile->art.dsc);
	} else if (pin->path[0] && !pin->missing) {
		tile->waiting = true;
		// Grey until it is known whether there is a picture.
		lv_obj_set_hidden(name, true);
		lv_obj_set_style_bg_color(tile->box, theme()->surface, 0);
		coverloader_request(COVERLOADER_HOME_BASE + i, pin->path, TILE);
	}
}

// From `first` on: 0, or the first of the albums.
static void clear_tiles(int first) {
	if (first == 0) {
		mosaic_loading = NULL;
		lv_obj_clean(pins_grid);
	}
	lv_obj_clean(recent_grid);
	for (int i = first; i < TILES; i++) {
		coverloader_release(COVERLOADER_HOME_BASE + i);
		cover_free(&tiles[i].art);
		memset(&tiles[i], 0, sizeof(tiles[i]));
	}
}

static void free_tiles(void) {
	clear_tiles(0);
	content_free(shown);
	shown = NULL;
}

static void show_content(content_t *next) {
	content_t *before = shown;
	if (next->same_lists) {
		if (!before) {
			content_free(next); // freed meanwhile: read again
			return;
		}
		memcpy(next->sleeves, before->sleeves, sizeof(next->sleeves));
		memset(before->sleeves, 0, sizeof(before->sleeves));
	}
	bool same_pins =
		before && before->pins == next->pins && !memcmp(before->items, next->items, next->pins * sizeof(next->items[0]));
	if (!same_pins || before->count != next->count || memcmp(before->items, next->items, sizeof(next->items))) {
		// What stays keeps its picture, or every square would blink.
		int first = same_pins ? next->pins : 0;
		cover_image_t art[TILES];
		for (int i = 0; i < TILES; i++) {
			art[i] = (cover_image_t){0};
			if (i >= first) {
				art[i] = tiles[i].art;
				memset(&tiles[i].art, 0, sizeof(tiles[i].art));
			}
		}
		clear_tiles(first);
		shown = next;
		for (int i = first; i < shown->count; i++) {
			for (int j = first; before && j < before->count && !tiles[i].art.pixels; j++) {
				if (art[j].pixels && !memcmp(&before->items[j], &shown->items[i], sizeof(shown->items[i]))) {
					tiles[i].art = art[j];
					art[j].pixels = NULL;
				}
			}
			tile_build(i);
		}
		for (int i = first; i < TILES; i++) {
			cover_free(&art[i]);
		}
	}
	shown = next;
	// The playlists may hold other records now.
	for (int i = 0; i < shown->pins; i++) {
		if (has_mosaic(&shown->items[i]) && tiles[i].image) {
			mosaic_give(tiles[i].image, shown->sleeves[i]);
			tiles[i].waiting = true;
		}
	}
	content_free(before);
	lv_obj_set_hidden(pins_hint, shown->pins > 0);
	lv_obj_set_hidden(pins_grid, shown->pins == 0);
	lv_obj_set_hidden(recent_heading, shown->count == shown->pins);
	lv_obj_set_hidden(recent_grid, shown->count == shown->pins);
}

void homepanel_covers_added(void) {
	for (int i = 0; shown && i < shown->count; i++) {
		const library_pin_t *pin = &shown->items[i];
		tile_t *tile = &tiles[i];
		if (!tile->image || tile->waiting || tile->art.pixels) {
			continue;
		}
		if (has_mosaic(pin)) {
			mosaic_again(tile->image);
			tile->waiting = true;
		} else if (pin->path[0] && !pin->missing) {
			coverloader_request(COVERLOADER_HOME_BASE + i, pin->path, TILE);
			tile->waiting = true;
		}
	}
}

// The pictures that have come.
static void take_pictures(void) {
	for (int i = 0; shown && i < shown->count; i++) {
		tile_t *tile = &tiles[i];
		if (!tile->waiting || has_mosaic(&shown->items[i])) {
			continue;
		}
		bool finished = false;
		if (coverloader_take(COVERLOADER_HOME_BASE + i, &tile->art, &finished)) {
			tile->art.dsc.data = tile->art.pixels;
			lv_image_set_src(tile->image, &tile->art.dsc);
		} else if (finished) {
			lv_obj_set_hidden(lv_obj_get_child(tile->box, 0), false);
			lv_obj_remove_local_style_prop(tile->box, LV_STYLE_BG_COLOR, 0);
		}
		tile->waiting = !finished;
	}
	// One after the other: they share their places in the cover loader.
	if (mosaic_loading && mosaic_poll(mosaic_loading)) {
		return;
	}
	mosaic_loading = NULL;
	for (int i = 0; shown && i < shown->pins; i++) {
		if (tiles[i].waiting && has_mosaic(&shown->items[i])) {
			tiles[i].waiting = false;
			if (mosaic_poll(tiles[i].image)) {
				mosaic_loading = tiles[i].image;
				return;
			}
		}
	}
}

// ---------------------------------------------------------------------------
// What is playing
// ---------------------------------------------------------------------------

static cover_image_t now_art;
static unsigned now_revision; // the player's, ~0 for none

// Leaves the glyph for a track without a cover.
static void drop_now_art(void) {
	if (now_revision == ~0u) {
		return;
	}
	lv_image_set_src(now_cover, &icon_music2);
	lv_obj_set_style_image_recolor_opa(now_cover, LV_OPA_COVER, 0);
	cover_free(&now_art);
	now_revision = ~0u;
}

static char now_shown[sizeof(((device_state_t *)0)->current_file)]; // the label may have put dots in its own

static char now_shown_artist[256];

static void show_globe(bool live) {
	static unsigned serial;
	radio_station_t station;
	if (live && !now_globe) {
		now_globe = globe_create(now_box, NOW_COVER, NOW_COVER, NOW_COVER);
		if (!now_globe) {
			return;
		}
		lv_obj_set_clickable(now_globe, false);
		serial = radio_now_serial() - 1;
	}
	if (!now_globe) {
		return;
	}
	if (live && serial != radio_now_serial() && radio_current_station(&station)) {
		serial = radio_now_serial();
		radio_globe_point(now_globe, &station, false);
	}
	lv_obj_set_hidden(now_globe, !live);
	globe_set_active(now_globe, live);
	if (live) {
		globe_update_daylight(now_globe);
	}
}

static void refresh_now(void) {
	device_state_t state;
	device_state_get(&state);
	bool any = state.live || state.current_file[0];
	lv_obj_set_hidden(now_heading, !any);
	lv_obj_set_hidden(now_box, !any);
	show_globe(state.live);
	if (!any || state.live) {
		drop_now_art();
	}
	if (!any) {
		return;
	}
	const char *slash = strrchr(state.current_file, '/');
	const char *title = state.metadata.title[0] ? state.metadata.title : slash ? slash + 1 : state.current_file;
	if (strcmp(now_shown, title)) {
		snprintf(now_shown, sizeof(now_shown), "%s", title);
		metrolist_name(now_title, title, NOW_WORDS_W, 2);
	}
	const char *artist = state.live ? state.metadata.artist : metadata_shown_artist(&state.metadata);
	if (strcmp(now_shown_artist, artist)) {
		snprintf(now_shown_artist, sizeof(now_shown_artist), "%s", artist);
		lv_label_set_text(now_artist, artist);
	}
	if (state.live || now_revision == player_cover_revision()) {
		return;
	}
	cover_image_t art;
	uint64_t id;
	bool none = !player_cover_image();
	if (none || player_cover_copy(NOW_COVER, &art, &id)) {
		drop_now_art();
		now_revision = player_cover_revision();
		if (!none) {
			now_art = art;
			now_art.dsc.data = now_art.pixels;
			lv_image_set_src(now_cover, &now_art.dsc);
			lv_obj_set_style_image_recolor_opa(now_cover, LV_OPA_TRANSP, 0);
		}
	}
}

static void now_clicked_cb(lv_event_t *e) {
	(void)e;
	if (!swiped()) {
		player_sheet_open(true);
		put_away_under_player();
	}
}

// ---------------------------------------------------------------------------
// In and out
// ---------------------------------------------------------------------------

static lv_point_t drag_start;
static uint32_t drag_began;

bool homepanel_is_open(void) { return is_open; }
bool homepanel_drag_active(void) { return drag_clicks_off; }

// The slide has got to one of its ends, or was made to.
static void slide_done(void) {
	if (drag_committed) {
		return; // a finger still has it
	}
	lv_obj_set_hidden(panel, !is_open);
	lv_obj_set_x(home_view, is_open ? HOME_PUSH : 0);
	if (page_picture) {
		lv_draw_buf_destroy(page_picture);
		page_picture = NULL;
	}
}

// The way back from the player is to Home and not to the panel. Out of sight:
// the turn to the player begins with what is still on the glass.
static void put_away_under_player(void) {
	if (is_open && player_sheet_is_open()) {
		is_open = false;
		slide_done();
	}
}

// Starts the slide, or finds it already running. False when there is none, for
// want of memory for the pictures: then the panel is simply there, or gone.
static bool slide(bool opening) {
	if (!page_picture) {
		page_picture = lv_draw_buf_create((uint32_t)lv_obj_get_width(panel), (uint32_t)lv_obj_get_height(panel),
										  LV_COLOR_FORMAT_RGB565, 0);
	}
	// What is on the glass is copied: both can go to where the slide wants them.
	lv_obj_set_hidden(panel, false);
	lv_obj_set_x(home_view, 0);
	return pageflip_slide(panel, PANEL_W, HOME_PUSH, opening, page_picture, slide_done);
}

static void go(bool to) {
	bool slides = slide(to);
	is_open = to;
	if (slides) {
		pageflip_fade_run(to);
	} else {
		slide_done();
	}
}

static void strip_clicked_cb(lv_event_t *e) {
	(void)e;
	if (!swiped()) {
		go(false);
	}
}

static bool back_closes(void) {
	if (!is_open) {
		return false;
	}
	go(false);
	return true;
}

static void clicks_on(void *unused) {
	(void)unused;
	drag_clicks_off = false;
}

// On Home, where it opens, and on the panel, where it closes.
static void drag_cb(lv_event_t *e) {
	lv_event_code_t code = lv_event_get_code(e);
	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_obj_t *scroller = is_open ? body : home_view;
	lv_point_t at;
	lv_indev_get_point(indev, &at);
	if (code == LV_EVENT_PRESSED) {
		drag_tracking = !player_sheet_is_open();
		drag_committed = drag_clicks_off = false;
		drag_start = at;
		drag_began = lv_tick_get();
		return;
	}
	if (code != LV_EVENT_PRESSING && drag_clicks_off) {
		lv_async_call(clicks_on, NULL); // after the click this ends with
	}
	if (!drag_tracking) {
		return;
	}
	int dx = at.x - drag_start.x, dy = at.y - drag_start.y;
	if (code == LV_EVENT_PRESSING) {
		if (!drag_committed) {
			if (lv_indev_get_scroll_obj(indev) || (LV_ABS(dy) >= DRAG_COMMIT_PX && LV_ABS(dy) > LV_ABS(dx))) {
				drag_tracking = false;
				return;
			}
			if (LV_ABS(dx) < DRAG_COMMIT_PX || LV_ABS(dx) < 2 * LV_ABS(dy)) {
				return;
			}
			if (is_open == (dx > 0)) {
				drag_tracking = false; // the player's way, or no way at all
				drag_clicks_off = is_open;
				return;
			}
			drag_committed = drag_clicks_off = true;
			player_sheet_drag_drop();
			lv_obj_set_scroll_dir(scroller, LV_DIR_NONE);
			slide(!is_open);
		}
		pageflip_fade_to((is_open ? PANEL_W : 0) + dx);
		return;
	}

	// Released, or lost.
	drag_tracking = false;
	if (!drag_committed) {
		return;
	}
	drag_committed = false;
	lv_obj_set_scroll_dir(scroller, LV_DIR_VER);
	int went = is_open ? -dx : dx;
	uint32_t ms = LV_MAX(lv_tick_elaps(drag_began), 1u);
	bool over = went > PANEL_W / OPEN_FRACTION;
	if (went >= FLICK_MIN_PX && (uint32_t)went * 1000 / ms >= FLICK_SPEED_PX_S) {
		over = true;
	}
	go(over ? !is_open : is_open);
}

static void attach_drag(lv_obj_t *obj) {
	lv_obj_add_event_cb(obj, drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(obj, drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(obj, drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(obj, drag_cb, LV_EVENT_PRESS_LOST, NULL);
}

// ---------------------------------------------------------------------------
// Keeping up
// ---------------------------------------------------------------------------

// The squares are made while Home stands still, so that the first pull already
// has them, and freed some time after Home is left.
static lv_timer_t *poll_timer;

static void poll_cb(lv_timer_t *timer) {
	static uint32_t seen;
	if (lv_screen_active() != home_screen || !power_screen_is_on()) {
		show_globe(false);
		if (shown && !drag_tracking && lv_tick_elaps(seen) > KEEP_MS) {
			free_tiles();
			drop_now_art();
		}
		if (!shown && !reading && lv_screen_active() != home_screen) {
			lv_timer_pause(timer); // nothing left to free; Home starts it again
		}
		return;
	}
	seen = lv_tick_get();
	if (drag_tracking || page_picture || (!is_open && lv_display_get_inactive_time(NULL) < SETTLE_MS)) {
		return; // under a finger, or moving
	}
	refresh_now();
	take_pictures();
	unsigned revision = library_home_revision();
	if (!reading && (!shown || shown->revision != revision)) {
		read_content(revision);
	}
}

static void heading_text(lv_obj_t *label, const char *tag) {
	char text[128];
	metro_lower(tr(tag), text, sizeof(text));
	const lv_font_t *font = fonts_metro_name(false);
	lv_point_t size;
	lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	if (size.x > PANEL_W - 2 * PAD_LEFT) {
		font = fonts_metro_row();
	}
	lv_obj_set_style_text_font(label, font, 0);
	lv_label_set_text(label, text);
}

// A change of language relabels every label in place, in the case of the file.
void homepanel_shown(void) {
	static char language[32];
	if (poll_timer) {
		lv_timer_resume(poll_timer);
	}
	if (strcmp(language, lang_current())) {
		snprintf(language, sizeof(language), "%s", lang_current());
		free_tiles(); // the names of the smart playlists that came with the player
	}
	heading_text(now_heading, "queue_now_playing");
	heading_text(pins_heading, "home_pins");
	heading_text(recent_heading, "home_played_lately");
	lv_label_set_text(pins_hint, tr("home_pins_none"));
}

// ---------------------------------------------------------------------------
// The menus' entry
// ---------------------------------------------------------------------------

static library_pin_t offered;

static void pin_toggle(void *user) {
	(void)user;
	if (library_pinned(offered.kind, offered.value)) {
		library_pin_remove(offered.kind, offered.value);
		toast_plain("pin_removed");
	} else if (library_pin_add(offered.kind, offered.value, offered.name)) {
		toast_success("pin_added");
	} else {
		gui_notify_popup("pins_full");
	}
}

popover_item_t homepanel_pin_item(library_pin_kind_t kind, const char *value, const char *name) {
	offered.kind = kind;
	snprintf(offered.value, sizeof(offered.value), "%s", value);
	snprintf(offered.name, sizeof(offered.name), "%s", name);
	return (popover_item_t){library_pinned(kind, value) ? "unpin_from_home" : "pin_to_home", pin_toggle, NULL, false};
}

// ---------------------------------------------------------------------------
// construction
// ---------------------------------------------------------------------------

static lv_obj_t *plain(lv_obj_t *parent, int w, int h) {
	lv_obj_t *obj = lv_obj_create(parent);
	lv_obj_remove_style_all(obj);
	lv_obj_set_size(obj, w, h);
	lv_obj_set_scrollable(obj, false);
	lv_obj_set_event_bubble(obj, true);
	return obj;
}

static lv_obj_t *text(lv_obj_t *parent, const lv_style_t *style, const lv_font_t *font, int width) {
	lv_obj_t *label = lv_label_create(parent);
	lv_obj_add_style(label, style, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_width(label, width);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_label_set_text(label, "");
	return label;
}

static lv_obj_t *heading(int above) {
	lv_obj_t *label = text(body, &theme_style_text, fonts_metro_name(false), PANEL_W - 2 * PAD_LEFT);
	lv_obj_set_style_margin_top(label, above, 0);
	lv_obj_set_style_margin_bottom(label, HEADING_BELOW, 0);
	return label;
}

static lv_obj_t *grid(void) {
	lv_obj_t *obj = plain(body, 3 * TILE + 2 * TILE_GAP, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_style_pad_gap(obj, TILE_GAP, 0);
	return obj;
}

void homepanel_build(lv_obj_t *screen, lv_obj_t *view, gui_config_t *cfg) {
	home_screen = screen;
	home_view = view;
	lv_obj_set_scrollable(screen, false); // Home stands partly outside it beside the panel

	panel = plain(screen, (int)cfg->screen_width, (int)cfg->screen_height);
	lv_obj_set_hidden(panel, true);
	body = plain(panel, PANEL_W, (int)(cfg->screen_height - cfg->top_bar_height));
	lv_obj_set_event_bubble(body, false);
	lv_obj_set_pos(body, 0, (int)cfg->top_bar_height);
	lv_obj_set_style_bg_color(body, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
	lv_obj_set_style_pad_left(body, PAD_LEFT, 0);
	lv_obj_set_style_pad_top(body, PAD_TOP, 0);
	lv_obj_set_style_pad_bottom(body, PAD_BOTTOM, 0);
	lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scrollable(body, true);
	lv_obj_set_scroll_dir(body, LV_DIR_VER);
	lv_obj_set_scroll_elastic(body, false);
	lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);
	attach_drag(body);

	strip = plain(panel, (int)cfg->screen_width - PANEL_W, (int)cfg->screen_height);
	lv_obj_set_event_bubble(strip, false);
	lv_obj_set_pos(strip, PANEL_W, 0);
	lv_obj_set_style_bg_color(strip, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(strip, PAGEFLIP_SLIDE_DARK, 0);
	lv_obj_add_event_cb(strip, strip_clicked_cb, LV_EVENT_CLICKED, NULL);
	attach_drag(strip);

	now_heading = heading(0);
	now_box = plain(body, PANEL_W - PAD_LEFT - TILE_GAP, NOW_COVER);
	lv_obj_add_event_cb(now_box, now_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_set_style_opa(now_box, LV_OPA_50, LV_STATE_PRESSED);
	now_cover = lv_image_create(now_box);
	lv_obj_set_size(now_cover, NOW_COVER, NOW_COVER);
	lv_obj_add_style(now_cover, &theme_style_tile, 0);
	lv_obj_add_style(now_cover, &theme_style_icon, 0);
	lv_image_set_inner_align(now_cover, LV_IMAGE_ALIGN_CENTER);
	lv_obj_t *words = plain(now_box, NOW_WORDS_W, LV_SIZE_CONTENT);
	lv_obj_set_clickable(words, false);
	lv_obj_set_flex_flow(words, LV_FLEX_FLOW_COLUMN);
	lv_obj_align(words, LV_ALIGN_LEFT_MID, NOW_COVER + NOW_GAP, 0);
	now_title = text(words, &theme_style_text, fonts_metro_row(), lv_pct(100));
	now_artist = text(words, &theme_style_text_dim, fonts_metro_line(), lv_pct(100));
	lv_obj_set_style_max_height(now_artist, lv_font_get_line_height(fonts_metro_line()), 0);
	lv_obj_set_hidden(now_heading, true);
	lv_obj_set_hidden(now_box, true);

	pins_heading = heading(HEADING_ABOVE);
	pins_grid = grid();
	pins_hint = text(body, &theme_style_text_dim, &font_ui_22, PANEL_W - 2 * PAD_LEFT);
	lv_label_set_long_mode(pins_hint, LV_LABEL_LONG_WRAP);
	recent_heading = heading(HEADING_ABOVE);
	recent_grid = grid();
	lv_obj_set_hidden(pins_grid, true);
	lv_obj_set_hidden(recent_heading, true);
	lv_obj_set_hidden(recent_grid, true);
	drop_now_art();
	homepanel_shown();

	attach_drag(view);
	switcher_set_back_guard(screen, back_closes);
	poll_timer = lv_timer_create(poll_cb, POLL_MS, NULL);
	power_slow_in_standby(poll_timer, KEEP_MS); // it still frees the squares
}
