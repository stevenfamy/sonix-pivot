#include "powermenu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reboot.h>
#include <unistd.h>

#include "lvgl/lvgl.h"

#include "src/gui/shell/gui.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/theme.h"
#include "src/system/device/clock.h"
#include "src/system/playback/device_state.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/device/system.h"
#include "src/gui/streaming/streamart.h"
#include "src/system/streaming/podcastcache.h"
#include "src/system/remote/dlna.h"
#include "src/system/streaming/radio.h"

// ---------------------------------------------------------------------------
// The power menu: three large words on black, and one tap on a word does it. A
// tap beside them is a "cancel".
// ---------------------------------------------------------------------------

#define WORD_LEFT 40
#define WORD_ROW_HEIGHT 120 // the whole width of the screen takes the tap
#define WORD_TAIL 8			// a "g" reaches below its line
#define CLOSE_MS 10000		// a menu opened in a pocket is not left waiting for a touch

static lv_obj_t *panel;
static lv_timer_t *close_timer;

static const char *const WORDS[] = {"powermenu_power_off", "powermenu_restart", "cancel"};
#define WORD_COUNT ((int)(sizeof(WORDS) / sizeof(WORDS[0])))
static lv_obj_t *words[WORD_COUNT];

bool powermenu_is_open(void) { return panel && !lv_obj_is_hidden(panel); }

// ---------------------------------------------------------------------------
// opening and closing
// ---------------------------------------------------------------------------

static bool words_fit(const lv_font_t *font) {
	for (int i = 0; i < WORD_COUNT; i++) {
		lv_point_t size;
		lv_text_get_size(&size, lv_label_get_text(words[i]), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x > lv_obj_get_style_width(words[i], 0)) {
			return false;
		}
	}
	return true;
}

// From their tags every time the menu opens, so they are in the language of
// now, and all in one size: the larger of Home's two, unless one is too long.
// ponytail: two sizes; a word too wide even at the smaller one is clipped.
static void set_words(void) {
	for (int i = 0; i < WORD_COUNT; i++) {
		settingsrow_set_name(words[i], WORDS[i]);
	}
	const lv_font_t *font = words_fit(fonts_metro(true)) ? fonts_metro(true) : fonts_metro_fit();
	for (int i = 0; i < WORD_COUNT; i++) {
		lv_obj_set_style_text_font(words[i], font, 0);
	}
}

void powermenu_show(void) {
	if (!panel) {
		return;
	}

	set_words();
	lv_obj_set_hidden(panel, false);
	lv_obj_move_foreground(panel);

	// A finger already on the screen as the menu opens is not an answer to it:
	// that touch is dropped up to its release.
	for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
		if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
			lv_indev_wait_release(indev);
		}
	}

	power_hold_screen_on(true);
	lv_timer_reset(close_timer);
	lv_timer_resume(close_timer);
}

static void hide(void) {
	lv_timer_pause(close_timer);
	lv_obj_set_hidden(panel, true);
	power_hold_screen_on(false);
	power_notify_activity();
}

static void close_timer_cb(lv_timer_t *timer) {
	(void)timer;
	hide();
}

static void async_show_cb(void *unused) {
	(void)unused;
	powermenu_show();
}

void powermenu_request_show(void) { gui_post(async_show_cb, NULL); }

// Both actions flush first: the settings file and the thumbnail cache are
// written lazily, and a DAP that loses them on every shutdown would be worse
// than one that takes an extra moment to stop.
static void do_power_off(void) {
	printf("power: shutting down\n");
	power_shutdown();
}

static void do_reboot(void) {
	printf("power: rebooting\n");
	device_state_remember_flush();
	clock_shutdown();
	radio_store_close();
	streamart_clear();
	podcastcache_clear_on_exit();
	dlna_clear_on_exit();
	power_screen_off(); // same instant-feedback trick as the shutdown
	storage_release_for_shutdown();
	sync();

	// Through init, the same way down as power_shutdown(). `reboot(RB_AUTOBOOT)`
	// restarts the machine from inside this process: init's shutdown hooks never
	// run, so the daemons are not stopped and nothing is remounted read-only or
	// unmounted, apart from the card, which is released above either way.
	//
	// The syscall stays as the last resort, on the same eight-second guard, for
	// a firmware whose init never gets there.
	int rc = system("reboot");
	(void)rc;
	sleep(8);
	reboot(RB_AUTOBOOT);
	execl("/bin/sh", "sh", "-c", "reboot", (char *)NULL);
}

static void cancel_cb(lv_event_t *e) {
	(void)e;
	hide();
}

// The way down takes seconds and closes the databases and the card as it goes:
// it is started once.
static void action_cb(lv_event_t *e) {
	static bool started;
	if (started) {
		return;
	}
	started = true;
	void (*action)(void) = lv_event_get_user_data(e);
	action();
}

static void add_word(int index, int y, lv_style_t *style, lv_event_cb_t cb, void *user_data) {
	lv_obj_t *row = lv_obj_create(panel);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row, lv_pct(100), WORD_ROW_HEIGHT);
	lv_obj_set_pos(row, 0, y);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_style_opa(row, LV_OPA_50, LV_STATE_PRESSED);
	lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, user_data);

	lv_obj_t *word = lv_label_create(row);
	lv_label_set_long_mode(word, LV_LABEL_LONG_CLIP);
	lv_obj_set_width(word, lv_obj_get_style_width(panel, 0) - 2 * WORD_LEFT);
	lv_obj_set_style_pad_bottom(word, WORD_TAIL, 0);
	lv_obj_add_style(word, style, 0);
	lv_obj_align(word, LV_ALIGN_LEFT_MID, WORD_LEFT, 0);
	words[index] = word;
}

void powermenu_init(gui_config_t *cfg) {
	panel = lv_obj_create(lv_layer_top());
	lv_obj_remove_style_all(panel);
	lv_obj_set_size(panel, cfg->screen_width, cfg->screen_height);
	// Opaque: words this thin do not read over a page.
	lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(panel, false);
	lv_obj_set_hidden(panel, true);
	lv_obj_add_event_cb(panel, cancel_cb, LV_EVENT_CLICKED, NULL);
	close_timer = lv_timer_create(close_timer_cb, CLOSE_MS, NULL);
	lv_timer_pause(close_timer);

	int y = (cfg->screen_height - WORD_COUNT * WORD_ROW_HEIGHT) / 2;
	add_word(0, y, &theme_style_text, action_cb, (void *)do_power_off);
	add_word(1, y + WORD_ROW_HEIGHT, &theme_style_text, action_cb, (void *)do_reboot);
	add_word(2, y + 2 * WORD_ROW_HEIGHT, &theme_style_text_dim, cancel_cb, NULL);
	// The red of the other warnings, a little lighter: these strokes are thin.
	lv_obj_set_style_text_color(words[0], lv_color_make(240, 60, 60), 0);
}
