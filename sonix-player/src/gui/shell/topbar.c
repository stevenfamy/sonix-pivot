#include "topbar.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/clocklabel.h"
#include "src/gui/shell/icons.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/quickpanel.h"
#include "src/gui/shell/theme.h"
#include "src/system/remote/airplay.h"
#include "src/system/audio/alsa-controls.h"
#include "src/system/audio/audio.h"
#include "src/system/audio/usbaudio.h"
#include "src/system/bluetooth/bluetooth.h"
#include "src/system/device/clock.h"
#include "src/system/core/config.h"
#include "src/system/playback/device_state.h"
#include "src/system/bluetooth/btreceiver.h"
#include "src/system/device/led.h"
#include "src/system/streaming/podcastcache.h"
#include "src/system/device/power.h"
#include "src/system/remote/sonixlink.h"
#include "src/system/device/usb.h"
#include "src/system/audio/usbdac.h"
#include "src/system/net/wifi.h"
#include "src/system/net/wifitransfer.h"

// At and below this the charge is written in red, unless it is going up.
#define BATTERY_LOW_PERCENT 15

// A radio that is on but connected to nothing is drawn at this opacity; full
// opacity means something is on the other end.
#define RADIO_IDLE_OPA LV_OPA_40

// The radios get their own timer rather than riding the battery poll: five
// seconds is far too long to notice a network dropping, and reading two
// mutex-guarded structs costs nothing.
#define RADIO_POLL_MS 2000

// The jacks, the USB-C port and the charger. Fast enough that the glyph changes
// while the plug is still going in, which is the only rate that reads as
// "immediately".
#define JACK_POLL_MS 250

// How many of those polls have to agree before the charge state is acted on.
#define CHARGE_SETTLE_POLLS 3

// How far down a press has to end, with no drag having started, for the pull on
// the status bar to count as a flick and open the control centre anyway.
// Comfortably more than the wobble of a tap.
#define FLICK_OPEN_PX 24

static lv_obj_t *top_bar;
static lv_obj_t *signs; // all of it, packed to the right edge
static lv_obj_t *clock_label;
static lv_obj_t *wifi_icon;
static lv_obj_t *bt_icon;
static lv_obj_t *play_icon; // hidden when nothing is loaded
static lv_obj_t *bat_bolt;	// while charging
static lv_obj_t *bat_label;
static void refresh_play_icon(const device_state_t *state);
static lv_timer_t *battery_timer;
static lv_timer_t *jack_timer;

// The last battery reading painted: the poll only repaints when it has moved.
static int last_battery_percent = -2;
static int last_battery_charging = -1;

// A page painted in a colour of its own -- an album in its sleeve's -- has the
// bar in that colour too, a shade darker as the theme's own bar is, with the
// glyphs and the type in the ink worked out for it. Only while that page is
// the one shown: `tint_page` is the page being shown, set as it is loaded.
//
// The glyphs and the labels wear two styles added after the theme's, empty
// until a tint is in force; the red of a low battery is set on the label itself
// and wins over any style.
static lv_obj_t *tint_screen;
static lv_obj_t *tint_page;
static lv_color_t tint_bg;
static lv_color_t tint_ink;
static bool tint_active;
static bool tint_held;	// topbar_tint_hold()
static bool over_player; // topbar_over_player()
static lv_style_t tint_text_style;
static lv_style_t tint_icon_style;

static void paint_status_background(void) {
	if (tint_active) {
		lv_obj_set_style_bg_color(top_bar, tint_bg, 0);
	} else {
		lv_obj_remove_local_style_prop(top_bar, LV_STYLE_BG_COLOR, 0);
	}
	// The player's picture runs to the top of the screen, behind the signs.
	lv_obj_set_style_bg_opa(top_bar, over_player ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
}
static lv_timer_t *clock_timer;
static lv_timer_t *radio_timer;

// Parses the sysfs capacity string. Returns -1 when it is not a number: the
// host build has no battery and its reader returns "!!".
static int parse_percent(const char *text) {
	if (!text || text[0] < '0' || text[0] > '9')
		return -1;

	int value = atoi(text);
	if (value < 0)
		value = 0;
	if (value > 100)
		value = 100;
	return value;
}

// The charge as a number, with a bolt before it while it is going up. Nothing
// at all where there is no battery to read.
static void update_battery_indicator(int percent, bool charging) {
	lv_obj_set_hidden(bat_bolt, !charging);
	if (percent < 0) {
		lv_label_set_text(bat_label, "");
		return;
	}
	lv_label_set_text_fmt(bat_label, "%d%%", percent);
	if (percent <= BATTERY_LOW_PERCENT && !charging) {
		lv_obj_set_style_text_color(bat_label, lv_color_make(220, 60, 50), 0);
	} else {
		lv_obj_remove_local_style_prop(bat_label, LV_STYLE_TEXT_COLOR, 0);
	}
}

// Redraws the clock. Before the time has been set there is nothing truthful to
// show, so it reads as blank rather than as 1970.
void topbar_refresh_clock(void) { clocklabel_refresh(clock_label); }

static void clock_timer_cb(lv_timer_t *timer) {
	(void)timer;
	// A time zone the network has just located goes in place first, so the
	// bar shows the time in it.
	clock_poll();
	topbar_refresh_clock();
}

static void clock_changed_cb(void *unused) {
	(void)unused;
	clock_poll();
	topbar_refresh_clock();
}

// From the network attempt's thread: onto this one.
static void clock_changed(void) { gui_post(clock_changed_cb, NULL); }

static void remember_timer_cb(lv_timer_t *timer) {
	(void)timer;
	// Correct the wall clock against the RTC, or the boot clock, before writing
	// it down, so the remembered value is right and the bar stops drifting
	// behind between wakes.
	if (clock_resync()) {
		topbar_refresh_clock();
	}
	clock_remember();
}

// What is in the jacks and on the USB-C port, four times a second off jack_timer:
// pulling out what is being listened to pauses the player.
static void poll_outputs(void) {
	static int last_state = -1;
	static int last_usb = -1;
	int state = headphone_jack_state();

	// The same poll is where line out finds out that its jack has gone: the
	// mode holds the output at a fixed level, and that level does not belong to
	// whatever is plugged in next.
	lineout_check_jack();

	// And the USB-C port, on the same beat: a DAC or a pair of USB-C
	// headphones appearing means playback has somewhere else to go.
	usbaudio_poll();

	int usb = usbaudio_active() ? 1 : 0;
	if (state == last_state && usb == last_usb) {
		return;
	}

	// Something left one of the sockets. Pausing belongs here because this is the only code that remembers what was plugged in a
	// quarter of a second ago.
	//
	// -1 is the first poll after boot, where there is no "before" to have left.
	// And only the output actually carrying the music counts: with a DAC on the
	// port or headphones on the radio, the jacks are not what anyone is
	// listening to, and pulling a cable out of an unused socket must not stop
	// the album.
	if (last_usb == 1 && usb == 0) {
		player_output_unplugged("the USB-C DAC");
	} else if (last_state > JACK_NONE && state == JACK_NONE && !usb) {
		char device[160];
		audio_get_output_device(device, sizeof(device));
		if (!device[0] || strcmp(device, "default") == 0) {
			player_output_unplugged(last_state == JACK_BALANCED ? "the 4.4 mm jack" : "the 3.5 mm jack");
		}
	}

	last_state = state;
	last_usb = usb;
}

// The two radios. Each is hidden while its radio is off and drawn at
// RADIO_IDLE_OPA while the radio is up with nothing on the other end, which is
// the difference between the wifi being on and the wifi being connected.
void topbar_refresh_radios(void) {
	if (wifi_icon) {
		wifi_status_t status;
		wifi_get_status(&status);

		// The switch, not the worker's state, decides whether the glyph is there
		// at all: flipping the toggle has to show something immediately, and
		// bringing the radio up takes a second or two during which the status
		// still reads OFF.
		if (!wifi_get_enabled()) {
			lv_obj_set_hidden(wifi_icon, true);
		} else {
			lv_obj_set_hidden(wifi_icon, false);

			if (status.state == WIFI_STATE_CONNECTED) {
				// Connected: the arc shows the signal strength.
				const lv_image_dsc_t *glyph = &icon_wifi_max;
				if (status.bars <= 0) {
					glyph = &icon_wifi_zero;
				} else if (status.bars == 1) {
					glyph = &icon_wifi_low;
				} else if (status.bars == 2) {
					glyph = &icon_wifi_high;
				}
				lv_image_set_src(wifi_icon, glyph);
				lv_obj_set_style_image_opa(wifi_icon, LV_OPA_COVER, 0);
			} else {
				// On but attached to nothing: the full arc, faded. The empty
				// glyph is a single dot at this size and reads as a speck of dust
				// rather than a radio.
				lv_image_set_src(wifi_icon, &icon_wifi_max);
				lv_obj_set_style_image_opa(wifi_icon, RADIO_IDLE_OPA, 0);
			}
		}
	}

	if (bt_icon) {
		// Same rule as the wifi glyph, and it matters more here: bringing the
		// Bluetooth stack back up takes the best part of ten seconds, and a
		// status bar that stays empty for all of them looks like the switch did
		// nothing.
		if (!bluetooth_get_enabled()) {
			lv_obj_set_hidden(bt_icon, true);
		} else {
			lv_obj_set_hidden(bt_icon, false);
			bool connected = bluetooth_get_state() == BT_STATE_CONNECTED;
			lv_obj_set_style_image_opa(bt_icon, connected ? LV_OPA_COVER : RADIO_IDLE_OPA, 0);
		}
	}
}

static void radio_timer_cb(lv_timer_t *timer) {
	(void)timer;
	topbar_refresh_radios();
}

// The playback indicator: the play glyph while a track runs, the pause glyph
// while one is loaded but stopped, nothing at all when there is no track.
void topbar_refresh_playback(void) {
	device_state_t state;
	device_state_get(&state);
	refresh_play_icon(&state);
}

static void refresh_play_icon(const device_state_t *state) {
	if (!play_icon) {
		return;
	}

	// The AirPlay glyph replaces play/pause rather than sitting beside it. Only
	// one thing comes out of the DAC, so showing both would claim two, and the
	// play triangle would be wrong anyway: the local track is stopped while the
	// phone is the one playing.
	//
	// The swap happens only while audio is actually arriving, not as soon as the
	// receiver is switched on: AirPlay stays enabled on its own (see
	// quickpanel.c), so enabled and playing are different states and the bar has
	// to report the second.
	airplay_state_t ap;
	airplay_get_state(&ap);
	if (ap.playing) {
		lv_image_set_src(play_icon, &icon_airplay_status);
		lv_obj_set_hidden(play_icon, false);
		return;
	}

	if (state->status == AUDIO_STATUS_PLAYING) {
		lv_image_set_src(play_icon, &icon_play_status);
	} else if (state->current_file[0]) {
		lv_image_set_src(play_icon, &icon_pause_status);
	} else {
		lv_obj_set_hidden(play_icon, true);
		return;
	}

	lv_obj_set_hidden(play_icon, false);
}

// The things noticed with the hands, on their own fast timer: what is in the
// jacks, what is on the USB-C port, and whether the charger is in. Everything
// here returns at once when nothing has changed.
static void jack_timer_cb(lv_timer_t *timer) {
	(void)timer;

	poll_outputs();

	// The charger, on the same beat and for the same reason as the jacks: it is
	// something the user just did with their hands, and up to five seconds of a
	// battery icon that has not noticed reads as a cable that has not gone in.
	// The reads are a handful of small sysfs files; the repaint below is what
	// costs, and it only happens when the reading has actually moved.
	device_state_refresh_battery();

	device_state_t state;
	device_state_get(&state);
	int percent = parse_percent(state.battery_percent);

	// "Charging" out of the power supplies means a cable that is supplying,
	// which stays true long after the battery has stopped taking anything. What
	// the bolt and the red LED are for is a charge in progress, so the two
	// endings of one are taken out of it: the battery full, and the charger held
	// off at the configured limit. The cable is still in and the player still
	// runs off it -- there is simply nothing left to indicate.
	bool done = state.battery_charging && percent >= 0 && (percent >= 100 || power_charging_held());

	// One number for the whole answer, so the two halves can never disagree:
	// 0 no cable, 1 a cable with nothing going into the battery, 2 charging.
	int charge_state = !state.battery_charging ? 0 : (done ? 1 : 2);

	// A new answer has to come back the same way CHARGE_SETTLE_POLLS times
	// before it is acted on.
	//
	// The supplies do not read straight for a few seconds after the panel comes
	// back: the panel's rails are opened and closed at the AXP2101, and
	// /sys/class/power_supply/usb is that same PMIC, so the load step at the
	// unblank lands in the middle of what is being read. Unfiltered it is a bolt
	// appearing and vanishing four times a second, and -- the reason this is
	// here -- an LED pattern rewritten on every flip. The charging red is a
	// ramp programmed into the SGM31324, and a rewrite restarts the ramp, so
	// what comes out is a red that stutters for as long as the reading wobbles.
	//
	// Three polls is three quarters of a second, which still shows a cable going
	// in while the plug is still moving.
	static int settled = -1; // the charge state currently being acted on
	static int candidate = -1;
	static int candidate_polls;

	if (charge_state != candidate) {
		candidate = charge_state;
		candidate_polls = 1;
		if (settled >= 0 && candidate != settled) {
			static const char *const NAMES[] = {"no cable", "cable, not charging", "charging"};
			printf("battery: the charge reading says %s; waiting for it to settle\n", NAMES[candidate]);
		}
	} else if (candidate_polls < CHARGE_SETTLE_POLLS) {
		candidate_polls++;
	}
	if (settled < 0 || candidate_polls >= CHARGE_SETTLE_POLLS) {
		settled = candidate;
	}

	if (percent == last_battery_percent && settled == last_battery_charging) {
		return;
	}
	last_battery_percent = percent;
	last_battery_charging = settled;

	update_battery_indicator(percent, settled == 2);

	// And the LED, which says the same thing in the dark, from the same settled
	// answer: the pattern is never rewritten for a reading that is about to
	// change back. The cable goes with it -- a charge that has finished still
	// leaves the player on a charger, and that is what keeps the LED off the
	// darken-in-standby option.
	led_set_charging(settled == 2);
	led_set_on_charger(settled != 0);
}

// The periodic poll: battery, volume persistence, playback glyph and the
// status LED all ride this one timer.
static void timer_update_cb(lv_timer_t *timer) {
	(void)timer;

	// Both levels are written down from this poll rather than on every step of a
	// held volume key, so a long press costs one config write instead of fifty.
	// Which key each one goes to is alsa-controls' business: it is what knows
	// which profile is current, and it writes nothing when neither has moved.
	//
	// Ungated by "remember volume": that setting is about what the player comes
	// back to after a restart (see main.c), not about whether the two profiles
	// keep their own levels while it runs.
	volume_profile_persist();

	device_state_t state;
	device_state_get(&state);

	refresh_play_icon(&state);

	// The battery and the charge LED ride jack_timer instead, which runs often
	// enough for plugging the charger in to show at once. What is on this poll
	// is what nobody is standing over -- the playback colour, Wi-Fi transfer,
	// DAC mode.
	led_update_playback(state.status == AUDIO_STATUS_PLAYING, state.stream_sample_rate,
						!state.live && podcastcache_is_episode(state.current_file),
						!state.live && audio_get_dsd_multiple() > 0);
	// Wi-Fi transfer takes the same route: its pattern stays lit, screen off
	// included, for as long as the transfer is on. The switch rather than the
	// process, because this poll is five seconds apart and the server takes a
	// moment to come up and to die -- the light would lag the toggle by most of
	// a poll in both directions.
	led_set_wifi_transfer(wifitransfer_get_enabled());

	// And Bluetooth receiver mode, which like the transfer is a thing the
	// player is doing rather than something it is playing: the blue stays on
	// for as long as the mode is, screen off included.
	led_set_bt_receiver(btreceiver_is_active());

	// And DAC mode, which plays nothing through audio.c and so reads as a
	// stopped player above. Only while the cable is really there: the mode is
	// turned off from its own page and nowhere else, so a player unplugged and
	// pocketed would otherwise keep the LED lit against the standby setting.
	usbdac_state_t dac;
	usbdac_get_state(&dac);
	bool dac_live = dac.active && usb_vbus_present();
	led_set_dac(dac_live, dac_live && dac.streaming, dac.sample_rate);
}

// A downward drag starting on the status bar pulls the control panel in, and the
// panel follows the finger the whole way instead of snapping open the moment the
// gesture is recognised. A short drag released early falls back out.
static void topbar_drag_cb(lv_event_t *e) {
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
		// The control centre is reached by dragging this bar down, so this is the
		// path that has to honour the block. Guarding quickpanel_open() would not
		// cover it: this handler never calls it, it drives the panel directly
		// through quickpanel_drag_*().
		tracking = !quickpanel_is_open() && !quickpanel_blocked();
		engaged = false;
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
			if (dy < 8) {
				return; // still a press, not a pull
			}
			engaged = true;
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
			return;
		}

		// A flick quick enough to be over between two reads of the touch panel
		// produces a press and a release with no PRESSING in between, so the
		// drag above never began and the panel stayed shut -- which from the
		// outside is a control centre that sometimes ignores a fast swipe. The
		// gesture did happen: the finger went down on the bar and came up this
		// far below where it landed.
		if (dy >= FLICK_OPEN_PX) {
			quickpanel_open();
		}
	}
}

// Nothing inside the bar takes a press; the bar does.
//
// Every press on the status bar has one meaning -- pull the control centre down
// -- and topbar_drag_cb() is on the bar itself, so a child that takes the press
// first is a strip of bar where the gesture does not start. LVGL hands the
// press to the topmost clickable object under the finger and nothing bubbles up
// unless asked to, so one clickable child is one dead patch.
//
// It is easy to add one by accident: lv_obj_create() returns a clickable object
// by default, while lv_image_create() and lv_label_create() do not. So this is
// done by walking what was built rather than by remembering at each call --
// the battery indicator is two plain objects and had been taking every press
// that landed on it.
static void topbar_clear_child_presses(lv_obj_t *obj) {
	uint32_t n = lv_obj_get_child_count(obj);
	for (uint32_t i = 0; i < n; i++) {
		lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
		lv_obj_set_clickable(child, false);
		topbar_clear_child_presses(child);
	}
}

void topbar_init(gui_config_t *cfg) {
	if (top_bar != NULL) {
		return;
	}

	// The bar lives on the top layer so it stays above every screen.
	top_bar = lv_obj_create(lv_layer_top());
	lv_obj_set_size(top_bar, cfg->screen_width, cfg->top_bar_height);
	lv_obj_align(top_bar, LV_ALIGN_TOP_RIGHT, 0, 0);
	lv_obj_add_style(top_bar, &theme_style_panel, 0);
	lv_obj_set_style_border_width(top_bar, 0, 0);
	lv_obj_set_style_radius(top_bar, 0, 0);
	lv_obj_set_scrollable(top_bar, false);
	lv_obj_set_clickable(top_bar, true);
	lv_obj_add_event_cb(top_bar, topbar_drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(top_bar, topbar_drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(top_bar, topbar_drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(top_bar, topbar_drag_cb, LV_EVENT_PRESS_LOST, NULL);

	// The default container padding would inset the bar's contents, so it goes.
	lv_obj_set_style_pad_left(top_bar, 0, 0);
	lv_obj_set_style_pad_right(top_bar, 0, 0);
	lv_obj_set_style_pad_top(top_bar, 0, 0);
	lv_obj_set_style_pad_bottom(top_bar, 0, 0);

	signs = lv_obj_create(top_bar);
	lv_obj_remove_style_all(signs);
	lv_obj_set_size(signs, LV_SIZE_CONTENT, cfg->top_bar_height);
	lv_obj_align(signs, LV_ALIGN_RIGHT_MID, -cfg->padding, 0);
	lv_obj_set_scrollable(signs, false);
	lv_obj_set_flex_flow(signs, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(signs, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(signs, 12, 0);

	clock_label = clocklabel_create(signs, &font_ui_22, 22, &font_ui_14, 14);

	// All hidden until there is something to say: topbar_refresh_radios(),
	// refresh_play_icon() and update_battery_indicator().
	lv_obj_t **const icons[] = {&wifi_icon, &bt_icon, &play_icon, &bat_bolt};
	const lv_image_dsc_t *const glyphs[] = {&icon_wifi_max, &icon_bluetooth_status, &icon_play_status,
											&icon_battery_charging_bolt};
	for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); i++) {
		*icons[i] = lv_image_create(signs);
		lv_image_set_src(*icons[i], glyphs[i]);
		lv_obj_add_style(*icons[i], &theme_style_icon, 0);
		lv_obj_set_hidden(*icons[i], true);
	}
	lv_obj_set_style_margin_hor(bat_bolt, -9, 0); // its picture is mostly air
	bat_label = lv_label_create(signs);
	lv_obj_set_style_text_font(bat_label, &font_ui_22, 0);
	update_battery_indicator(-1, false);
	lv_obj_add_style(signs, &theme_style_text, 0); // the labels take it from here
	topbar_refresh_clock();

	// The tint's two styles, after the theme's so that they win over it; empty
	// until a tinted page is shown (topbar_tint_on_screen).
	lv_style_init(&tint_text_style);
	lv_style_init(&tint_icon_style);
	lv_obj_add_style(signs, &tint_text_style, 0);
	for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); i++) {
		lv_obj_add_style(*icons[i], &tint_icon_style, 0);
	}

	// Ten seconds keeps the minute from ever looking stale and costs nothing.
	clock_timer = lv_timer_create(clock_timer_cb, 10000, NULL);
	clock_set_change_hook(clock_changed);
	power_pause_in_standby(clock_timer); // a clock nobody can see is pure drain

	// The current time is written to the config, and checked against the RTC, so
	// a device whose RTC does not hold comes back up roughly right instead of at
	// 1970, and never further behind than one period.
	//
	// Every five minutes, and paused with the screen off: each round rewrites
	// device_config.ini on UBIFS, for a value that only matters if the battery
	// is pulled abruptly. What counts is writing the time when the screen goes
	// off, which power.c does by calling clock_remember() there (plus
	// clock_shutdown() on exit). The timer only earns its keep while somebody is
	// holding the device.
	lv_timer_t *remember_timer = lv_timer_create(remember_timer_cb, 300000, NULL);
	power_pause_in_standby(remember_timer);

	// What is left on the slow poll: the two volume levels written down, the
	// playback glyph, and the LED's playback colour. Nobody stands over any of
	// them with a cable in their hand.
	battery_timer = lv_timer_create(timer_update_cb, 5000, NULL);
	lv_timer_ready(battery_timer); // run immediately on startup

	// The jacks, the USB-C port and the charger keep their own, much faster
	// beat: on the five-second battery poll, plugging something in would take
	// up to five seconds to show, long enough to look broken to somebody still
	// holding the plug. A few small sysfs reads at this rate are cheap, and the
	// repainting only happens when what they find has changed.
	jack_timer = lv_timer_create(jack_timer_cb, JACK_POLL_MS, NULL);
	lv_timer_ready(jack_timer);
	// Slowed rather than stopped in standby: a jack pulled out with the screen
	// dark still has to take line out down with it, the LED still has to follow
	// the charger, and both icons have to be right before the panel comes back.
	power_slow_in_standby(jack_timer, 2000);
	// Slowed in standby, never stopped: this poll also tells led.c whether the
	// charger is in and re-evaluates the off-in-standby countdown. Stopped, the
	// LED would stay aqua for ever and never go red on a charger.
	power_slow_in_standby(battery_timer, 5000);

	// The radios keep their own faster beat: a network coming or going should
	// show up in a couple of seconds, not five.
	radio_timer = lv_timer_create(radio_timer_cb, RADIO_POLL_MS, NULL);
	lv_timer_ready(radio_timer);
	power_pause_in_standby(radio_timer);

	// Last, once everything that lives on the bar exists: see the note over the
	// function. The bar keeps its own CLICKABLE, which is what the drag hangs
	// off; only what is inside it gives presses up.
	topbar_clear_child_presses(top_bar);
}

bool topbar_is_hidden(void) { return top_bar && lv_obj_is_hidden(top_bar); }

// Puts the bar in the tint or back in the theme, for the page now shown.
static void tint_apply(void) {
	if (!top_bar) {
		return;
	}
	bool active = tint_screen && tint_page == tint_screen && !tint_held && !over_player;
	if (active == tint_active && !active) {
		paint_status_background();
		return;
	}
	tint_active = active;
	paint_status_background();

	if (active) {
		lv_style_set_text_color(&tint_text_style, tint_ink);
		lv_style_set_image_recolor(&tint_icon_style, tint_ink);
		lv_style_set_image_recolor_opa(&tint_icon_style, LV_OPA_COVER);
	} else {
		lv_style_remove_prop(&tint_text_style, LV_STYLE_TEXT_COLOR);
		lv_style_remove_prop(&tint_icon_style, LV_STYLE_IMAGE_RECOLOR);
		lv_style_remove_prop(&tint_icon_style, LV_STYLE_IMAGE_RECOLOR_OPA);
	}
	lv_obj_report_style_change(&tint_text_style);
	lv_obj_report_style_change(&tint_icon_style);
}

void topbar_tint_on_screen(lv_obj_t *screen, bool on, lv_color_t bg, lv_color_t ink) {
	if (on) {
		tint_screen = screen;
		tint_bg = bg;
		tint_ink = ink;
		tint_active = false; // apply again even if it was on: the colours are new
	} else if (tint_screen == screen) {
		tint_screen = NULL;
	}
	if (!tint_page) {
		tint_page = lv_screen_active();
	}
	tint_apply();
}

void topbar_page_shown(lv_obj_t *screen) {
	tint_page = screen;
	tint_apply();
}

void topbar_tint_hold(bool held) {
	if (tint_held == held) {
		return;
	}
	tint_held = held;
	tint_apply();
}

void topbar_over_player(bool over) {
	if (over_player == over) {
		return;
	}
	over_player = over;
	// Clear of the player's ring, which it would take the taps of.
	lv_obj_set_width(top_bar, over ? lv_pct(70) : lv_pct(100));
	tint_apply();
}

void topbar_bring_to_front(void) {
	if (top_bar) {
		lv_obj_move_foreground(top_bar);
	}
}

// Shows or hides the whole bar.
void topbar_set_hidden(bool hidden) {
	if (!top_bar) {
		return;
	}

	if (hidden) {
		lv_obj_set_hidden(top_bar, true);
	} else {
		lv_obj_set_hidden(top_bar, false);
	}
}
