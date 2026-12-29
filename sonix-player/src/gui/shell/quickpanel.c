#include "quickpanel.h"

#include <stdio.h>
#include <string.h>

#include "src/gui/wireless/airplay.h"
#include "src/gui/bluetooth/btsettings.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pageflip.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/audio/peqpage.h"
#include "src/gui/library/audiobooks.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/streaming/podcastpage.h"
#include "src/gui/wireless/dlna.h"
#include "src/gui/wireless/sonixlink.h"
#include "src/gui/wireless/wifitransfer.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/playback/audiobook.h"
#include "src/system/streaming/podcast.h"
#include "src/system/streaming/podcastcache.h"
#include "src/system/streaming/podcastsubs.h"
#include "src/system/bluetooth/btreceiver.h"
#include "src/system/audio/usbdac.h"
#include "src/system/net/wifitransfer.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/topbar.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/remote/airplay.h"
#include "src/system/audio/alsa-controls.h"
#include "src/system/audio/audio.h"
#include "src/system/bluetooth/bluetooth.h"
#include "src/system/core/config.h"
#include "src/system/playback/device_state.h"
#include "src/system/core/lang.h"
#include "src/system/library/library.h"
#include "src/system/audio/eq.h"
#include "src/system/playback/playlist.h"
#include "src/system/playback/sleeptimer.h"
#include "src/system/device/power.h"
#include "src/system/streaming/radio.h"
#include "src/system/remote/dlna.h"
#include "src/system/remote/sonixlink.h"
#include "src/system/net/wifi.h"

#define PANEL_POLL_MS 700

#define QP_BUTTONS_PER_LINE 4

// The dimmest backlight level: 0 would put the backlight out.
#define BRIGHTNESS_FLOOR 1

static lv_obj_t *veil;	// what fades, and is hidden while the panel is shut
static lv_obj_t *panel; // the full-screen sheet
static lv_obj_t *mseb_btn, *eq_btn;
static lv_obj_t *wifi_btn, *bt_btn;
static lv_obj_t *fade_btn, *gain_btn;
static lv_obj_t *airplay_btn;
static lv_obj_t *lineout_btn;
static lv_obj_t *sonixlink_btn;
static lv_obj_t *peq_btn;
static lv_obj_t *dlna_btn;
static lv_obj_t *sleep_music_btn;
static lv_obj_t *sleep_audiobook_btn;
static lv_obj_t *sleep_podcast_btn;
static lv_obj_t *wifi_transfer_btn;
static lv_obj_t *gapless_btn;
static lv_obj_t *soundfield_btn;

// ---------------------------------------------------------------------------
// Which buttons the panel carries, and where
//
// Kept as names rather than as indices so that adding a button later joins a
// saved layout instead of shifting everything after it. The grid and the list
// of the ones left out together account for every button exactly once,
// whatever the config file says.
// ---------------------------------------------------------------------------

// Two tables and not one struct of pairs, because the two columns are read by
// different things and only one of them is text. The keys are what the config
// file carries and must never be retranslated or renamed; the tags are what the
// settings page puts on screen, and they reach tr() through
// quickpanel_button_tag(), a hop the string extractor cannot follow -- so
// button_tag is named in tools/extract_strings.py's TABLES, and the keys stay
// out of the language files where they never belonged.
static const char *const button_key[QP_BTN_COUNT] = {
	[QP_BTN_WIFI] = "wifi",
	[QP_BTN_BLUETOOTH] = "bluetooth",
	[QP_BTN_AIRPLAY] = "airplay",
	[QP_BTN_MSEB] = "mseb",
	[QP_BTN_EQ] = "eq",
	[QP_BTN_FADE] = "fade",
	[QP_BTN_GAIN] = "gain",
	[QP_BTN_LINEOUT] = "lineout",
	[QP_BTN_SONIXLINK] = "sonixlink",
	[QP_BTN_PEQ] = "peq",
	[QP_BTN_DLNA] = "dlna",
	[QP_BTN_SLEEP_MUSIC] = "sleep_music",
	[QP_BTN_SLEEP_AUDIOBOOK] = "sleep_audiobook",
	[QP_BTN_SLEEP_PODCAST] = "sleep_podcast",
	[QP_BTN_WIFI_TRANSFER] = "wifi_transfer",
	[QP_BTN_GAPLESS] = "gapless",
	[QP_BTN_SOUNDFIELD] = "soundfield",
};

static const char *const button_tag[QP_BTN_COUNT] = {
	[QP_BTN_WIFI] = "wi_fi",
	[QP_BTN_BLUETOOTH] = "bluetooth",
	[QP_BTN_AIRPLAY] = "airplay",
	[QP_BTN_MSEB] = "mseb",
	[QP_BTN_EQ] = "equaliser",
	[QP_BTN_FADE] = "fade",
	[QP_BTN_GAIN] = "gain",
	[QP_BTN_LINEOUT] = "quickpanel_line_out",
	[QP_BTN_SONIXLINK] = "sonixlink",
	[QP_BTN_PEQ] = "peq",
	[QP_BTN_DLNA] = "dlna",
	[QP_BTN_SLEEP_MUSIC] = "quickpanel_sleep_music",
	[QP_BTN_SLEEP_AUDIOBOOK] = "quickpanel_sleep_audiobook",
	[QP_BTN_SLEEP_PODCAST] = "quickpanel_sleep_podcast",
	[QP_BTN_WIFI_TRANSFER] = "wifitransfer_title",
	[QP_BTN_GAPLESS] = "musicsettings_gapless_playback",
	[QP_BTN_SOUNDFIELD] = "musicsettings_soundfield",
};

static uint8_t slots[QP_SLOT_COUNT];  // the grid, QP_BTN_NONE where it is empty
static uint8_t hidden[QP_BTN_COUNT]; // the buttons that are not in the grid
static uint8_t hidden_n;
static bool order_loaded;

// Set while a long press opens a page, so the click that ends the same press
// does not also toggle the effect.
static bool long_press_consumed;
static bool panel_open;
static int panel_h;

// Interactive drag state.
static bool drag_active;
static uint32_t drag_begin_ms;

// A gesture this fast decides by its direction rather than by how far it got.
//
// A flick is short: the finger goes down, snaps a hundred pixels and is gone,
// and that never reaches the quarter of a screen a deliberate drag is measured
// against -- so the sheet followed the finger and then snapped back, which from
// the outside is a control centre that ignores a quick swipe. The floor keeps
// the wobble of a tap out of it.
#define FLICK_MIN_PX 40
#define FLICK_SPEED_PX_S 500

// How far a drag has to travel before the release opens or closes rather than
// snapping back. Fixed pixels and not a share of the panel: both players have
// the same 480-wide glass, so the same gesture decides the same way on the
// 720-tall R3 Pro II and the 800-tall R1. 180 is a quarter of 720.
#define DRAG_COMMIT_PX 180

// Set once a press has moved the sheet, so the click that ends the same press is
// not a tap.
static bool press_dragged;

// The widgets that show what is playing.
//
// Prev and next are hidden on a live stream, as the player hides them:
// they would not do nothing, they would quietly swap the station for a track
// out of the queue. Prev and next stay for a station from radio.txt, where they
// move along that list.
typedef struct {
	lv_obj_t *title;
	lv_obj_t *artist;
	lv_obj_t *play_btn, *play_icon;
	lv_obj_t *prev_btn, *prev_icon;
	lv_obj_t *next_btn, *next_icon;
} np_widgets_t;
static np_widgets_t np;

// ---------------------------------------------------------------------------
// The layout: flat square tiles over the dimmed page, all of them at once. The
// panel fades in and out (pageflip.h).
// ---------------------------------------------------------------------------

#define TILE_MARGIN 25
#define TILE_GAP 4
#define TILE_TOP 62
#define TILE_MAX_H 104
#define TILE_BG lv_color_hex(0x4b5058)
#define TILE_BG_PRESSED lv_color_hex(0x6b7078)
#define TILE_OFF lv_color_hex(0x8d929a)
#define TILES_RING 124
#define TILES_RING_BOTTOM 51
#define TILES_NAMES_BOTTOM 204 // of the title, from the bottom of the screen
#define BACKDROP_DIM 200	   // of 255

#define TILE_ICON_CHILD 0
#define TILE_CAPTION_CHILD 1

static int panel_w;
static lv_obj_t *tile_minus, *tile_level, *tile_plus;
static lv_obj_t *tile_level_value, *tile_level_caption;
static lv_obj_t *tile_gain_value;
static lv_obj_t *backdrop; // the page under the panel, dimmed
static lv_draw_buf_t *backdrop_pixels;
static int drag_dy;

static lv_timer_t *poll_timer;

bool quickpanel_is_open(void) { return panel_open || drag_active; }

// ---------------------------------------------------------------------------
// now-playing state
// ---------------------------------------------------------------------------

// The artist, in capitals.
static void show_artist(const char *artist) {
	char upper[256];
	metro_upper(artist, upper, sizeof(upper));
	scrolltext_set(np.artist, upper);
}

static void refresh_now_playing_card(void) {
	device_state_t state;
	device_state_get(&state);

	if (state.live) {
		// A radio: the station on the first line, what it reports on air on the
		// second. A live stream has no file, so without this branch the panel
		// shows the no-track text while a station is playing.
		scrolltext_set(np.title, state.metadata.title);
		show_artist(state.metadata.artist);
	} else if (state.current_file[0]) {
		const char *slash = strrchr(state.current_file, '/');
		scrolltext_set(np.title, state.metadata.title[0] ? state.metadata.title
														 : (slash ? slash + 1 : state.current_file));
		// The same name the player line and the screensaver show.
		show_artist(metadata_shown_artist(&state.metadata));
	} else {
		scrolltext_set(np.title, tr("quickpanel_no_track"));
		scrolltext_set(np.artist, "");
	}

	// A live stream cannot be paused, so on a radio the button becomes the stop
	// the player also shows.
	const lv_image_dsc_t *glyph = state.status == AUDIO_STATUS_PLAYING ? &icon_pause_large : &icon_play_large;
	if (state.live && state.status == AUDIO_STATUS_PLAYING) {
		glyph = &icon_stop;
	}
	lv_image_set_src(np.play_icon, glyph);

	bool station_steps = state.live && radio_can_step();

	// Greyed out and inert while a station connects, as on the player.
	bool connecting = state.live && radio_is_connecting();
	lv_obj_t *const transport[] = {np.prev_btn, np.play_btn, np.next_btn};
	for (size_t i = 0; i < sizeof(transport) / sizeof(transport[0]); i++) {
		if (!transport[i]) {
			continue;
		}
		if (connecting) {
			lv_obj_add_state(transport[i], LV_STATE_DISABLED);
		} else {
			lv_obj_remove_state(transport[i], LV_STATE_DISABLED);
		}
	}
	lv_obj_set_hidden(np.prev_btn, state.live && !station_steps);
	lv_obj_set_hidden(np.next_btn, state.live && !station_steps);

	// On a book the transport is a pair of timed jumps, mirroring the player so
	// the two places do not disagree about what the same buttons do. prev_cb and
	// next_cb already route through the player, which knows about books, so only
	// the glyphs change here.
	bool book = !state.live && audiobook_is_playing();
	// A podcast is driven like an audiobook -- timed jumps instead of prev/next
	// track -- but with its own intervals (podcast_skip_*). Same dressing as the
	// player.
	bool podcast = !state.live && !book && podcastcache_is_episode(state.current_file);
	bool skips = book || podcast;
	int back = book ? audiobook_skip_back() : podcast ? podcast_skip_back() : 0;
	int forward = book ? audiobook_skip_forward() : podcast ? podcast_skip_forward() : 0;
	if (np.prev_icon) {
		lv_image_set_src(np.prev_icon, !skips                       ? &icon_skip_back_large
									   : back == AUDIOBOOK_SKIP_HUGE ? &icon_prev_60
									   : back == AUDIOBOOK_SKIP_LONG ? &icon_prev_30
																	 : &icon_prev_10);
	}
	if (np.next_icon) {
		lv_image_set_src(np.next_icon, !skips                          ? &icon_skip_forward_large
									   : forward == AUDIOBOOK_SKIP_HUGE ? &icon_next_60
									   : forward == AUDIOBOOK_SKIP_LONG ? &icon_next_30
																		: &icon_next_10);
	}

}

static void refresh_audio_buttons(void);

static void poll_cb(lv_timer_t *timer) {
	(void)timer;
	refresh_now_playing_card();
	// The buttons can be turned off by something other than a tap while the
	// panel is open -- line out ends when its jack is pulled or when Bluetooth
	// takes the sound -- so they are repainted with the names.
	refresh_audio_buttons();
}

// ---------------------------------------------------------------------------
// open / close
// ---------------------------------------------------------------------------

// Defined further down with the buttons; panel_prepare() needs it here.
static void refresh_audio_buttons(void);

// True when the sheet raised the status bar itself and so has to put it away
// again. That happens exactly when the control centre is opened from the
// player, the one page that hides the bar.
static bool raised_topbar;

// Restores whatever the page underneath had. Called when the sheet has finished
// fading away, not when it starts: the bar has to stay up for the whole of it,
// or it flickers out from under a sheet still on screen.
//
// The bar goes back down only if the player is still the thing underneath. A
// long press on one of the icons closes the player and loads a page while this
// is still running, and a page keeps its status bar: without the check
// the bar would be hidden on that page a fifth of a second after it appeared,
// taking the pull-down handle with it.
static void restore_topbar(void) {
	if (raised_topbar) {
		raised_topbar = false;
		if (player_sheet_is_open()) {
			topbar_set_hidden(true);
		}
	}
	// And the colours of a page painted in its own (an album's page), which the
	// bar gave up while the sheet was over it.
	topbar_tint_hold(false);
}

// The panel's fade has got to one of its ends.
static void tiles_faded(void) {
	if (panel_open || drag_active) {
		return;
	}
	lv_obj_set_hidden(veil, true);
	restore_topbar();
	lv_image_set_src(backdrop, NULL);
	if (backdrop_pixels) {
		lv_draw_buf_destroy(backdrop_pixels);
		backdrop_pixels = NULL;
	}
}

// Starts the fade, or finds it already running. False when there is none --
// no memory for the pictures -- and the panel is black and simply there.
static bool tiles_fade(bool opening) {
	if (opening && !backdrop_pixels) {
		backdrop_pixels = lv_draw_buf_create((uint32_t)panel_w, (uint32_t)panel_h, LV_COLOR_FORMAT_RGB565, 0);
	}
	bool fades = pageflip_fade(veil, opening, backdrop_pixels, tiles_faded);
	if (opening) {
		lv_image_set_src(backdrop, fades ? backdrop_pixels : NULL);
		lv_obj_set_style_bg_opa(panel, fades ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
	}
	return fades;
}

static void panel_fade(bool in) {
	if (tiles_fade(in)) {
		pageflip_fade_run(in);
	} else {
		tiles_faded();
	}
}

// Everything the sheet has to freshen before it becomes visible, whether it is
// being animated in or dragged in a pixel at a time.
static void show_brightness_tile(void);
static void tiles_arrange(void);
static void panel_prepare(void) {
	long_press_consumed = false;
	tiles_arrange(); // its names in the language of today: in capitals, lang_set() misses them
	refresh_now_playing_card();
	refresh_audio_buttons();
	show_brightness_tile();

	lv_obj_set_hidden(veil, false);
	lv_obj_move_foreground(veil);

	// The player hides the status bar so artwork can run to the top edge. The
	// control centre needs it back: the clock, battery and volume belong with
	// these controls, and the sheet covers the artwork anyway while it is up.
	if (topbar_is_hidden()) {
		raised_topbar = true;
		topbar_set_hidden(false);
	}
	// In the theme's colours, like the sheet it now belongs to.
	topbar_tint_hold(true);

	// The bar is also restacked above the sheet, so clock, battery and volume
	// stay readable with the control centre open.
	topbar_bring_to_front();
}

// While the device is acting as a USB sound card, a Wi-Fi file server or a
// Bluetooth receiver it is not playing anything, and those pages are meant to
// stay in front, so the control centre would show transport buttons for a
// transport that is not running. It refuses to open instead.
bool quickpanel_blocked(void) {
	// The transfer answers with the switch rather than with the server: killing
	// thttpd takes a moment and the answer about the process is cached on top of
	// that, so asking the process left the control centre refusing to open for
	// seconds after the page said the transfer was off.
	return usbdac_is_active() || wifitransfer_get_enabled() || btreceiver_is_active();
}

void quickpanel_open(void) {
	if (!panel || panel_open || quickpanel_blocked()) {
		return;
	}
	panel_open = true;
	panel_prepare();
	lv_timer_resume(poll_timer);
	panel_fade(true);
}

void quickpanel_close(void) {
	if (!panel || !panel_open) {
		return;
	}
	panel_open = false;
	lv_timer_pause(poll_timer);
	panel_fade(false);
}

// ---------------------------------------------------------------------------
// Following the finger: the gesture fades the panel directly, and only the last
// stretch after the release is animated.
// ---------------------------------------------------------------------------

void quickpanel_drag_begin(void) {
	if (!panel || drag_active) {
		return;
	}
	drag_active = true;
	drag_dy = 0;
	drag_begin_ms = lv_tick_get();
	if (!panel_open) {
		panel_prepare();
		lv_timer_resume(poll_timer);
	}
	tiles_fade(!panel_open);
}

void quickpanel_drag_update(int dy) {
	if (!drag_active) {
		return;
	}
	// As far in as the drag is towards the point where letting go decides.
	drag_dy = dy;
	pageflip_fade_to((panel_open ? PAGEFLIP_FADE_FULL : 0) + dy * PAGEFLIP_FADE_FULL / DRAG_COMMIT_PX);
}

void quickpanel_drag_end(void) {
	if (!drag_active) {
		return;
	}
	drag_active = false;

	// A fixed stretch of travel decides the outcome, in whichever direction the
	// gesture started: the same point-of-no-return feel as the swipe-back.
	int travel = drag_dy;
	bool open = panel_open ? travel > -DRAG_COMMIT_PX : travel > DRAG_COMMIT_PX;

	// Unless it was a flick, which is over long before it has covered that much.
	// Then only the direction counts.
	uint32_t elapsed = lv_tick_elaps(drag_begin_ms);
	int distance = travel > 0 ? travel : -travel;
	if (elapsed > 0 && distance >= FLICK_MIN_PX && (distance * 1000) / (int)elapsed >= FLICK_SPEED_PX_S) {
		open = travel > 0;
	}

	panel_open = open;
	if (open) {
		lv_timer_resume(poll_timer);
	} else {
		lv_timer_pause(poll_timer);
	}
	panel_fade(open);
}

// The panel closes from any spot with nothing on it.
static void panel_clicked_cb(lv_event_t *e) {
	if (!press_dragged && lv_event_get_target(e) == panel) {
		quickpanel_close();
	}
}

static void veil_clicked_cb(lv_event_t *e) {
	(void)e;
	quickpanel_close();
}

// The upward half of the gesture: a drag anywhere on the sheet carries it back
// out, following the finger all the way.
static void panel_drag_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool tracking;
	static bool engaged;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_event_code_t code = lv_event_get_code(e);

	if (quickpanel_blocked()) {
		return;
	}

	if (code == LV_EVENT_PRESSED) {
		lv_indev_get_point(indev, &start);
		tracking = panel_open;
		engaged = false;
		press_dragged = false;
		return;
	}
	if (!tracking) {
		return;
	}

	lv_point_t p;
	lv_indev_get_point(indev, &p);
	int dy = p.y - start.y;

	if (code == LV_EVENT_PRESSING) {
		if (!engaged) {
			if (dy > -8) {
				return; // not a drag up yet
			}
			engaged = true;
			press_dragged = true;
			quickpanel_drag_begin();
		}
		quickpanel_drag_update(dy);
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		tracking = false;
		if (engaged) {
			engaged = false;
			quickpanel_drag_end();
		}
	}
}

// ---------------------------------------------------------------------------
// controls
// ---------------------------------------------------------------------------

static long brightness_max(void) {
	long max = power_get_max_brightness();
	return max > 0 ? max : 100;
}

static int brightness_percent(void) {
	long value = power_get_brightness();
	if (value < BRIGHTNESS_FLOOR) {
		return 100; // unknown
	}
	int percent = (int)((value * 100 + brightness_max() / 2) / brightness_max());
	return percent > 0 ? percent : 1;
}

static void show_brightness_tile(void) { lv_label_set_text_fmt(tile_level_value, "%d%%", brightness_percent()); }

// The − and +: to the next 5% with a tap, and on with a hold.
static void brightness_tile_cb(lv_event_t *e) {
	bool up = lv_event_get_user_data(e) != NULL;
	if (lv_event_get_code(e) == LV_EVENT_CLICKED) { // comes last, after a tap and after a hold
		config_set_int("screen", "brightness", (int)power_get_brightness());
		config_save();
		return;
	}
	if (press_dragged) {
		return;
	}
	int percent = brightness_percent();
	percent = up ? (percent / 5 + 1) * 5 : ((percent + 4) / 5 - 1) * 5;
	long value = brightness_max() * (percent > 100 ? 100 : percent) / 100;
	power_set_brightness(value < BRIGHTNESS_FLOOR ? BRIGHTNESS_FLOOR : value);
	show_brightness_tile();
}

// The transport lies where a swipe up starts, so its presses reach the panel as
// well, and one that became a swipe is not a tap.
static void play_cb(lv_event_t *e) {
	(void)e;
	if (press_dragged) {
		return;
	}
	player_key_play_pause();
	refresh_now_playing_card();
}

// The control centre is an on-screen control, so its prev/next do what the
// player's on-screen buttons do: on a podcast they seek by seconds rather than
// changing episode, which stays with the physical side keys.
static void next_cb(lv_event_t *e) {
	(void)e;
	if (press_dragged) {
		return;
	}
	player_screen_next();
	refresh_now_playing_card();
}

static void prev_cb(lv_event_t *e) {
	(void)e;
	if (press_dragged) {
		return;
	}
	player_screen_prev();
	refresh_now_playing_card();
}

// ---------------------------------------------------------------------------
// the order of the buttons
// ---------------------------------------------------------------------------

// What an empty place in the grid is written as.
#define QP_SLOT_EMPTY_KEY "-"

// A list is written as two keys, split after eight names -- `order` and
// `order_more`, `hidden` and `hidden_more` -- because a setting holds 127
// characters and sixteen names do not fit in them. Eight of the longest do,
// with room to spare.
#define QP_LIST_SPLIT 8

// Reads one comma-separated list of button names into `out`, keeping only names
// that are still buttons and dropping the ones already taken by an earlier
// list. A truncated or hand-mangled setting therefore costs the names it
// mangled and nothing else. "-" is kept as an empty place, which is how the
// grid's gaps survive a restart.
static uint8_t parse_list(const char *saved, uint8_t *out, uint8_t cap, bool *placed) {
	uint8_t n = 0;
	const char *p = saved ? saved : "";

	while (*p && n < cap) {
		while (*p == ',' || *p == ' ') {
			p++;
		}
		const char *start = p;
		while (*p && *p != ',') {
			p++;
		}
		size_t len = (size_t)(p - start);
		while (len > 0 && start[len - 1] == ' ') {
			len--;
		}
		if (len == strlen(QP_SLOT_EMPTY_KEY) && strncmp(QP_SLOT_EMPTY_KEY, start, len) == 0) {
			out[n++] = QP_BTN_NONE;
			continue;
		}
		for (int i = 0; i < QP_BTN_COUNT && len; i++) {
			if (placed[i] || strlen(button_key[i]) != len || strncmp(button_key[i], start, len) != 0) {
				continue;
			}
			placed[i] = true;
			out[n++] = (uint8_t)i;
			break;
		}
	}
	return n;
}

// The layout the config file is written in.
//
//   1  no grid and no list of the ones left out; every button was in the panel
//   2  a visible list and a hidden list, crossfade out and SonixLink in its place
//   3  a grid of eight places that can be empty
//   4  a grid of sixteen places, written without the empty ones at its end and
//      split over two keys each (see QP_LIST_SPLIT)
//
// A file older than the current version is brought forward on the way in: at 1
// crossfade leaves the panel and SonixLink takes the place it had, and below 4
// the list is poured into the first eight places, anything past the eighth
// going out with the rest. The other eight start empty: the panel a file of
// that age describes is the panel it keeps.
//
// Nothing is written here. The move is worked out again at every start until
// the page is used, and then saved with the rest -- a boot that changes nothing
// has no business writing to the card.
#define QP_LAYOUT_VERSION 4

static void order_load(void) {
	if (order_loaded) {
		return;
	}
	order_loaded = true;

	long saved_version = config_get_int("quickpanel", "layout", 1);
	int grid = saved_version < 4 ? 8 : QP_SLOT_COUNT;

	bool placed[QP_BTN_COUNT] = {false};

	// Long enough for a saved grid of empty places plus every button the file
	// never mentioned, which is the worst a hand-edited file can produce.
	uint8_t line[QP_SLOT_COUNT + QP_BTN_COUNT];
	uint8_t line_n = parse_list(config_get("quickpanel", "order", ""), line, QP_LIST_SPLIT, placed);
	if (saved_version >= 4) {
		line_n += parse_list(config_get("quickpanel", "order_more", ""), line + line_n,
							 (uint8_t)(QP_SLOT_COUNT - line_n), placed);
	}
	hidden_n = parse_list(config_get("quickpanel", "hidden", ""), hidden, QP_BTN_COUNT, placed);
	hidden_n += parse_list(config_get("quickpanel", "hidden_more", ""), hidden + hidden_n,
						   (uint8_t)(QP_BTN_COUNT - hidden_n), placed);

	// Anything the file did not mention: a fresh install, or a button that did
	// not exist when it was written. It goes into the panel, because a control
	// nobody has decided about is better offered than hidden -- except the two
	// below, and the grid is already full without them.
	for (int i = 0; i < QP_BTN_COUNT; i++) {
		if (placed[i]) {
			continue;
		}
		// Crossfade, which the migration below is taking out on purpose, and the
		// buttons that arrive into a panel already holding eight: DLNA, the three
		// sleep timers, Wi-Fi transfer, gapless and Soundfield. Appending them would change a
		// panel nobody asked to change, so they wait among the unused ones, where
		// the settings page shows them.
		bool waits = i == QP_BTN_DLNA || i == QP_BTN_SLEEP_MUSIC || i == QP_BTN_SLEEP_AUDIOBOOK ||
					 i == QP_BTN_SLEEP_PODCAST || i == QP_BTN_WIFI_TRANSFER || i == QP_BTN_GAPLESS ||
					 i == QP_BTN_SOUNDFIELD;
		if ((saved_version < 2 && i == QP_BTN_FADE) || waits) {
			hidden[hidden_n++] = (uint8_t)i;
		} else {
			line[line_n++] = (uint8_t)i;
		}
	}

	if (saved_version < 2) {
		// Crossfade out, SonixLink into the place it held. By name and not by
		// index, because the saved order is the user's and not the built-in one.
		for (int i = 0; i < line_n; i++) {
			if (line[i] != QP_BTN_FADE) {
				continue;
			}
			line[i] = QP_BTN_SONIXLINK;
			hidden[hidden_n++] = QP_BTN_FADE;

			// SonixLink was appended a moment ago as an unmentioned button; now
			// that it has a place of its own, that copy has to go.
			for (int j = i + 1; j < line_n; j++) {
				if (line[j] == QP_BTN_SONIXLINK) {
					memmove(&line[j], &line[j + 1], (size_t)(line_n - j - 1));
					line_n--;
					break;
				}
			}
			break;
		}
	}

	// Into the grid. From version 3 on the list already carries the empty
	// places as QP_BTN_NONE, so this is a copy; below it, it is the pour.
	int at = 0;
	for (int i = 0; i < line_n && at < grid; i++) {
		slots[at++] = line[i];
	}
	while (at < QP_SLOT_COUNT) {
		slots[at++] = QP_BTN_NONE;
	}

	// Whatever did not fit, which only the buttons appended above can be.
	for (int i = grid; i < line_n; i++) {
		if (line[i] < QP_BTN_COUNT) {
			hidden[hidden_n++] = line[i];
		}
	}
}

// Writes `count` names from `items` under `key`, "-" for an empty place.
static void write_list(const char *key, const uint8_t *items, int count) {
	char text[QP_LIST_SPLIT * 20];
	size_t used = 0;

	text[0] = '\0';
	for (int i = 0; i < count; i++) {
		const char *name = items[i] < QP_BTN_COUNT ? button_key[items[i]] : QP_SLOT_EMPTY_KEY;
		int wrote = snprintf(text + used, sizeof(text) - used, "%s%s", i ? "," : "", name);
		if (wrote <= 0 || (size_t)wrote >= sizeof(text) - used) {
			break;
		}
		used += (size_t)wrote;
	}
	config_set("quickpanel", key, text);
}

static void order_save(void) {
	// Up to the last button: the empty places after it are what a short list
	// reads back as anyway.
	int last = QP_SLOT_COUNT;
	while (last > 0 && slots[last - 1] >= QP_BTN_COUNT) {
		last--;
	}
	int head = last < QP_LIST_SPLIT ? last : QP_LIST_SPLIT;
	write_list("order", slots, head);
	write_list("order_more", slots + head, last - head);

	head = hidden_n < QP_LIST_SPLIT ? hidden_n : QP_LIST_SPLIT;
	write_list("hidden", hidden, head);
	write_list("hidden_more", hidden + head, hidden_n - head);

	config_set_int("quickpanel", "layout", QP_LAYOUT_VERSION);
	config_save();
}

static lv_obj_t *button_widget(quickpanel_button_t which) {
	switch (which) {
	case QP_BTN_WIFI:
		return wifi_btn;
	case QP_BTN_BLUETOOTH:
		return bt_btn;
	case QP_BTN_AIRPLAY:
		return airplay_btn;
	case QP_BTN_MSEB:
		return mseb_btn;
	case QP_BTN_EQ:
		return eq_btn;
	case QP_BTN_FADE:
		return fade_btn;
	case QP_BTN_GAIN:
		return gain_btn;
	case QP_BTN_LINEOUT:
		return lineout_btn;
	case QP_BTN_SONIXLINK:
		return sonixlink_btn;
	case QP_BTN_PEQ:
		return peq_btn;
	case QP_BTN_DLNA:
		return dlna_btn;
	case QP_BTN_SLEEP_MUSIC:
		return sleep_music_btn;
	case QP_BTN_SLEEP_AUDIOBOOK:
		return sleep_audiobook_btn;
	case QP_BTN_SLEEP_PODCAST:
		return sleep_podcast_btn;
	case QP_BTN_WIFI_TRANSFER:
		return wifi_transfer_btn;
	case QP_BTN_GAPLESS:
		return gapless_btn;
	case QP_BTN_SOUNDFIELD:
		return soundfield_btn;
	default:
		return NULL;
	}
}

static void tile_place(lv_obj_t *tile, int column, int row, int columns, int height) {
	int w = (panel_w - 2 * TILE_MARGIN - 3 * TILE_GAP) / QP_BUTTONS_PER_LINE;
	lv_obj_set_size(tile, columns * w + (columns - 1) * TILE_GAP, height);
	lv_obj_set_pos(tile, TILE_MARGIN + column * (w + TILE_GAP), TILE_TOP + row * (height + TILE_GAP));
}

// The name of a tile that has one, in its corner. The radios are known by their
// icons, the sleep timers say how long they are (refresh_audio_buttons), and a
// name too long for the tile is left out.
static void tile_name(quickpanel_button_t which, lv_obj_t *btn) {
	lv_obj_t *caption = lv_obj_get_child(btn, TILE_CAPTION_CHILD);
	bool named = which != QP_BTN_WIFI && which != QP_BTN_BLUETOOTH && which != QP_BTN_AIRPLAY &&
				 which != QP_BTN_SLEEP_MUSIC && which != QP_BTN_SLEEP_AUDIOBOOK && which != QP_BTN_SLEEP_PODCAST;
	if (!named) {
		return;
	}
	char text[96];
	metro_upper(which == QP_BTN_EQ ? "EQ" : tr(button_tag[which]), text, sizeof(text));
	lv_point_t size;
	lv_text_get_size(&size, text, fonts_metro(false), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	lv_label_set_text(caption, size.x <= lv_obj_get_style_width(btn, 0) - 10 ? text : "");
}

// Every button in use, then the brightness, all on show.
static void tiles_arrange(void) {
	int count = 0;
	for (int i = 0; i < QP_SLOT_COUNT; i++) {
		count += slots[i] < QP_BTN_COUNT;
	}
	int rows = (count + QP_BUTTONS_PER_LINE - 1) / QP_BUTTONS_PER_LINE + 1;
	int room = lv_obj_get_style_y(lv_obj_get_parent(np.artist), 0) - TILE_TOP;
	int height = room / rows - TILE_GAP;
	if (height > TILE_MAX_H) {
		height = TILE_MAX_H;
	}
	int at = 0;
	for (int i = 0; i < QP_SLOT_COUNT; i++) {
		lv_obj_t *btn = slots[i] < QP_BTN_COUNT ? button_widget((quickpanel_button_t)slots[i]) : NULL;
		if (!btn) {
			continue;
		}
		lv_obj_set_hidden(btn, false);
		tile_place(btn, at % QP_BUTTONS_PER_LINE, at / QP_BUTTONS_PER_LINE, 1, height);
		tile_name((quickpanel_button_t)slots[i], btn);
		// On a low tile the icon makes way for the name under it.
		lv_obj_set_style_translate_y(lv_obj_get_child(btn, TILE_ICON_CHILD), height < 90 ? -6 : 0, 0);
		at++;
	}
	tile_place(tile_minus, 0, rows - 1, 1, height);
	tile_place(tile_level, 1, rows - 1, 2, height);
	tile_place(tile_plus, 3, rows - 1, 1, height);
	char text[64];
	metro_upper(tr("brightness"), text, sizeof(text));
	lv_label_set_text(tile_level_caption, text);
}

static void order_apply(void) {
	for (int i = 0; i < hidden_n; i++) {
		lv_obj_set_hidden(button_widget((quickpanel_button_t)hidden[i]), true);
	}
	tiles_arrange();
}

int quickpanel_hidden_count(void) {
	order_load();
	return hidden_n;
}

quickpanel_button_t quickpanel_hidden_at(int position) {
	order_load();
	if (position < 0 || position >= hidden_n) {
		return QP_BTN_NONE;
	}
	return (quickpanel_button_t)hidden[position];
}

// Takes `button` out of the list of the ones left out. A handful of bytes, so a
// memmove and not a data structure.
static void hidden_remove(quickpanel_button_t button) {
	for (int i = 0; i < hidden_n; i++) {
		if (hidden[i] != button) {
			continue;
		}
		memmove(&hidden[i], &hidden[i + 1], (size_t)(hidden_n - i - 1));
		hidden_n--;
		return;
	}
}

static void layout_changed(void) {
	order_save();
	order_apply();
}

int quickpanel_in_use_count(void) {
	order_load();
	int n = 0;
	for (int i = 0; i < QP_SLOT_COUNT; i++) {
		n += slots[i] < QP_BTN_COUNT;
	}
	return n;
}

quickpanel_button_t quickpanel_in_use_at(int position) {
	order_load();
	for (int i = 0; i < QP_SLOT_COUNT; i++) {
		if (slots[i] < QP_BTN_COUNT && position-- == 0) {
			return (quickpanel_button_t)slots[i];
		}
	}
	return QP_BTN_NONE;
}

// The buttons in the panel without `button`, in order and with no gaps.
static int in_use_without(quickpanel_button_t button, uint8_t *out) {
	int n = 0;
	for (int i = 0; i < QP_SLOT_COUNT; i++) {
		if (slots[i] < QP_BTN_COUNT && slots[i] != button) {
			out[n++] = slots[i];
		}
	}
	return n;
}

static void hidden_insert(quickpanel_button_t button, int position) {
	if (position < 0) {
		position = 0;
	}
	if (position > hidden_n) {
		position = hidden_n;
	}
	memmove(&hidden[position + 1], &hidden[position], (size_t)(hidden_n - position));
	hidden[position] = (uint8_t)button;
	hidden_n++;
}

void quickpanel_move_in_use(quickpanel_button_t button, int position) {
	order_load();
	if (button < 0 || button >= QP_BTN_COUNT) {
		return;
	}
	uint8_t list[QP_SLOT_COUNT + 1];
	int n = in_use_without(button, list);
	hidden_remove(button);

	if (position < 0) {
		position = 0;
	}
	if (position > n) {
		position = n;
	}
	memmove(&list[position + 1], &list[position], (size_t)(n - position));
	list[position] = (uint8_t)button;
	n++;

	// One too many: the last goes to the top of the ones left out.
	if (n > QP_SLOT_COUNT) {
		hidden_insert((quickpanel_button_t)list[--n], 0);
	}
	for (int i = 0; i < QP_SLOT_COUNT; i++) {
		slots[i] = i < n ? list[i] : QP_BTN_NONE;
	}
	layout_changed();
}

void quickpanel_move_hidden(quickpanel_button_t button, int position) {
	order_load();
	if (button < 0 || button >= QP_BTN_COUNT) {
		return;
	}
	uint8_t list[QP_SLOT_COUNT];
	int n = in_use_without(button, list);
	for (int i = 0; i < QP_SLOT_COUNT; i++) {
		slots[i] = i < n ? list[i] : QP_BTN_NONE;
	}
	hidden_remove(button);
	hidden_insert(button, position);
	layout_changed();
}

const char *quickpanel_button_tag(quickpanel_button_t button) {
	if (button < 0 || button >= QP_BTN_COUNT) {
		return "";
	}
	return button_tag[button];
}

const lv_image_dsc_t *quickpanel_button_icon(quickpanel_button_t button) {
	switch (button) {
	case QP_BTN_WIFI:
		return &icon_wifi;
	case QP_BTN_BLUETOOTH:
		return &icon_bluetooth;
	case QP_BTN_AIRPLAY:
		return &icon_airplay_quick;
	case QP_BTN_MSEB:
		return &icon_mseb;
	case QP_BTN_EQ:
		return &icon_equalizer;
	case QP_BTN_FADE:
		return &icon_fade_track;
	case QP_BTN_GAIN:
		return &icon_low_gain;
	case QP_BTN_LINEOUT:
		return &icon_lineout;
	case QP_BTN_SONIXLINK:
		return &icon_sonixlink_quick;
	case QP_BTN_PEQ:
		return &icon_peq_quick;
	case QP_BTN_DLNA:
		return &icon_dlna_quick;
	case QP_BTN_SLEEP_MUSIC:
		return &icon_sleep_music_quick;
	case QP_BTN_SLEEP_AUDIOBOOK:
		return &icon_sleep_audiobook_quick;
	case QP_BTN_SLEEP_PODCAST:
		return &icon_sleep_podcast_quick;
	case QP_BTN_WIFI_TRANSFER:
		return &icon_wifi_transfer_quick;
	case QP_BTN_GAPLESS:
		return &icon_gapless_on_quick;
	case QP_BTN_SOUNDFIELD:
		return &icon_soundfield;
	default:
		return &icon_wifi;
	}
}

// ---------------------------------------------------------------------------
// construction
// ---------------------------------------------------------------------------

// First in line for a button's tap and hold: a press that has become a drag of
// the sheet ends there, and the button's own handlers never hear of it. The
// finger stays on a button while the sheet fades, and a button keeps its press
// while the finger leaves it, so either would otherwise end the drag by toggling
// or by opening a page.
static void button_guard_cb(lv_event_t *e) {
	if (press_dragged) {
		lv_event_stop_processing(e);
	}
}

// One quick control: a square tile with the glyph centred on it and a word in
// its corner. Callers attach their own handlers. Presses bubble on to the sheet,
// so a drag that starts on a tile is a drag like any other.
static lv_obj_t *make_button(const lv_image_dsc_t *glyph) {
	lv_obj_t *btn = lv_btn_create(panel);
	lv_obj_set_event_bubble(btn, true);
	lv_obj_add_event_cb(btn, button_guard_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(btn, button_guard_cb, LV_EVENT_LONG_PRESSED, NULL);
	lv_obj_set_style_radius(btn, 0, 0);
	lv_obj_set_style_pad_all(btn, 0, 0);
	lv_obj_set_style_bg_color(btn, TILE_BG, 0);
	lv_obj_set_style_bg_color(btn, TILE_BG_PRESSED, LV_STATE_PRESSED);
	lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 0, 0);

	lv_obj_t *icon = lv_image_create(btn);
	lv_image_set_src(icon, glyph);
	lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
	lv_obj_center(icon);

	lv_obj_t *caption = lv_label_create(btn);
	lv_label_set_text(caption, "");
	lv_obj_set_style_text_font(caption, fonts_metro(false), 0);
	lv_obj_align(caption, LV_ALIGN_BOTTOM_RIGHT, -5, -1);
	return btn;
}

// Paints a button for its state: white while on, grey while off.
static void button_set_on(lv_obj_t *btn, bool on) {
	lv_color_t ink = on ? lv_color_white() : TILE_OFF;
	lv_obj_set_style_image_recolor(lv_obj_get_child(btn, TILE_ICON_CHILD), ink, 0);
	lv_obj_set_style_text_color(lv_obj_get_child(btn, TILE_CAPTION_CHILD), ink, 0);
}

// Whether that timer will actually stop the music: the switch on AND a length
// chosen. See the note over the handlers.
static bool sleep_timer_armed(sleeptimer_kind_t kind);

// The corner of a sleep timer's tile: how long, or OFF.
static void sleep_tile_show(lv_obj_t *btn, sleeptimer_kind_t kind) {
	int minutes = sleep_timer_armed(kind) ? sleeptimer_minutes(kind) : 0;
	char text[32];
	if (minutes >= 60) {
		snprintf(text, sizeof(text), "%dH %02dM", minutes / 60, minutes % 60);
	} else if (minutes > 0) {
		snprintf(text, sizeof(text), "%dM", minutes);
	} else {
		metro_upper(tr("trackmenu_rg_off"), text, sizeof(text));
	}
	lv_label_set_text(lv_obj_get_child(btn, TILE_CAPTION_CHILD), text);
}

// Repaints every button from the state it switches, so the panel shows
// the truth even when the setting was changed somewhere else.
static void refresh_audio_buttons(void) {
	button_set_on(eq_btn, eq_get_enabled());
	button_set_on(mseb_btn, mseb_get_enabled());
	button_set_on(soundfield_btn, soundfield_get_enabled());
	button_set_on(wifi_btn, wifi_get_enabled());
	button_set_on(bt_btn, bluetooth_get_enabled());
	button_set_on(fade_btn, musicsettings_fade_enabled());
	button_set_on(airplay_btn, airplay_get_enabled());
	button_set_on(sonixlink_btn, sonixlink_get_enabled());
	button_set_on(dlna_btn, dlna_get_enabled());
	button_set_on(peq_btn, peq_get_enabled());
	button_set_on(sleep_music_btn, sleep_timer_armed(SLEEPTIMER_MUSIC));
	button_set_on(sleep_audiobook_btn, sleep_timer_armed(SLEEPTIMER_AUDIOBOOK));
	button_set_on(sleep_podcast_btn, sleep_timer_armed(SLEEPTIMER_PODCAST));
	button_set_on(wifi_transfer_btn, wifitransfer_get_enabled());

	// Bit-perfect holds the effects off (musicsettings.c): their buttons are
	// greyed out and take no touch, the press that opens their page included.
	bool pure = audio_get_bit_perfect();
	lv_obj_t *effects[] = {eq_btn, mseb_btn, peq_btn, fade_btn, soundfield_btn};
	for (size_t i = 0; i < sizeof(effects) / sizeof(effects[0]); i++) {
		if (effects[i]) {
			lv_obj_set_state(effects[i], LV_STATE_DISABLED, pure);
			lv_obj_set_style_opa(effects[i], pure ? LV_OPA_40 : LV_OPA_COVER, 0);
		}
	}

	bool high = musicsettings_high_gain();
	button_set_on(gain_btn, high);
	button_set_on(lineout_btn, lineout_is_active());

	// The drawing changes with the state as well as the fill: the two halves
	// closed up while on, apart while off.
	bool gapless = musicsettings_gapless_enabled();
	if (gapless_btn) {
		lv_obj_t *icon = lv_obj_get_child(gapless_btn, 0);
		if (icon) {
			lv_image_set_src(icon, gapless ? &icon_gapless_on_quick : &icon_gapless_off_quick);
		}
	}
	button_set_on(gapless_btn, gapless);

	char text[32];
	metro_upper(tr(high ? "quickpanel_gain_high" : "quickpanel_gain_low"), text, sizeof(text));
	lv_label_set_text(tile_gain_value, text);
	lv_point_t size;
	lv_text_get_size(&size, text, fonts_metro_row(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	bool fits = size.x <= lv_obj_get_style_width(gain_btn, 0) - 6;
	lv_obj_set_style_text_font(tile_gain_value, fits ? fonts_metro_row() : fonts_metro_caption(), 0);
	// A value rather than a switch: never greyed.
	lv_obj_set_style_text_color(lv_obj_get_child(gain_btn, TILE_CAPTION_CHILD), lv_color_white(), 0);
	sleep_tile_show(sleep_music_btn, SLEEPTIMER_MUSIC);
	sleep_tile_show(sleep_audiobook_btn, SLEEPTIMER_AUDIOBOOK);
	sleep_tile_show(sleep_podcast_btn, SLEEPTIMER_PODCAST);
}

// After a button has switched something: the buttons repaint, and the page
// under the sheet is told, since it may be the very page that setting lives on
// and must not go on showing the old state. Pages that carry one of these
// settings answer LV_EVENT_REFRESH by reading it again; the rest ignore it.
static void toggled(void) {
	refresh_audio_buttons();
	lv_obj_t *page = lv_screen_active();
	if (page) {
		lv_obj_send_event(page, LV_EVENT_REFRESH, NULL);
	}
}

// Line out: the jack driven for an amplifier, at the fixed level the stock
// player uses. Switching it on is worth a word first -- the output goes to full
// scale, and a pair of headphones still in the socket would say so loudly --
// while switching it off needs none, since it only ever lowers the level back
// to the user's own.
// The level moves the instant the mode is switched, so the number in the status
// bar has to move with it. Left to the bar's own poll, the figure would lag the
// sound by up to a second.
static void lineout_applied(void) {
	refresh_audio_buttons();
	topbar_refresh_volume(get_volume_percent());
}

static void lineout_confirmed(void *user) {
	(void)user;
	lineout_set(true);
	lineout_applied();
}

static void lineout_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}

	if (lineout_is_active()) {
		lineout_set(false);
		lineout_applied();
		return;
	}

	// Nothing to drive: an empty socket, or sound going out over the air, where
	// the fixed level would reach the headphones as an absolute volume.
	if (bluetooth_audio_active() || headphone_jack_state() == JACK_NONE) {
		gui_notify_popup("quickpanel_line_out_needs_the_jack");
		return;
	}

	quickpanel_close(); // the dialog belongs to the page, not under the sheet
	confirm_show("quickpanel_line_out", tr("quickpanel_the_volume_will_go_to_100"), "quickpanel_activate", lineout_confirmed, NULL);
}

static void wifi_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}
	if (!wifi_available()) {
		return; // no radio to switch; the settings page explains why
	}
	wifi_set_enabled(!wifi_get_enabled());
	toggled();
	topbar_refresh_radios();
}

static void bt_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}
	if (!bluetooth_available()) {
		return;
	}
	bluetooth_set_enabled(!bluetooth_get_enabled());
	toggled();
	topbar_refresh_radios();
}

// Whether there is a network to be reachable on. The same question the pages of
// these three services ask, so the button and the page never disagree.
static bool wifi_is_connected(void) {
	wifi_status_t status;
	wifi_get_status(&status);
	return status.state == WIFI_STATE_CONNECTED && status.ip[0] != '\0';
}

// Switching one of the network services on with no network. Says so and
// refuses, rather than lighting a button for something nothing can reach.
//
// Switching OFF is never gated: if it is on it goes off, whatever has happened
// to the network meanwhile.
static bool network_needed(const char *why) {
	if (wifi_is_connected()) {
		return false;
	}
	gui_notify_popup(why);
	return true;
}

// The AirPlay button switches the receiver on: from then on the player is
// merely discoverable by phones. It does not stop playback, prompt, or open
// anything. Local music stops only when a phone actually starts sending audio,
// and it is the receiving thread that stops it (play_worker in
// system/airplay.c), not this tap. Reachable is not the same as in use, and
// this matches the Wi-Fi and Bluetooth buttons beside it, which also switch on
// without switching anything off.
static void airplay_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}

	bool want = !airplay_get_enabled();

	if (want) {
		if (!airplay_available()) {
			gui_notify_popup("airplay_unavailable");
			return;
		}
		if (network_needed("quickpanel_airplay_only_works_over_wi_fi")) {
			return;
		}
	}

	airplay_set_enabled(want);
	toggled();
}

// Bit-perfect holds the effects off (musicsettings.c) and their buttons are
// disabled: a click that still reaches one changes nothing and says why.
static bool held_by_bit_perfect(void) {
	if (!audio_get_bit_perfect()) {
		return false;
	}
	toast_plain("bit_perfect_holds_off");
	return true;
}

static void mseb_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return; // the long press that opened the page must not also toggle
	}
	if (held_by_bit_perfect()) {
		return;
	}
	musicsettings_set_mseb_enabled(!mseb_get_enabled());
	toggled();
}

static void soundfield_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}
	if (held_by_bit_perfect()) {
		return;
	}
	soundfield_set_enabled(!soundfield_get_enabled());
	toggled();
}

static void eq_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}
	if (held_by_bit_perfect()) {
		return;
	}
	musicsettings_set_eq_enabled(!eq_get_enabled());
	toggled();
}

static void fade_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}
	if (held_by_bit_perfect()) {
		return;
	}
	musicsettings_set_fade_enabled(!musicsettings_fade_enabled());
	toggled();
}

// SonixLink, same contract as the radios: a tap switches the server on or off,
// a hold opens its page, which is where the address and the port are. And the
// same gate as AirPlay beside it -- a server with no network to listen on is a
// lit button that means nothing.
static void sonixlink_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}

	bool want = !sonixlink_get_enabled();
	// Bluetooth carries it too, for a paired phone: Wi-Fi is needed only when
	// Bluetooth is off.
	if (want && !bluetooth_get_enabled() && network_needed("sonixlink_needs_wifi_or_bluetooth")) {
		return;
	}

	sonixlink_set_enabled(want);
	toggled();
}

// ---------------------------------------------------------------------------
// The sleep timers
//
// Three switches for three timers, and what they are for is the switching OFF:
// "it is later than I thought, do not stop" is a thing somebody thinks with the
// player already in their hand, without wanting to walk into the settings page
// of whichever of the three is counting.
//
// Lit means it will actually stop the music, which is the switch AND a length:
// the switch on with the wheels at 00:00 arms nothing (see sleeptimer.h), and a
// button lit for that would be a button that lies. Pressing one with no length
// chosen says so rather than lighting up and doing nothing.
// ---------------------------------------------------------------------------

static bool sleep_timer_armed(sleeptimer_kind_t kind) {
	return sleeptimer_enabled(kind) && sleeptimer_minutes(kind) > 0;
}

static void sleep_timer_clicked(sleeptimer_kind_t kind) {
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}

	if (sleeptimer_enabled(kind)) {
		sleeptimer_set_enabled(kind, false);
	} else if (sleeptimer_minutes(kind) > 0) {
		sleeptimer_set_enabled(kind, true);
	} else {
		gui_notify_popup("quickpanel_sleep_no_length");
		return;
	}
	toggled();
}

static void sleep_music_clicked_cb(lv_event_t *e) {
	(void)e;
	sleep_timer_clicked(SLEEPTIMER_MUSIC);
}

static void sleep_audiobook_clicked_cb(lv_event_t *e) {
	(void)e;
	sleep_timer_clicked(SLEEPTIMER_AUDIOBOOK);
}

static void sleep_podcast_clicked_cb(lv_event_t *e) {
	(void)e;
	sleep_timer_clicked(SLEEPTIMER_PODCAST);
}

static void open_page(lv_obj_t *screen);

// A hold opens the page that sets the length: the playback options for music,
// the audiobook options, the podcast settings. Looked up at the press rather
// than when the buttons are made, since not every one of those pages exists
// by then.
static void sleep_page_cb(lv_event_t *e) {
	sleeptimer_kind_t kind = (sleeptimer_kind_t)(intptr_t)lv_event_get_user_data(e);
	lv_obj_t *screen = kind == SLEEPTIMER_MUSIC		 ? musicsettings_playback_screen()
					   : kind == SLEEPTIMER_AUDIOBOOK ? audiobooksettings_screen
													  : podcastpage_settings_screen();
	open_page(screen);
}

// DLNA, the third of the same family: a phone pushes music at the player over
// the network, so without one there is nothing to push it from.
static void dlna_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}

	bool want = !dlna_get_enabled();

	if (want) {
		if (!dlna_available()) {
			gui_notify_popup("dlna_unavailable");
			return;
		}
		if (network_needed("quickpanel_dlna_only_works_over_wi_fi")) {
			return;
		}
	}

	dlna_set_enabled(want);
	toggled();
}

// Wi-Fi transfer. The server lives only as long as its page is open (see
// gui/wireless/wifitransfer.h), so switching it on opens the page with the
// server starting; switching it off stops it where it is. Same network gate as
// the three above.
static void wifi_transfer_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}

	if (wifitransfer_get_enabled()) {
		wifitransfer_page_stop();
		toggled();
		return;
	}
	if (!wifitransfer_available()) {
		gui_notify_popup("wifitransfer_unavailable");
		return;
	}
	if (network_needed("quickpanel_wifitransfer_only_works_over_wi_fi")) {
		return;
	}

	quickpanel_close();
	bool from_player = player_sheet_is_open();
	if (from_player) {
		player_sheet_close(false);
	}
	wifitransfer_page_open_started();
	if (from_player) {
		switcher_set_player_return(wifitransfer_screen);
	}
}

// The parametric equaliser, same contract as the graphic one beside it: a tap
// switches it, a hold opens its page.
static void peq_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}
	if (held_by_bit_perfect()) {
		return;
	}
	peq_set_enabled(!peq_get_enabled());
	toggled();
}

// Gapless, the switch on the fade and gapless page: a tap flips it, a hold
// opens that page. Looked up at the press, like the sleep timer's page.
static void gapless_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}
	musicsettings_set_gapless_enabled(!musicsettings_gapless_enabled());
	toggled();
}

static void gapless_page_cb(lv_event_t *e) {
	(void)e;
	open_page(musicsettings_fade_screen());
}

static void gain_clicked_cb(lv_event_t *e) {
	(void)e;
	if (long_press_consumed) {
		long_press_consumed = false;
		return;
	}
	musicsettings_set_high_gain(!musicsettings_high_gain());
	toggled();
}

static void open_page(lv_obj_t *screen) {
	long_press_consumed = true;
	quickpanel_close();
	if (!screen) {
		return;
	}

	// The player is a sheet on the top layer, not a page: with it up, loading a
	// screen leaves the page behind the sheet, and closing the sheet puts its
	// own opener back, taking the page away again. So the sheet goes down
	// first, and leaving the page comes back into it -- the same route the
	// player's own menu takes to the queue and the track details.
	bool from_player = player_sheet_is_open();
	if (from_player) {
		player_sheet_close(false);
	}
	if (screen == lv_screen_active()) {
		return; // already there: switching would record a step nobody took
	}
	switch_screen(screen);
	if (from_player) {
		switcher_set_player_return(screen);
	}
}

static void open_page_cb(lv_event_t *e) { open_page(lv_event_get_user_data(e)); }

// A bare glyph button for the transport row.
static lv_obj_t *make_flat_button(int size, lv_event_cb_t cb) {
	lv_obj_t *btn = lv_btn_create(panel);
	lv_obj_set_size(btn, size, size);
	lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 0, 0);
	lv_obj_set_style_pad_all(btn, 0, 0);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
	return btn;
}

// The names over the transport are the way to the player: the panel goes away
// and the player comes up, as from the Music page. A tap only: a press that
// became a drag is not one.
static void open_player(void) {
	device_state_t state;
	device_state_get(&state);
	if (!state.live && !state.current_file[0]) {
		return; // nothing playing, and no player to show
	}

	quickpanel_close();
	if (!player_sheet_is_open()) {
		player_refresh_now_playing();
		switch_screen(player_screen);
	}
}

static void names_clicked_cb(lv_event_t *e) {
	(void)e;
	if (!press_dragged) {
		open_player();
	}
}

// A tile that is not one of the buttons, with its value in the middle.
static lv_obj_t *make_tile(const char *text, lv_obj_t **value) {
	lv_obj_t *tile = lv_obj_create(panel);
	lv_obj_remove_style_all(tile);
	lv_obj_set_style_bg_color(tile, TILE_BG, 0);
	lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(tile, false);
	lv_obj_set_event_bubble(tile, true);
	*value = lv_label_create(tile);
	lv_label_set_text(*value, text);
	lv_obj_set_style_text_font(*value, fonts_metro_row(), 0);
	lv_obj_set_style_text_color(*value, lv_color_white(), 0);
	lv_obj_center(*value);
	return tile;
}

static lv_obj_t *make_brightness_step(const char *text, bool up) {
	lv_obj_t *sign;
	lv_obj_t *tile = make_tile(text, &sign);
	lv_obj_set_style_bg_color(tile, TILE_BG_PRESSED, LV_STATE_PRESSED);
	lv_obj_add_event_cb(tile, brightness_tile_cb, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)up);
	lv_obj_add_event_cb(tile, brightness_tile_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(uintptr_t)up);
	lv_obj_add_event_cb(tile, brightness_tile_cb, LV_EVENT_CLICKED, NULL);
	return tile;
}

static lv_obj_t *make_transport(lv_event_cb_t cb, int size, int x, const lv_image_dsc_t *glyph, lv_obj_t **icon) {
	lv_obj_t *btn = make_flat_button(size, cb);
	lv_obj_set_event_bubble(btn, true);
	lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, x, -(TILES_RING_BOTTOM + (TILES_RING - size) / 2));
	lv_obj_set_style_opa(btn, LV_OPA_40, LV_STATE_DISABLED);
	*icon = lv_image_create(btn);
	lv_image_set_src(*icon, glyph);
	lv_obj_set_style_image_recolor(*icon, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(*icon, LV_OPA_COVER, 0);
	lv_obj_center(*icon);
	return btn;
}

static lv_obj_t *make_name(lv_obj_t *parent, const lv_font_t *font, int y) {
	lv_obj_t *label = lv_label_create(parent);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_set_height(label, lv_font_get_line_height(font));
	lv_obj_set_y(label, y);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_style_text_color(label, lv_color_white(), 0);
	scrolltext_apply(label);
	return label;
}

static void tiles_build(void) {
	tile_minus = make_brightness_step("\xe2\x88\x92", false);
	tile_plus = make_brightness_step("+", true);
	tile_level = make_tile("", &tile_level_value);
	tile_level_caption = lv_label_create(tile_level);
	lv_obj_set_style_text_font(tile_level_caption, fonts_metro(false), 0);
	lv_obj_set_style_text_color(tile_level_caption, lv_color_white(), 0);
	lv_obj_align(tile_level_caption, LV_ALIGN_BOTTOM_RIGHT, -5, -1);

	tile_gain_value = lv_label_create(gain_btn);
	lv_label_set_text(tile_gain_value, "");
	lv_obj_set_style_text_font(tile_gain_value, fonts_metro_row(), 0);
	lv_obj_set_style_text_color(tile_gain_value, lv_color_white(), 0);
	lv_obj_center(tile_gain_value);

	int artist_h = lv_font_get_line_height(fonts_metro_caption());
	int names_h = artist_h + lv_font_get_line_height(fonts_metro_row());
	lv_obj_t *names = lv_obj_create(panel);
	lv_obj_remove_style_all(names);
	lv_obj_set_size(names, panel_w - 2 * TILE_MARGIN, names_h);
	lv_obj_set_pos(names, TILE_MARGIN, panel_h - TILES_NAMES_BOTTOM - names_h);
	lv_obj_set_scrollable(names, false);
	lv_obj_set_event_bubble(names, true);
	lv_obj_add_event_cb(names, names_clicked_cb, LV_EVENT_CLICKED, NULL);
	np.artist = make_name(names, fonts_metro_caption(), 0);
	np.title = make_name(names, fonts_metro_row(), artist_h);

	int apart = TILES_RING / 2 + 38 + 38;
	np.prev_btn = make_transport(prev_cb, 76, -apart, &icon_skip_back_large, &np.prev_icon);
	np.next_btn = make_transport(next_cb, 76, apart, &icon_skip_forward_large, &np.next_icon);
	np.play_btn = make_transport(play_cb, TILES_RING, 0, &icon_play_large, &np.play_icon);
	lv_obj_set_style_radius(np.play_btn, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_color(np.play_btn, lv_color_white(), 0);
	lv_obj_set_style_border_width(np.play_btn, 5, 0);
}

void quickpanel_init(gui_config_t *cfg) {
	panel_h = cfg->screen_height;
	panel_w = cfg->screen_width;

	veil = lv_obj_create(lv_layer_top());
	lv_obj_set_size(veil, lv_pct(100), lv_pct(100));
	lv_obj_set_pos(veil, 0, 0);
	lv_obj_set_style_bg_opa(veil, LV_OPA_TRANSP, 0); // a tap target, not a dimmer
	lv_obj_set_style_border_width(veil, 0, 0);
	lv_obj_set_style_radius(veil, 0, 0);
	lv_obj_set_style_pad_all(veil, 0, 0);
	lv_obj_set_scrollable(veil, false);
	lv_obj_set_hidden(veil, true);
	lv_obj_add_event_cb(veil, veil_clicked_cb, LV_EVENT_CLICKED, NULL);

	backdrop = lv_image_create(veil);
	lv_obj_set_pos(backdrop, 0, 0);
	lv_obj_set_style_image_recolor(backdrop, lv_color_black(), 0);
	lv_obj_set_style_image_recolor_opa(backdrop, BACKDROP_DIM, 0);

	// The sheet fills the whole screen, iOS-control-centre style.
	panel = lv_obj_create(veil);
	lv_obj_set_size(panel, panel_w, panel_h);
	lv_obj_set_pos(panel, 0, 0);
	lv_obj_add_style(panel, &theme_style_screen, 0);
	lv_obj_set_style_radius(panel, 0, 0);
	lv_obj_set_style_border_width(panel, 0, 0);
	lv_obj_set_style_pad_all(panel, 0, 0);
	lv_obj_set_scrollable(panel, false);
	lv_obj_set_event_bubble(panel, false);
	lv_obj_set_clickable(panel, true);
	lv_obj_add_event_cb(panel, panel_drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(panel, panel_drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(panel, panel_drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(panel, panel_drag_cb, LV_EVENT_PRESS_LOST, NULL);
	lv_obj_add_event_cb(panel, panel_clicked_cb, LV_EVENT_CLICKED, NULL);

	// The radios: a tap switches them, a hold opens their page, the same contract
	// MSEB and the equalizer use.
	wifi_btn = make_button(&icon_wifi);
	lv_obj_add_event_cb(wifi_btn, wifi_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(wifi_btn, open_page_cb, LV_EVENT_LONG_PRESSED, wifisettings_screen);

	bt_btn = make_button(&icon_bluetooth);
	lv_obj_add_event_cb(bt_btn, bt_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(bt_btn, open_page_cb, LV_EVENT_LONG_PRESSED, btsettings_screen);

	// AirPlay sits beside the other two radios because it is a switch to reach
	// while doing something else, not a page to enter. Same contract as Wi-Fi and
	// Bluetooth: tap switches it, long press opens the page, which remains where
	// the incoming stream is shown.
	airplay_btn = make_button(&icon_airplay_quick);
	lv_obj_add_event_cb(airplay_btn, airplay_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(airplay_btn, open_page_cb, LV_EVENT_LONG_PRESSED, airplay_screen);

	// MSEB and the equalizer: tap to switch on or off, hold to open the page.
	mseb_btn = make_button(&icon_mseb);
	lv_obj_add_event_cb(mseb_btn, mseb_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(mseb_btn, open_page_cb, LV_EVENT_LONG_PRESSED, musicsettings_mseb_screen());

	soundfield_btn = make_button(&icon_soundfield);
	lv_obj_add_event_cb(soundfield_btn, soundfield_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(soundfield_btn, open_page_cb, LV_EVENT_LONG_PRESSED, musicsettings_soundfield_screen());

	eq_btn = make_button(&icon_equalizer);
	lv_obj_add_event_cb(eq_btn, eq_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(eq_btn, open_page_cb, LV_EVENT_LONG_PRESSED, musicsettings_eq_screen());

	// Crossfade, same contract: tap switches it, hold opens its page.
	fade_btn = make_button(&icon_fade_track);
	lv_obj_add_event_cb(fade_btn, fade_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(fade_btn, open_page_cb, LV_EVENT_LONG_PRESSED, musicsettings_fade_screen());

	// Gain is the odd control: two states rather than on and off, so its tile
	// says which in place of a glyph. Low gain is not "off", it is the normal
	// setting.
	//
	// No long press here: gain is a plain switch on the music settings page
	// rather than a section of its own, so there is no page to shortcut to, and
	// opening the whole page from a hold surprised more than it helped.
	gain_btn = make_button(&icon_low_gain);
	lv_obj_set_hidden(lv_obj_get_child(gain_btn, TILE_ICON_CHILD), true);
	lv_obj_add_event_cb(gain_btn, gain_clicked_cb, LV_EVENT_CLICKED, NULL);

	// Line out: a tap switches the jack between headphones and an amplifier. No
	// long press either -- there is no page behind it.
	lineout_btn = make_button(&icon_lineout);
	lv_obj_add_event_cb(lineout_btn, lineout_clicked_cb, LV_EVENT_CLICKED, NULL);

	sonixlink_btn = make_button(&icon_sonixlink_quick);
	lv_obj_add_event_cb(sonixlink_btn, sonixlink_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(sonixlink_btn, open_page_cb, LV_EVENT_LONG_PRESSED, sonixlink_screen);

	peq_btn = make_button(&icon_peq_quick);
	lv_obj_add_event_cb(peq_btn, peq_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(peq_btn, open_page_cb, LV_EVENT_LONG_PRESSED, peqpage_screen());

	dlna_btn = make_button(&icon_dlna_quick);
	lv_obj_add_event_cb(dlna_btn, dlna_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(dlna_btn, open_page_cb, LV_EVENT_LONG_PRESSED, dlna_screen);

	// Each of the three opens, on a long press, the page of its own kind of
	// listening, where its length is chosen.
	sleep_music_btn = make_button(&icon_sleep_music_quick);
	lv_obj_add_event_cb(sleep_music_btn, sleep_music_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(sleep_music_btn, sleep_page_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)SLEEPTIMER_MUSIC);

	sleep_audiobook_btn = make_button(&icon_sleep_audiobook_quick);
	lv_obj_add_event_cb(sleep_audiobook_btn, sleep_audiobook_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(sleep_audiobook_btn, sleep_page_cb, LV_EVENT_LONG_PRESSED,
						(void *)(intptr_t)SLEEPTIMER_AUDIOBOOK);

	sleep_podcast_btn = make_button(&icon_sleep_podcast_quick);
	lv_obj_add_event_cb(sleep_podcast_btn, sleep_podcast_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(sleep_podcast_btn, sleep_page_cb, LV_EVENT_LONG_PRESSED,
						(void *)(intptr_t)SLEEPTIMER_PODCAST);

	// A tap opens the page with the server starting; a hold opens it as it is.
	wifi_transfer_btn = make_button(&icon_wifi_transfer_quick);
	lv_obj_add_event_cb(wifi_transfer_btn, wifi_transfer_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(wifi_transfer_btn, open_page_cb, LV_EVENT_LONG_PRESSED, wifitransfer_screen);

	gapless_btn = make_button(&icon_gapless_off_quick);
	lv_obj_add_event_cb(gapless_btn, gapless_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(gapless_btn, gapless_page_cb, LV_EVENT_LONG_PRESSED, NULL);

	// Built in the order above, then arranged into the user's -- see
	// Settings > More > Control centre.
	tiles_build();
	order_load();
	order_apply();

	poll_timer = lv_timer_create(poll_cb, PANEL_POLL_MS, NULL);
	lv_timer_pause(poll_timer);
}
