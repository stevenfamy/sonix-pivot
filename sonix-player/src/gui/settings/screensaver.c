#include "screensaver.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "lvgl/lvgl.h"

#include "src/gui/nowplaying/artistphoto.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/clocklabel.h"
#include "src/gui/shell/icons.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/theme.h"
#include "src/gui/streaming/radio_globe.h"
#include "src/system/device/clock.h"
#include "src/system/core/config.h"
#include "src/system/playback/device_state.h"
#include "src/system/device/power.h"
#include "src/system/device/screensaverpics.h"

// Movement that turns a press into a drag, and how long the slide that follows
// the release lasts. The dismiss threshold itself is a quarter of the screen,
// applied in drag_cb; short of it the panel slides back down, like the control
// centre.
#define DRAG_ENGAGE_PX 8
#define DISMISS_ANIM_MS 180

// The cover, and the air around it and the words.
#define COVER_PX 132
#define EDGE 20
#define LYRIC_MS 250
#define HORIZON_TOP 136 // under the clock

static lv_obj_t *saver;		  // the whole thing, full screen on the top layer
static lv_obj_t *back_img;	  // the picture, filling the screen
static lv_obj_t *playing_box; // what is playing
static lv_obj_t *cover_img;
static lv_obj_t *cover_note; // in its place, for what has none
static lv_obj_t *title_label;
static lv_obj_t *artist_label;
static lv_obj_t *album_label;
static lv_obj_t *lyric_label;
static lv_obj_t *clock_label;
static radio_horizon_t *horizon; // a station, instead of the box
static lv_timer_t *clock_timer;
static lv_timer_t *lyric_timer; // only while the screen is lit

static bool enabled;
static int screen_w, screen_h;

// ---------------------------------------------------------------------------
// Pictures from the card
//
// The other thing the screensaver can show: one of the JPEGs in the card's
// Screensaver folder, a different one each time the screen lights up. Which
// files qualify and which one comes up is screensaverpics.h; what is left here
// is the drawing and the pixels it owns.
//
// Nothing is decoded on this thread. The picture for the next wake is asked of
// the cover loader as the panel goes dark and is waiting, decoded, by the time
// the screen comes back -- so a wake costs a pointer swap rather than a card
// read and a JPEG with the interface thread standing still and the audio decoder
// sharing the one core with it.
// ---------------------------------------------------------------------------

static screensaver_source_t source;
// The picture on screen. Owned here: freed whenever a different one is chosen or
// the lock screen goes away.
static cover_image_t image_pic;
static char image_file[512]; // what image_pic was built from

// The one being prepared for the next wake: `next_file` while it is out with
// the loader, and the pixels once they have been collected.
static cover_image_t next_pic;
static char next_file[512];
static bool next_ready;	  // next_pic holds a collected picture
static bool next_pending; // a request is out with the loader

bool screensaver_is_visible(void) { return saver && !lv_obj_is_hidden(saver); }
bool screensaver_get_enabled(void) { return enabled; }

screensaver_source_t screensaver_source(void) { return source; }

static void request_next(void);
static void drop_next(void);

void screensaver_set_source(screensaver_source_t chosen) {
	source = chosen == SCREENSAVER_SOURCE_IMAGES ? SCREENSAVER_SOURCE_IMAGES : SCREENSAVER_SOURCE_ALBUM;
	config_set_int("screen", "screensaver_source", (int)source);
	config_save();
	if (source == SCREENSAVER_SOURCE_IMAGES) {
		// Asked for now rather than at the first screen-off, so the first wake
		// after the option is chosen already has a picture to show.
		request_next();
	} else {
		drop_next();
	}
}

void screensaver_set_card_root(const char *root) { screensaverpics_set_root(root); }

bool screensaver_has_images(void) { return screensaverpics_any(screen_w, screen_h); }

// Picks the next picture and puts it out to decode. Called as the panel goes
// dark, which is the whole point: the card read and the JPEG happen on the
// loader thread at background priority over a screen nobody is looking at.
//
// A no-op while one is already in hand or in flight, so the repeated wake-hook
// calls cost nothing.
static void request_next(void) {
	if (source != SCREENSAVER_SOURCE_IMAGES || next_ready || next_pending) {
		return;
	}
	char chosen[sizeof(next_file)];
	if (!screensaverpics_pick(image_file, screen_w, screen_h, chosen, sizeof(chosen))) {
		// The folder gave nothing at all -- emptied, or the card taken out.
		// What is already up stays up: it is still a picture, and black is not.
		return;
	}
	snprintf(next_file, sizeof(next_file), "%s", chosen);
	next_pending = true;
	coverloader_request_screensaver(next_file, screen_w, screen_h);
}

// Takes delivery of a finished decode, if there is one. Cheap and non-blocking:
// called at every wake and on the tick while the screensaver is up.
static void collect_next(void) {
	if (!next_pending) {
		return;
	}
	bool finished = false;
	cover_image_t pic = {0};
	bool found = coverloader_take_screensaver(&pic, &finished);
	if (!finished) {
		return;
	}
	next_pending = false;
	if (!found) {
		// It passed the header check and still would not decode. Forgotten, so
		// the next request picks another rather than retrying this one.
		next_file[0] = '\0';
		return;
	}
	cover_free(&next_pic);
	next_pic = pic;
	next_ready = true;
}

static void drop_next(void) {
	if (next_pending) {
		coverloader_release_screensaver();
		next_pending = false;
	}
	cover_free(&next_pic);
	next_ready = false;
	next_file[0] = '\0';
}

static void drop_image(void) {
	cover_free(&image_pic);
	image_file[0] = '\0';
}

// ---------------------------------------------------------------------------
// The artist
//
// Without Pictures, the screen is filled by the photo of whoever is playing, or
// by the cover of the track. Made on the photo thread at the size of the screen
// while the panel is dark, and kept until the lock screen goes.
// ---------------------------------------------------------------------------

static cover_image_t back_pic;
static bool back_of_artist; // back_pic is a photo of back_artist
static char back_artist[256], back_file[512]; // what was asked for last

static const lv_image_dsc_t *shown_cover; // the player's, borrowed

// The best picture there is now. The player's cover stands in, enlarged, until
// the one made for this screen is there, and where there is none.
static void draw_back(void) {
	const lv_image_dsc_t *picture = shown_cover;
	if (image_pic.pixels) {
		picture = &image_pic.dsc;
	} else if (back_pic.pixels) {
		picture = &back_pic.dsc;
	}
	lv_image_set_src(back_img, picture);
	lv_obj_set_hidden(back_img, !picture);
	// Its own pictures have their shade in them.
	lv_obj_set_style_bg_opa(playing_box, picture == shown_cover ? LV_OPA_60 : LV_OPA_TRANSP, 0);
}

static void back_ready(cover_image_t *picture, bool of_artist) {
	lv_image_set_src(back_img, NULL);
	cover_free(&back_pic);
	back_pic = *picture;
	back_pic.dsc.data = back_pic.pixels;
	back_of_artist = of_artist;
	draw_back();
}

static void back_drop(void) {
	artistphoto_cancel(ARTISTPHOTO_LOCK);
	lv_image_set_src(back_img, NULL);
	cover_free(&back_pic);
	back_of_artist = false;
	back_artist[0] = '\0';
	back_file[0] = '\0';
}

// Asks for the picture of what plays now. The one up stays until the new one is
// there, so that a track change does not go through black.
static void back_sync(const device_state_t *state) {
	if (source == SCREENSAVER_SOURCE_IMAGES || state->live || !state->current_file[0]) {
		back_drop();
		return;
	}
	const char *artist = player_photo_artist(state);
	if (strcmp(state->current_file, back_file) == 0 || (back_of_artist && strcmp(artist, back_artist) == 0)) {
		return;
	}
	back_of_artist = false; // the next track is not to go by the old picture
	snprintf(back_artist, sizeof(back_artist), "%s", artist);
	snprintf(back_file, sizeof(back_file), "%s", state->current_file);
	artistphoto_request(ARTISTPHOTO_LOCK, artist, state->current_file, screen_w, screen_h, back_ready);
}

void screensaver_set_enabled(bool on) {
	enabled = on;
	config_set_bool("screen", "screensaver", on);
	config_save();
	if (!on) {
		if (screensaver_is_visible()) {
			screensaver_hide(); // frees what is held on its way out
		} else {
			drop_next();
		}
	}
}

// ---------------------------------------------------------------------------
// what it shows
// ---------------------------------------------------------------------------

static void refresh_clock(void) { clocklabel_refresh(clock_label); }

// What refresh_content() last drew, so the tick below can tell an idle moment
// from a track that changed while the screensaver was up.
static char shown_file[512];

static void refresh_content(void);

// A station has the world to show. Not over a picture from the card, which has
// the screen to itself: there it is in the box, like a track.
static bool refresh_station(const device_state_t *state) {
	bool shown = state->live && !image_pic.pixels;
	if (shown) {
		radio_horizon_show(horizon, state);
		radio_horizon_tick(horizon, true);
	} else {
		radio_horizon_hide(horizon);
	}
	return shown;
}

// Runs while the screensaver is up. The clock is the obvious reason, but the
// important one is the track: the player frees its artwork at every track
// change and calls screensaver_release_artwork(), which blanks the picture, so
// this check is what puts the new one back.
static void clock_timer_cb(lv_timer_t *timer) {
	(void)timer;

	// Takes delivery of a decode that landed after the wake had already given
	// up on it -- a short dark spell, or a slow card. It is only stored, never
	// swapped in: the picture must not change while it is being looked at.
	collect_next();

	if (!screensaver_is_visible()) {
		refresh_clock();
		return;
	}

	device_state_t state;
	device_state_get(&state);
	const char *now = state.live ? state.metadata.title : state.current_file;
	if (strcmp(now, shown_file) != 0 || player_cover_image() != shown_cover) {
		refresh_content(); // refreshes the clock on its way through
		return;
	}
	refresh_station(&state);

	refresh_clock();
}

// Puts the prepared picture on screen. Unlike the album source this owns its
// pixels, so the swap is the careful part: LVGL keeps drawing from the buffer
// it was given, and freeing the old one while it is still the widget's source
// is a use-after-free at the next redraw. Off the screen first, then free.
static void promote_next(void) {
	if (!next_ready) {
		return;
	}
	lv_image_set_src(back_img, NULL);
	cover_free(&image_pic);
	image_pic = next_pic;
	snprintf(image_file, sizeof(image_file), "%s", next_file);

	memset(&next_pic, 0, sizeof(next_pic));
	next_ready = false;
	next_file[0] = '\0';
}

// The line being sung. Looked at often, so drawn only when it is another one.
static void refresh_lyric(void) {
	static char shown[256]; // the label's own text has its dots in it
	char words[sizeof(shown)];
	bool timed = player_lyric_now(words, sizeof(words));
	lv_obj_set_hidden(lyric_label, !timed);
	if (strcmp(words, shown) != 0) {
		memcpy(shown, words, sizeof(shown));
		lv_label_set_text(lyric_label, words);
	}
}

static void lyric_timer_cb(lv_timer_t *timer) {
	(void)timer;
	refresh_lyric();
}

// The cover is the player's own, already decoded for this track: borrowed for as
// long as the lock screen is up and dropped the moment it goes down, so a track
// change while it is hidden can never leave a stale pointer here.
static void refresh_content(void) {
	device_state_t state;
	device_state_get(&state);

	// Recorded before anything is drawn from it, so what the tick above
	// compares against is exactly what ended up on screen. A live stream has no
	// file, so the station name stands in; without it every radio would look
	// identical to the tick and a change of station would never redraw.
	snprintf(shown_file, sizeof(shown_file), "%s",
			 state.live ? state.metadata.title : state.current_file);
	shown_cover = player_cover_image();

	const char *slash = strrchr(state.current_file, '/');
	const char *title = state.metadata.title;
	if (!state.live && !title[0]) {
		title = slash ? slash + 1 : state.current_file;
	}
	const char *artist = state.live ? state.metadata.artist : metadata_shown_artist(&state.metadata);
	scrolltext_set(title_label, title);
	scrolltext_set(artist_label, artist);
	scrolltext_set(album_label, state.live ? "" : state.metadata.album);
	lv_obj_set_hidden(playing_box, refresh_station(&state) || (!state.live && !state.current_file[0]));

	lv_image_set_src(cover_img, shown_cover);
	lv_obj_set_hidden(cover_img, !shown_cover);
	// What stands in for a missing cover says what kind of thing is playing: a
	// note for a track, a radio for a stream.
	lv_image_set_src(cover_note, state.live ? &icon_radio_player : &icon_music_note);
	lv_obj_set_hidden(cover_note, shown_cover != NULL);

	back_sync(&state);
	draw_back();
	refresh_lyric();
	refresh_clock();
}

void screensaver_photo_changed(void) {
	back_drop();
	if (screensaver_is_visible()) {
		refresh_content();
	}
}

// ---------------------------------------------------------------------------
// raising and dismissing
// ---------------------------------------------------------------------------

static void anim_y_cb(void *obj, int32_t v);

void screensaver_show(void) {
	if (!saver || !enabled || screensaver_is_visible()) {
		return;
	}

	collect_next();
	promote_next();
	refresh_content();
	lv_anim_delete(saver, anim_y_cb);
	lv_obj_set_y(saver, 0);
	lv_obj_set_hidden(saver, false);
	lv_obj_move_foreground(saver);
	lv_timer_resume(clock_timer);
}

// Everything that has to happen once it is really gone, whether it was
// dismissed by a tap, by a finished swipe, or by switching the option off.
static void finish_hide(void) {
	lv_obj_set_hidden(saver, true);
	lv_obj_set_y(saver, 0);
	lv_timer_pause(clock_timer);
	lv_timer_pause(lyric_timer);
	// Let go of the player's pixels: it frees them at the next track change,
	// and nothing here may still be pointing at them by then. The picture owned
	// here goes too -- most of a megabyte, and the device is in use again, which
	// is exactly when that memory is worth having back.
	lv_image_set_src(cover_img, NULL);
	shown_cover = NULL;
	radio_horizon_hide(horizon);
	back_drop();
	drop_image();
	// The one being prepared goes too. It is another megabyte, the device is in
	// use again, and the next screen-off asks for a fresh one anyway.
	drop_next();
	power_notify_activity(); // dismissing it counts as using the device
}

static void anim_y_cb(void *obj, int32_t v) { lv_obj_set_y((lv_obj_t *)obj, v); }

// Where the slide currently running is headed. Held explicitly rather than read
// back from the final coordinate: LVGL can finish an animation a pixel or four
// short of its end value, which would answer "did it leave?" with a no and
// leave the screensaver technically visible off-screen forever.
static bool sliding_out;

static void slide_done_cb(lv_anim_t *a) {
	(void)a;
	if (sliding_out) {
		finish_hide();
	} else {
		lv_obj_set_y(saver, 0); // exactly home, whatever the last frame did
	}
}

// Animates the last stretch after the finger lets go: up and away, or back
// down into place.
static void slide_to(int y) {
	lv_anim_delete(saver, anim_y_cb);
	sliding_out = (y != 0);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, saver);
	lv_anim_set_exec_cb(&a, anim_y_cb);
	lv_anim_set_values(&a, lv_obj_get_y(saver), y);
	lv_anim_set_duration(&a, DISMISS_ANIM_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&a, slide_done_cb);
	lv_anim_start(&a);
}

bool screensaver_prepare(void) {
	// Drawn upright only: over the wide cassette it would lie on its side, so that
	// one wakes as it was.
	if (!saver || !enabled || lv_display_get_horizontal_resolution(NULL) != screen_w) {
		return false;
	}
	// Called once as the panel goes dark and again as it lights up, and the two
	// do different work. Going dark is when the next picture is asked for: the
	// screen is about to be off, the loader thread has it to itself, and nobody
	// is waiting. Lighting up is when it is collected and swapped in -- no card,
	// no decode, nothing between the button and the backlight.
	bool waking = power_screen_is_on();

	if (screensaver_is_visible()) {
		// A dismissal interrupted by screen-off must not uncover the
		// previous screen as the animation clock catches up on wake.
		lv_anim_delete(saver, anim_y_cb);
		lv_obj_set_y(saver, 0);
		collect_next();
		if (waking) {
			promote_next();
		}
		refresh_content();
	} else {
		screensaver_show(); // collects and promotes on its way through
	}

	if (waking) {
		lv_timer_resume(lyric_timer);
	} else {
		lv_timer_pause(lyric_timer);
		request_next();
	}
	return screensaver_is_visible();
}

void screensaver_release_artwork(void) {
	if (!cover_img) {
		return;
	}
	// Whatever was on screen is gone; the tick above has to see a difference
	// so it puts the new track's picture up rather than leaving black.
	shown_cover = NULL;
	shown_file[0] = '\0';
	// Whatever happens next, nothing here may still be pointing at the
	// player's buffers when it frees them.
	lv_image_set_src(cover_img, NULL);
	lv_obj_set_hidden(cover_img, true);
	lv_obj_set_hidden(cover_note, false);
	draw_back();

	// With the panel dark the tick may be asleep too, and the picture of the new
	// track should be there when it lights up.
	if (screensaver_is_visible()) {
		device_state_t state;
		device_state_get(&state);
		back_sync(&state);
		draw_back(); // which may have let go of the picture
	}
}

void screensaver_hide(void) {
	if (!saver || !screensaver_is_visible()) {
		return;
	}
	slide_to(-screen_h);
}

// The swipe up, following the finger the whole way: the screensaver slides
// with it, and the release decides whether it carries on off the top or falls
// back into place. Same feel as the control centre.
static void drag_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool tracking;
	static bool engaged;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}

	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_PRESSED) {
		lv_indev_get_point(indev, &start);
		lv_anim_delete(saver, anim_y_cb);
		start.y -= lv_obj_get_y(saver); // caught on its way: taken from where it is
		tracking = true;
		engaged = false;
		return;
	}
	if (!tracking) {
		return;
	}

	lv_point_t point;
	lv_indev_get_point(indev, &point);
	int dy = point.y - start.y;

	if (code == LV_EVENT_PRESSING) {
		if (!engaged) {
			if (dy > -DRAG_ENGAGE_PX) {
				return; // not (yet) an upward drag
			}
			engaged = true;
		}
		// Only upward: dragging down does not pull it off the bottom.
		lv_obj_set_y(saver, dy < 0 ? dy : 0);
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		tracking = false;
		if (!engaged && lv_obj_get_y(saver) == 0) {
			return;
		}
		engaged = false;
		// A quarter of the screen of travel and it goes; short of that it
		// falls back.
		slide_to(dy < -screen_h / 4 ? -screen_h : 0);
	}
}

void screensaver_init(gui_config_t *cfg) {
	screen_w = cfg->screen_width;
	screen_h = cfg->screen_height;

	screensaver_set_card_root(cfg->sd_root_path);
	enabled = config_get_bool("screen", "screensaver", false);
	source = config_get_int("screen", "screensaver_source", SCREENSAVER_SOURCE_ALBUM) == SCREENSAVER_SOURCE_IMAGES
				 ? SCREENSAVER_SOURCE_IMAGES
				 : SCREENSAVER_SOURCE_ALBUM;

	saver = lv_obj_create(lv_layer_top());
	lv_obj_set_size(saver, screen_w, screen_h);
	lv_obj_set_pos(saver, 0, 0);
	lv_obj_set_style_bg_color(saver, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(saver, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(saver, 0, 0);
	lv_obj_set_style_radius(saver, 0, 0);
	lv_obj_set_style_pad_all(saver, 0, 0);
	lv_obj_set_scrollable(saver, false);
	lv_obj_set_clickable(saver, true);
	lv_obj_set_hidden(saver, true);
	lv_obj_add_event_cb(saver, drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(saver, drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(saver, drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(saver, drag_cb, LV_EVENT_PRESS_LOST, NULL);

	back_img = lv_image_create(saver);
	lv_obj_set_size(back_img, screen_w, screen_h);
	lv_image_set_inner_align(back_img, LV_IMAGE_ALIGN_COVER);

	playing_box = lv_obj_create(saver);
	lv_obj_remove_style_all(playing_box);
	lv_obj_set_size(playing_box, screen_w, screen_h);
	lv_obj_set_style_bg_color(playing_box, lv_color_black(), 0);
	lv_obj_set_style_text_color(playing_box, lv_color_white(), 0);
	lv_obj_set_scrollable(playing_box, false);
	lv_obj_set_clickable(playing_box, false);

	lv_obj_t *cover_box = lv_obj_create(playing_box);
	lv_obj_remove_style_all(cover_box);
	lv_obj_set_size(cover_box, COVER_PX, COVER_PX);
	lv_obj_align(cover_box, LV_ALIGN_BOTTOM_LEFT, EDGE, -EDGE);
	lv_obj_set_style_bg_color(cover_box, theme()->surface, 0);
	lv_obj_set_style_bg_opa(cover_box, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(cover_box, false);
	lv_obj_set_clickable(cover_box, false);
	cover_note = lv_image_create(cover_box);
	lv_obj_set_size(cover_note, COVER_PX / 2, COVER_PX / 2);
	lv_image_set_inner_align(cover_note, LV_IMAGE_ALIGN_CONTAIN);
	lv_obj_set_style_image_recolor(cover_note, theme()->text_secondary, 0);
	lv_obj_set_style_image_recolor_opa(cover_note, LV_OPA_COVER, 0);
	lv_obj_center(cover_note);
	cover_img = lv_image_create(cover_box);
	lv_obj_set_size(cover_img, COVER_PX + 2, COVER_PX + 2); // over the edge, for the rounding
	lv_obj_center(cover_img);
	lv_image_set_inner_align(cover_img, LV_IMAGE_ALIGN_COVER);

	lv_obj_t *names = lv_obj_create(playing_box);
	lv_obj_remove_style_all(names);
	int names_x = EDGE + COVER_PX + 16;
	lv_obj_set_size(names, screen_w - names_x - EDGE, COVER_PX);
	lv_obj_align(names, LV_ALIGN_BOTTOM_LEFT, names_x, -EDGE);
	lv_obj_set_flex_flow(names, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(names, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
	lv_obj_set_scrollable(names, false);
	lv_obj_set_clickable(names, false);
	lv_obj_t **const labels[] = {&title_label, &artist_label, &album_label};
	const lv_font_t *const faces[] = {fonts_metro_name(false), &font_ui_26, &font_ui_22};
	for (int i = 0; i < 3; i++) {
		lv_obj_t *label = *labels[i] = lv_label_create(names);
		lv_obj_set_width(label, lv_pct(100));
		lv_obj_set_style_text_font(label, faces[i], 0);
		lv_obj_set_style_text_opa(label, i == 2 ? LV_OPA_70 : LV_OPA_COVER, 0);
		scrolltext_apply(label);
	}

	// Two lines at most, and it grows upwards.
	lyric_label = lv_label_create(playing_box);
	lv_obj_set_style_text_font(lyric_label, &font_ui_28, 0);
	lv_label_set_long_mode(lyric_label, LV_LABEL_LONG_DOT);
	lv_obj_set_width(lyric_label, screen_w - 2 * EDGE);
	lv_obj_set_style_max_height(lyric_label, 2 * lv_font_get_line_height(&font_ui_28), 0);
	lv_obj_align(lyric_label, LV_ALIGN_BOTTOM_LEFT, EDGE, -(EDGE + COVER_PX + 18));
	lv_label_set_text(lyric_label, "");

	horizon = radio_horizon_create(saver, screen_w, screen_h, HORIZON_TOP, NULL);

	clock_label = clocklabel_create(saver, fonts_metro_clock(), FONTS_METRO_CLOCK_PX, fonts_metro_row(), 32);
	lv_obj_set_style_text_color(clock_label, lv_color_white(), 0);
	lv_obj_align(clock_label, LV_ALIGN_TOP_RIGHT, -EDGE, 0);

	// One second, not ten: the clock only needs a minute's resolution, but the
	// same tick is what notices a track change, and a screensaver that shows
	// the previous song for ten seconds is a screensaver that looks broken.
	clock_timer = lv_timer_create(clock_timer_cb, 1000, NULL);
	lv_timer_pause(clock_timer);
	// It is drawn into the framebuffer before the blank so the next wake opens
	// on it -- but with the panel off nothing is scanned out, so ticking it
	// once a second all night buys nothing.
	power_pause_in_standby(clock_timer);

	lyric_timer = lv_timer_create(lyric_timer_cb, LYRIC_MS, NULL);
	lv_timer_pause(lyric_timer);
}
