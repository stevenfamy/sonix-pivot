#include "dacpage.h"

#include <limits.h>
#include <stdio.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/pagetimer.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/audio/usbdac.h"
#include "src/system/core/lang.h"

// The heading, the rates one under the other with the one in use large in its
// place among them, a line that says what is going on, and two round buttons.
// The rates only show: the computer picks one.

#define COLUMN_TOP 158
#define RATE_PITCH 41
#define RATE_BASELINE 32 // in its 41 pixels
#define LIT_PITCH 112	 // the large one
#define LIT_BASELINE 94
#define UNIT_GAP 14

#define RING 60
#define RING_WIDTH 4
#define FOOT 44 // under the buttons
#define WORD_GAP 12
#define CHARGE_WORD_WIDTH 180
#define STATUS_GAP 14 // over the buttons

lv_obj_t *dacpage_screen;

// What usbdac.c offers the computer. A computer may send another.
static const int RATES[] = {32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000};
#define RATE_COUNT ((int)(sizeof(RATES) / sizeof(RATES[0])))
#define DSD INT_MAX // stands after the last

static pivothead_t head;
static lv_obj_t *rates[RATE_COUNT];
static lv_obj_t *lit_number, *lit_unit;
static lv_obj_t *status_label;
static lv_obj_t *power_btn, *power_word;
static lv_obj_t *charge_btn, *charge_word;
static unsigned last_serial;

static void rate_text(int rate, char *text, size_t size) {
	if (rate % 1000 == 0) {
		snprintf(text, size, "%d", rate / 1000);
	} else {
		snprintf(text, size, "%.1f", rate / 1000.0);
	}
}

static void put_on_line(lv_obj_t *label, int baseline) {
	const lv_font_t *font = lv_obj_get_style_text_font(label, 0);
	lv_obj_set_y(label, baseline - (lv_font_get_line_height(font) - font->base_line));
}

// Lays the column out around `lit`: a rate, DSD, or 0 for none.
static void show_column(int lit) {
	int y = COLUMN_TOP;
	bool placed = lit == 0;
	for (int i = 0; i <= RATE_COUNT; i++) {
		if (!placed && (i == RATE_COUNT || lit <= RATES[i])) {
			placed = true;
			put_on_line(lit_number, y + LIT_BASELINE);
			put_on_line(lit_unit, y + LIT_BASELINE);
			y += LIT_PITCH;
		}
		if (i == RATE_COUNT) {
			break;
		}
		lv_obj_set_hidden(rates[i], RATES[i] == lit);
		if (RATES[i] != lit) {
			put_on_line(rates[i], y + RATE_BASELINE);
			y += RATE_PITCH;
		}
	}
	lv_obj_set_hidden(lit_number, lit == 0);
	lv_obj_set_hidden(lit_unit, lit == 0);
}

static void show_rate(const usbdac_state_t *st) {
	// One that is refused is not in use.
	int lit = !st->streaming || st->error[0] ? 0 : st->dsd ? DSD : st->sample_rate;
	static int shown = -1, shown_dsd;
	int dsd_rate = lit == DSD ? st->sample_rate : 0;
	if (lit == shown && dsd_rate == shown_dsd) {
		return;
	}
	shown = lit;
	shown_dsd = dsd_rate;

	if (lit) {
		// Sample rate only: the driver always delivers 32-bit words whatever
		// the computer sends, so a bit depth here would always read 32.
		char text[32];
		if (lit == DSD) {
			lv_label_set_text(lit_number, "DSD");
			lv_label_set_text_fmt(lit_unit, "%d Hz", dsd_rate);
		} else {
			rate_text(lit, text, sizeof(text));
			lv_label_set_text(lit_number, text);
			lv_label_set_text(lit_unit, "kHz");
		}
		lv_obj_set_style_text_font(lit_unit, lit == DSD ? fonts_metro_row() : fonts_metro_heading_least(), 0);
		lv_obj_update_layout(lit_number);
		lv_obj_set_x(lit_unit, lv_obj_get_x(lit_number) + lv_obj_get_width(lit_number) + UNIT_GAP);
	}
	show_column(lit);
}

static bool mode_is_on(const usbdac_state_t *st) { return st->active || st->starting; }

static void refresh(void) {
	usbdac_state_t st;
	last_serial = usbdac_serial();
	usbdac_get_state(&st);

	show_rate(&st);

	const char *status = st.error[0]	 ? st.error
						 : st.starting	 ? tr("dac_turning_on_2")
						 : !st.active	 ? tr("dac_note")
						 : !st.streaming ? tr("dac_waiting")
										 : tr("dac_playing");
	lv_label_set_text(status_label, status);
	lv_obj_set_style_text_color(status_label, st.error[0] ? lv_color_make(224, 27, 36) : theme()->text_secondary, 0);

	// The button follows the mode rather than the finger: a start that failed
	// must not leave it lit.
	bool on = mode_is_on(&st);
	dialog_block_accent(power_btn, on);
	settingsrow_set_name(power_word, on ? "on" : "peq_off");

	// Dimmed while the mode is off, but not disabled: a disabled LVGL object
	// gets no presses, and this one explains itself. The bolt and the bolt
	// struck through differ by one thin line, so it is said in words as well.
	bool charging = usbdac_charging_enabled();
	lv_image_set_src(lv_obj_get_child(charge_btn, 0), charging ? &icon_zap : &icon_zap_off);
	settingsrow_set_name(charge_word, charging ? "dac_usb_charging_on" : "dac_usb_charging_off");
	lv_obj_set_style_opa(charge_btn, on ? LV_OPA_COVER : LV_OPA_40, 0);
	lv_obj_set_style_opa(charge_word, on ? LV_OPA_COVER : LV_OPA_40, 0);
}

static void poll_cb(lv_timer_t *timer) {
	(void)timer;
	if (usbdac_serial() != last_serial) {
		refresh();
	}
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "dac"); // in the language of now
	refresh();
}

static void power_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged()) {
		return;
	}
	usbdac_state_t st;
	usbdac_get_state(&st);
	if (mode_is_on(&st)) {
		usbdac_stop();
	} else {
		usbdac_start(); // a failure lands in the state, and refresh() shows it
	}
	refresh();
}

static void charge_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged()) {
		return;
	}
	usbdac_state_t st;
	usbdac_get_state(&st);
	if (!mode_is_on(&st)) {
		gui_notify_popup("dac_turn_dac_mode_on_first");
		return;
	}
	// The choice is written to the config, so a player set never to charge in
	// DAC mode stays that way across reboots.
	usbdac_set_charging(!usbdac_charging_enabled());
	refresh();
}

static void really_leave(void *user) {
	(void)user;
	usbdac_stop();
	back_btn_cb(NULL);
}

// The heading and the swipe both come through here. Returning true means
// "handled, stay put": DAC mode is not something to wander out of by accident
// with a computer streaming through the cable. Once it is off the guard steps
// aside and back works as it does anywhere else.
static bool back_guard(void) {
	if (!usbdac_is_active()) {
		// Still being turned on, it is called off: it must not come up behind
		// another page, where nothing says why the keys are dead.
		usbdac_stop();
		return false;
	}
	confirm_show("dac_leave_dac_mode", "dac_leave_confirm_note", "leave", really_leave, NULL);
	return true;
}

static lv_obj_t *add_label(const lv_font_t *font, lv_style_t *ink) {
	lv_obj_t *label = lv_label_create(dacpage_screen);
	lv_obj_add_style(label, ink, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_label_set_text(label, "");
	return label;
}

// A round button at the foot of the page and the word beside it.
static lv_obj_t *add_ring(bool right, const lv_image_dsc_t *icon, lv_event_cb_t clicked, lv_obj_t **word_out) {
	lv_align_t corner = right ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_LEFT;
	int side = right ? -1 : 1;

	lv_obj_t *ring = lv_btn_create(dacpage_screen);
	lv_obj_remove_style_all(ring);
	lv_obj_set_size(ring, RING, RING);
	lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(ring, RING_WIDTH, 0);
	lv_obj_set_style_border_color(ring, theme()->text_primary, 0);
	lv_obj_set_ext_click_area(ring, WORD_GAP);
	lv_obj_align(ring, corner, side * SETTINGSROW_LEFT, -FOOT);
	lv_obj_add_event_cb(ring, clicked, LV_EVENT_CLICKED, NULL);

	lv_obj_t *image = lv_image_create(ring);
	lv_image_set_src(image, icon);
	lv_obj_add_style(image, &theme_style_icon, 0);
	lv_obj_center(image);

	*word_out = add_label(fonts_metro(false), &theme_style_text_dim);
	// Its middle level with the button's, however many lines it takes.
	lv_obj_align(*word_out, corner, side * (SETTINGSROW_LEFT + RING + WORD_GAP), -(FOOT + RING / 2));
	lv_obj_set_style_translate_y(*word_out, lv_pct(50), 0);
	return ring;
}

void dacpage_init(gui_config_t *cfg) {
	lv_obj_add_style(dacpage_screen, &theme_style_screen, 0);
	lv_obj_set_scrollable(dacpage_screen, false);
	pivothead_build(&head, dacpage_screen, cfg, "dac", cfg->screen_width - cfg->padding);
	lv_obj_set_clickable(head.strip, false); // no words in it: a swipe back may start there too
	switcher_attach_back_gesture(dacpage_screen);

	for (int i = 0; i < RATE_COUNT; i++) {
		char text[16];
		rate_text(RATES[i], text, sizeof(text));
		rates[i] = add_label(fonts_metro_row(), &theme_style_text_dim);
		lv_obj_set_style_text_color(rates[i], PIVOTHEAD_QUIET, 0);
		lv_label_set_text(rates[i], text);
		lv_obj_set_x(rates[i], SETTINGSROW_LEFT);
	}
	lit_number = add_label(fonts_metro_clock(), &theme_style_accent_text);
	lv_obj_set_x(lit_number, SETTINGSROW_LEFT - 5); // the large figures stand off their edge
	lit_unit = add_label(fonts_metro_row(), &theme_style_accent_text);

	power_btn = add_ring(false, &icon_power_off, power_cb, &power_word);
	lv_image_set_scale(lv_obj_get_child(power_btn, 0), LV_SCALE_NONE / 2); // it is drawn for the power menu
	charge_btn = add_ring(true, &icon_zap, charge_cb, &charge_word);
	lv_label_set_long_mode(charge_word, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(charge_word, CHARGE_WORD_WIDTH);
	lv_obj_set_style_text_align(charge_word, LV_TEXT_ALIGN_RIGHT, 0);

	// Grows upwards, into the room the column leaves while nothing is lit.
	status_label = add_label(fonts_metro_line(), &theme_style_text_dim);
	lv_label_set_long_mode(status_label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(status_label, cfg->screen_width - 2 * SETTINGSROW_LEFT);
	lv_obj_align(status_label, LV_ALIGN_BOTTOM_LEFT, SETTINGSROW_LEFT, -(FOOT + RING + STATUS_GAP));

	lv_obj_add_event_cb(dacpage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	switcher_set_back_guard(dacpage_screen, back_guard);
	switcher_set_back_guard_peek(dacpage_screen, usbdac_is_active);

	pagetimer_bind(lv_timer_create(poll_cb, 500, NULL), dacpage_screen, NULL);
}
