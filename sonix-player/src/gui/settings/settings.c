#include "settings.h"

#include <stdio.h>
#include <stdlib.h>

#include "lvgl/lvgl.h"

#include "src/gui/settings/appearance.h"
#include "src/gui/settings/ccsettings.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/settings/devoptions.h"
#include "src/gui/settings/language.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/settings/kblayoutpage.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/powersettings.h"
#include "src/gui/settings/remap.h"
#include "src/gui/settings/screensaver.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/quickpanel.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/settings/systempage.h"
#include "src/gui/shell/theme.h"
#include "src/gui/settings/timeset.h"
#include "src/system/core/config.h"
#include "src/system/audio/headset.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/device/screenshot.h"
#include "src/system/device/system.h"

lv_obj_t *settings_screen;

static void clock_clicked_cb(lv_event_t *e) {
	(void)e;
	timeset_show();
}

// In-line remote keys on the headphone cable: play/pause and the two skips.
// Under More, since it is touched when headphones change, not daily.
static lv_obj_t *headset_switch;

static void headset_toggled_cb(lv_event_t *e) {
	(void)e;
	headset_set_controls_enabled(lv_obj_has_state(headset_switch, LV_STATE_CHECKED));
}

// Firmware update lives on the System page; see systempage.c.

// ---------------------------------------------------------------------------
// Screen: the panel brightness, a continuous slider written straight to the
// backlight (power_set_brightness), like the stock player's brightness bar.
// The chosen level is saved and handed to power_init() on the next boot.
// ---------------------------------------------------------------------------

static lv_obj_t *screensettings_screen;
static lv_obj_t *othersettings_screen;
static lv_obj_t *keyboard_screen;
static lv_obj_t *brightness_slider;
static lv_obj_t *brightness_value;
static lv_obj_t *screen_off_value;
static lv_obj_t *screen_off_slider;
static lv_obj_t *doubletap_switch;
static lv_obj_t *screensaver_switch;
static lv_obj_t *screensaver_pills;
static lv_obj_t *screensaver_album_pill;
static lv_obj_t *screensaver_images_pill;
static lv_obj_t *rotate_switch;

static void doubletap_toggle_cb(lv_event_t *e) {
	(void)e;
	bool on = lv_obj_has_state(doubletap_switch, LV_STATE_CHECKED);
	config_set_int("screen", "double_tap_wake", on ? 1 : 0);
	config_save();
	power_set_double_tap_wake(on);
}

// The two pills under the switch, and which of them is lit. Hidden with the
// screensaver off: "album or pictures" means nothing when there is no
// screensaver to show either.
static void screensaver_refresh(void) {
	if (!screensaver_switch) {
		return;
	}
	bool on = screensaver_get_enabled();
	if (on) {
		lv_obj_add_state(screensaver_switch, LV_STATE_CHECKED);
		lv_obj_set_hidden(screensaver_pills, false);
	} else {
		lv_obj_remove_state(screensaver_switch, LV_STATE_CHECKED);
		lv_obj_set_hidden(screensaver_pills, true);
	}
	// In lower case the English is also that of another tag, so a change of
	// language can pick the wrong one.
	settingsrow_set_name(lv_obj_get_child(screensaver_album_pill, 0), "queue_now_playing");
	screensaver_source_t source = screensaver_source();
	settingsrow_pill_active(screensaver_album_pill, source == SCREENSAVER_SOURCE_ALBUM);
	settingsrow_pill_active(screensaver_images_pill, source == SCREENSAVER_SOURCE_IMAGES);
}

static void screensaver_toggle_cb(lv_event_t *e) {
	(void)e;
	// Just the setting: the screensaver belongs to the next wake, not to the
	// moment the switch is flipped.
	screensaver_set_enabled(lv_obj_has_state(screensaver_switch, LV_STATE_CHECKED));
	screensaver_refresh();
}

static void screensaver_source_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	screensaver_source_t chosen = (screensaver_source_t)(intptr_t)lv_event_get_user_data(e);

	// Pictures is refused rather than accepted-and-blank: the folder is judged
	// now, while the user is looking at the answer, instead of at a wake hours
	// later with nothing to show and no way to tell why.
	if (chosen == SCREENSAVER_SOURCE_IMAGES && !screensaver_has_images()) {
		confirm_notice("settings_no_pictures_to_show", "screensaver_empty_note");
		screensaver_set_source(SCREENSAVER_SOURCE_ALBUM);
		screensaver_refresh();
		return;
	}

	screensaver_set_source(chosen);
	screensaver_refresh();
}

// Rotate screen: the picture turns 180 degrees and the touch panel with it.
// The skip keys do not: the button remap page is where a user who wants them
// the other way round says so.
static void rotate_toggle_cb(lv_event_t *e) {
	(void)e;
	bool on = lv_obj_has_state(rotate_switch, LV_STATE_CHECKED);

	display_set_rotated(on);

	config_set_int("screen", "rotate_180", on ? 1 : 0);
	config_save();

	if (on && !display_rotation_supported()) {
		gui_notify_popup("settings_rotation_unavailable");
	}
}

// The lowest level offered. The stock player never writes below 5 of its
// Blanking this panel powers its touch controller down with it, so the only
// way back is the power key. Thirty seconds is the default; "never" is there
// for anyone who would rather not be caught out by it.
//
// The setting is written under [power], where it has always lived: it is read
// by power.c, and moving the key would lose everybody's choice.
static const struct {
	int seconds;
	const char *label;
} SCREEN_OFF[] = {
	{0, "power_never"},		 {15, "power_15_seconds"}, {30, "power_30_seconds"},
	{60, "power_1_minute"},	 {120, "power_2_minutes"}, {300, "power_5_minutes"},
};
#define SCREEN_OFF_COUNT ((int)(sizeof(SCREEN_OFF) / sizeof(SCREEN_OFF[0])))
#define SCREEN_OFF_DEFAULT 30

static int screen_off_index(void) {
	int seconds = (int)config_get_int("power", "screen_off_seconds", SCREEN_OFF_DEFAULT);
	for (int i = 0; i < SCREEN_OFF_COUNT; i++) {
		if (SCREEN_OFF[i].seconds == seconds) {
			return i;
		}
	}
	return 2; // the 30 second default
}

void settings_apply_screen_off(void) {
	int seconds = SCREEN_OFF[screen_off_index()].seconds;
	power_set_screen_off_timeout((uint32_t)seconds * 1000);
	power_set_screen_off_enabled(seconds > 0);
}

static void screen_off_changed_cb(lv_event_t *e) {
	(void)e;
	int index = (int)lv_slider_get_value(screen_off_slider);
	config_set_int("power", "screen_off_seconds", SCREEN_OFF[index].seconds);
	config_save();
	settings_apply_screen_off();
	settingsrow_set_name(screen_off_value, SCREEN_OFF[index].label);
}

// The dimmest backlight level on the slider: 0 would put the backlight out.
#define BRIGHTNESS_FLOOR 1

static void brightness_show_value(long value, long max) {
	lv_label_set_text_fmt(brightness_value, "%d%%", (int)((value * 100 + max / 2) / max));
}

// Live while dragging: the panel follows the finger.
static void brightness_changed_cb(lv_event_t *e) {
	(void)e;
	long value = lv_slider_get_value(brightness_slider);
	power_set_brightness(value);
	brightness_show_value(value, lv_slider_get_max_value(brightness_slider));
}

// Persisted once, when the finger lifts -- not on every pixel of the drag.
static void brightness_released_cb(lv_event_t *e) {
	(void)e;
	config_set_int("screen", "brightness", (int)lv_slider_get_value(brightness_slider));
	config_save();
}

// The panel's real range is only known after power_init() has run, which is
// after the GUI is built -- so the slider syncs itself every time the page
// comes up.
static void screensettings_loaded_cb(lv_event_t *e) {
	(void)e;
	long max = power_get_max_brightness();
	if (max <= 0) {
		max = 100;
	}
	lv_slider_set_range(brightness_slider, BRIGHTNESS_FLOOR, (int32_t)max);

	long value = power_get_brightness();
	if (value < BRIGHTNESS_FLOOR) {
		value = max;
	}
	lv_slider_set_value(brightness_slider, (int32_t)value, LV_ANIM_OFF);
	brightness_show_value(value, max);
	screensaver_refresh();
}

static void build_screen_page(gui_config_t *cfg) {
	screensettings_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(screensettings_screen, cfg, "settings_screen");

	settingsrow_slider(container, "brightness", 0, &brightness_value, &brightness_slider, brightness_changed_cb);
	lv_slider_set_range(brightness_slider, BRIGHTNESS_FLOOR, 100);
	lv_obj_add_event_cb(brightness_slider, brightness_released_cb, LV_EVENT_RELEASED, NULL);

	// How long the panel waits before it goes dark. Straight under the
	// brightness: both are about the panel, and the one that switches it off is
	// the first thing looked for after the one that sets how bright it is.
	settingsrow_slider(container, "power_screen_off", SCREEN_OFF_COUNT, &screen_off_value, &screen_off_slider,
					   screen_off_changed_cb);
	lv_slider_set_value(screen_off_slider, screen_off_index(), LV_ANIM_OFF);
	settingsrow_set_name(screen_off_value, SCREEN_OFF[screen_off_index()].label);

	// Double-tap to wake: the touch controller's gesture mode. With the
	// screen off, two taps light it back up -- the way the stock player's
	// option works, through the same sysfs switch.
	// Not on the R1, whose touch controller sleeps with the panel.
	if (power_double_tap_wake_supported()) {
		settingsrow_toggle(container, "settings_double_tap_to_wake", &doubletap_switch, doubletap_toggle_cb);
		if (config_get_int("screen", "double_tap_wake", 0)) {
			lv_obj_add_state(doubletap_switch, LV_STATE_CHECKED);
		}
	}

	// The screensaver: a picture, the track and the time over everything else
	// the moment the panel lights back up. A swipe up puts it away. The pills
	// say where the picture comes from -- the record being played, or the
	// card's own Screensaver folder.
	settingsrow_toggle_pills(container, "screensaver", screensaver_toggle_cb, &screensaver_switch,
							 &screensaver_pills);
	screensaver_album_pill =
		settingsrow_pill(screensaver_pills, "queue_now_playing", SCREENSAVER_SOURCE_ALBUM, screensaver_source_cb);
	screensaver_images_pill =
		settingsrow_pill(screensaver_pills, "screensaver_source_images", SCREENSAVER_SOURCE_IMAGES, screensaver_source_cb);
	screensaver_refresh();

	// Upside down, for holding the player the other way up.
	settingsrow_toggle(container, "settings_rotate_screen", &rotate_switch, rotate_toggle_cb);
	if (config_get_int("screen", "rotate_180", 0)) {
		lv_obj_add_state(rotate_switch, LV_STATE_CHECKED);
	}

	lv_obj_add_event_cb(screensettings_screen, screensettings_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	switcher_attach_back_gesture(screensettings_screen);
	// The pills carry hand-set colours, so a theme change has to repaint them.
	theme_register_refresh(screensaver_refresh);
}

// The developer options row is kept in a global because it appears and
// disappears: it is always in the list, but only visible once unlocked.
static lv_obj_t *devoptions_row;

void settings_refresh_devoptions(void) {
	if (!devoptions_row) {
		return;
	}
	if (systempage_devoptions_unlocked()) {
		lv_obj_set_hidden(devoptions_row, false);
	} else {
		lv_obj_set_hidden(devoptions_row, true);
	}
}

// ---------------------------------------------------------------------------
// More: the things that fit nowhere else
//
// The in-line remote keys and the remapping of the three side buttons: both
// touched rarely enough not to earn a row on the main settings page.
// ---------------------------------------------------------------------------

// Keyboard type, QWERTY or T9, as pills (the same shape used for the clock
// position). The setting applies to every keyboard in the player and takes
// effect immediately via keyboard_refresh_type().
static lv_obj_t *kbtype_buttons[2]; // 0 = QWERTY, 1 = T9

static void refresh_kbtype_buttons(void) {
	int active = config_get_int("other", "keyboard_t9", 0) != 0 ? 1 : 0;
	for (int i = 0; i < 2; i++) {
		if (!kbtype_buttons[i]) {
			continue;
		}
		settingsrow_pill_active(kbtype_buttons[i], i == active);
	}
}

static void kbtype_pick_cb(lv_event_t *e) {
	int t9 = (int)(intptr_t)lv_event_get_user_data(e);
	config_set_int("other", "keyboard_t9", t9);
	config_save();
	keyboard_refresh_type();
	refresh_kbtype_buttons();
}

// Screenshots, on the keys shown under the switch.
static lv_obj_t *screenshot_switch;

// Volume steps: how far one press of a volume key moves the volume, from
// VOLUME_STEP_MIN to VOLUME_STEP_MAX percent. Position 0 of the slider is the
// smallest step.
static lv_obj_t *volume_step_slider;
static lv_obj_t *volume_step_value;

static int volume_step_setting(void) {
	int step = (int)config_get_int("other", "volume_step", VOLUME_STEP_MIN);
	if (step < VOLUME_STEP_MIN) {
		return VOLUME_STEP_MIN;
	}
	return step > VOLUME_STEP_MAX ? VOLUME_STEP_MAX : step;
}

static void volume_step_changed_cb(lv_event_t *e) {
	(void)e;
	int step = VOLUME_STEP_MIN + (int)lv_slider_get_value(volume_step_slider);
	if (step == volume_step_setting()) {
		return;
	}
	config_set_int("other", "volume_step", step);
	config_save();
	input_set_volume_step(step);
	lv_label_set_text_fmt(volume_step_value, "%d", step);
}

static void screenshot_toggled_cb(lv_event_t *e) {
	(void)e;
	screenshot_set_enabled(lv_obj_has_state(screenshot_switch, LV_STATE_CHECKED));
}

static void build_screenshot_card(lv_obj_t *container);

static void build_other_page(gui_config_t *cfg) {
	othersettings_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(othersettings_screen, cfg, "settings_keys");

	settingsrow_toggle(container, "settings_in_line_remote", &headset_switch, headset_toggled_cb);
	if (headset_controls_enabled()) {
		lv_obj_add_state(headset_switch, LV_STATE_CHECKED);
	}

	settingsrow_add(container, "remap_buttons", NULL, switch_screen_cb, remap_screen);

	settingsrow_slider(container, "settings_volume_steps", VOLUME_STEP_MAX - VOLUME_STEP_MIN + 1, &volume_step_value,
					   &volume_step_slider, volume_step_changed_cb);
	int step = volume_step_setting();
	lv_slider_set_value(volume_step_slider, step - VOLUME_STEP_MIN, LV_ANIM_OFF);
	lv_label_set_text_fmt(volume_step_value, "%d", step);
	input_set_volume_step(step);

	// Screenshots: the option carries the key combination as a fixed subtitle.
	// Without it the switch would enable something without saying how to use it.
	build_screenshot_card(container);

	switcher_attach_back_gesture(othersettings_screen);
}

static void build_keyboard_page(gui_config_t *cfg) {
	keyboard_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(keyboard_screen, cfg, "settings_keyboard");

	// Which alphabets the keyboard can be laid out in, above the shape of the
	// keys: the letters matter more than whether they come ten to a row or
	// three to a key.
	settingsrow_add(container, "keyboard_layout", NULL, switch_screen_cb, kblayoutpage_screen);

	lv_obj_t *kb_pills;
	settingsrow_pills(container, "settings_keyboard_type", &kb_pills);
	kbtype_buttons[0] = settingsrow_pill_text(kb_pills, "QWERTY", 0, kbtype_pick_cb);
	kbtype_buttons[1] = settingsrow_pill_text(kb_pills, "T9", 1, kbtype_pick_cb);
	refresh_kbtype_buttons();
	theme_register_refresh(refresh_kbtype_buttons);

	switcher_attach_back_gesture(keyboard_screen);
}

static void build_screenshot_card(lv_obj_t *container) {
	lv_obj_t *shot_card = settingsrow_toggle(container, "devoptions_enable_screenshots", &screenshot_switch, screenshot_toggled_cb);
	settingsrow_line(shot_card, "devoptions_screenshot_keys");

	if (screenshot_enabled()) {
		lv_obj_add_state(screenshot_switch, LV_STATE_CHECKED);
	}
}

// ---------------------------------------------------------------------------
// The page: "settings", and under it the words system and music
//
// Each word keeps a screen of its own, which the rest of the player opens,
// refreshes and guards by name. Going from one to the other swaps them under
// the same heading, and leaves the way back as it was.
// ---------------------------------------------------------------------------

enum { WORD_SYSTEM, WORD_MUSIC, WORD_COUNT };
static const char *const word_tags[WORD_COUNT] = {"system", "music"};
static pivothead_t heads[WORD_COUNT];
static lv_obj_t *bodies[WORD_COUNT];

static lv_obj_t *word_screen(int word) { return word == WORD_MUSIC ? musicsettings_screen : settings_screen; }
static int word_shown(void) { return lv_screen_active() == musicsettings_screen ? WORD_MUSIC : WORD_SYSTEM; }

static void show_word(int to) {
	int from = word_shown();
	if (to == from) {
		return;
	}
	switch_screen_beside(word_screen(to));
	pivothead_light(&heads[to], word_tags, from, false); // the strip as it was,
	pivothead_light(&heads[to], word_tags, to, true);	  // to move on from there
	pivothead_slide(bodies[to], (to > from ? 1 : -1) * lv_obj_get_width(bodies[to]) / 3);
}

static bool turn(int step, bool now) {
	int to = word_shown() + step;
	bool there = to >= 0 && to < WORD_COUNT;
	if (there && now) {
		show_word(to);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	show_word((int)(intptr_t)lv_event_get_user_data(e));
}

static void words_loaded_cb(lv_event_t *e) {
	int word = (int)(intptr_t)lv_event_get_user_data(e);
	pivothead_set_heading(&heads[word], "settings");
	pivothead_light(&heads[word], word_tags, word, false);
}

lv_obj_t *settings_body(gui_config_t *cfg, bool music) {
	int word = music ? WORD_MUSIC : WORD_SYSTEM;
	lv_obj_t *screen = word_screen(word);
	lv_obj_set_scrollable(screen, false); // or a page swiped right takes its heading along
	pivothead_build(&heads[word], screen, cfg, "settings", cfg->screen_width - cfg->padding);
	for (int i = 0; i < WORD_COUNT; i++) {
		pivothead_add_word(&heads[word], word_clicked_cb, (void *)(intptr_t)i);
	}
	bodies[word] = settingsrow_body(screen, cfg, settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT);
	pivothead_swipe(bodies[word], turn);
	lv_obj_add_event_cb(screen, words_loaded_cb, LV_EVENT_SCREEN_LOADED, (void *)(intptr_t)word);
	lv_obj_add_event_cb(screen, words_loaded_cb, LV_EVENT_REFRESH, (void *)(intptr_t)word);
	return bodies[word];
}

// The line under each name on the system word: what is in there, or how it is
// set. Written on every visit, from words the pages themselves use.
static struct {
	lv_obj_t *appearance, *screen, *language, *keys, *control, *keyboard, *clock, *power, *system;
} lines;

static void name_two(lv_obj_t *line, const char *first, const char *second) {
	char text[256], lower[256];
	snprintf(text, sizeof(text), "%s, %s", tr(first), tr(second));
	metro_lower(text, lower, sizeof(lower));
	lv_label_set_text(line, lower);
}

static void settings_loaded_cb(lv_event_t *e) {
	(void)e;
	char text[256], lower[256];
	name_two(lines.appearance, "appearance_accent_colour", "appearance_text_size");
	screensettings_loaded_cb(NULL); // reads the brightness the panel has now
	snprintf(text, sizeof(text), "%s %s, %s %s", tr("brightness"), lv_label_get_text(brightness_value),
			 tr("power_screen_off"), tr(SCREEN_OFF[screen_off_index()].label));
	metro_lower(text, lower, sizeof(lower));
	lv_label_set_text(lines.screen, lower);
	lang_display_name(lang_current(), text, sizeof(text));
	lv_label_set_text(lines.language, text);
	name_two(lines.keys, "remap_buttons", "settings_volume_steps");
	snprintf(text, sizeof(text), "%s %d/%d", tr("in_use"), quickpanel_in_use_count(), QP_SLOT_COUNT);
	metro_lower(text, lower, sizeof(lower));
	lv_label_set_text(lines.control, lower);
	lv_label_set_text(lines.keyboard, config_get_int("other", "keyboard_t9", 0) ? "T9" : "QWERTY");
	name_two(lines.clock, "timeset_time_zone", "timeset_24_hour_clock");
	name_two(lines.power, "power_standby_mem", "power_auto_power_off");
	name_two(lines.system, "system_about", "system_update_firmware");
}

void settings_init(gui_config_t *cfg) {
	lv_obj_t *container = settings_body(cfg, false);

	build_screen_page(cfg);
	build_other_page(cfg);
	build_keyboard_page(cfg);

	settingsrow_add(container, "appearance", &lines.appearance, switch_screen_cb, appearance_screen);
	settingsrow_add(container, "settings_screen", &lines.screen, switch_screen_cb, screensettings_screen);
	language_bind_menu_row(
		settingsrow_add(container, "language", &lines.language, switch_screen_cb, language_screen));
	settingsrow_add(container, "settings_keys", &lines.keys, switch_screen_cb, othersettings_screen);
	settingsrow_add(container, "control_centre", &lines.control, switch_screen_cb, ccsettings_screen);
	settingsrow_add(container, "settings_keyboard", &lines.keyboard, switch_screen_cb, keyboard_screen);
	settingsrow_add(container, "date_and_time", &lines.clock, clock_clicked_cb, NULL);
	settingsrow_add(container, "power", &lines.power, switch_screen_cb, powersettings_screen);
	settingsrow_add(container, "system", &lines.system, switch_screen_cb, systempage_screen);
	lv_obj_add_event_cb(settings_screen, settings_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(settings_screen, settings_loaded_cb, LV_EVENT_REFRESH, NULL);

	// Hidden until the build number in System > Info is tapped five times.
	// Built regardless, so unlocking is a visibility change rather than a
	// rebuild of the page.
	devoptions_row = settingsrow_add(container, "developer_options", NULL, switch_screen_cb, devoptions_screen);
	settings_refresh_devoptions();
}
