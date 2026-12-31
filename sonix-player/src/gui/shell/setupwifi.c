#include "setupwifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/settings/timeset.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/setuppage.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/gui/wireless/wireless.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/net/wifi.h"

#define POLL_MS 500
// A list left alone is scanned again this often, so a network switched on
// while the page is up appears without a button to ask for it.
#define RESCAN_MS 10000
#define PASSWORD_KEYBOARD_H 316

static lv_obj_t *panel;
static lv_obj_t *heading;
static lv_obj_t *status_label;
static lv_obj_t *list;
static lv_timer_t *poll_timer;

static lv_obj_t *pw_panel;
static lv_obj_t *pw_title;
static lv_obj_t *pw_field;
static keyboard_t *pw_keyboard;

static bool radio_was_on;	  // the switch before the page turned it on
static bool joining;		  // a connect asked for from here is under way
static uint32_t drawn_serial; // the network list the rows show
static uint32_t last_scan;	  // lv_tick of the last scan asked for
static bool joining_saved;	  // with the passphrase it knew
static char pending_ssid[WIFI_SSID_MAX];

// What a row's network needs, kept as its user data.
enum { ROW_OPEN, ROW_ASK, ROW_SAVED };

static const lv_image_dsc_t *glyph_for_bars(int bars) {
	switch (bars) {
	case 3:
		return &icon_wifi_max;
	case 2:
		return &icon_wifi_high;
	case 1:
		return &icon_wifi_low;
	default:
		return &icon_wifi_zero;
	}
}

static void status_set(const char *text) {
	lv_label_set_text(status_label, text ? text : "");
	lv_obj_set_hidden(status_label, !text);
}

// On to the date and time, the page put away. A radio that was off before the
// page is turned off again when no network was joined.
static void finish(bool joined) {
	if (poll_timer) {
		lv_timer_delete(poll_timer);
		poll_timer = NULL;
	}
	keyboard_set_visible(pw_keyboard, false);
	lv_obj_set_hidden(pw_panel, true);
	lv_obj_set_hidden(panel, true);
	if (!joined && !radio_was_on) {
		wifi_set_enabled(false);
	}
	// The next page holds the screen on itself, from before this one lets go:
	// the panel must not blank between the two.
	timeset_show_first_boot();
	power_hold_screen_on(false);
}

static void skip_cb(lv_event_t *e) {
	(void)e;
	finish(false);
}

// ---------------------------------------------------------------------------
// The passphrase
// ---------------------------------------------------------------------------

static void pw_close(void) {
	keyboard_set_visible(pw_keyboard, false);
	lv_obj_set_hidden(pw_panel, true);
}

static void pw_back_cb(lv_event_t *e) {
	(void)e;
	pw_close();
}

static void join(const char *ssid, const char *psk) {
	if (ssid != pending_ssid) {
		snprintf(pending_ssid, sizeof(pending_ssid), "%s", ssid);
	}
	wifi_connect(ssid, psk);
	joining = true;
	char text[160];
	snprintf(text, sizeof(text), tr("setupwifi_connecting"), ssid);
	status_set(text);
}

static void pw_accept_cb(lv_event_t *e) {
	(void)e;
	const char *psk = lv_textarea_get_text(pw_field);
	if (!psk || !psk[0]) {
		return;
	}
	pw_close();
	joining_saved = false;
	join(pending_ssid, psk);
}

static void ask_password(const char *ssid) {
	if (ssid != pending_ssid) {
		snprintf(pending_ssid, sizeof(pending_ssid), "%s", ssid);
	}
	lv_label_set_text(pw_title, pending_ssid);
	lv_obj_send_event(pw_title, LV_EVENT_REFRESH, NULL); // the largest size that fits
	lv_textarea_set_text(pw_field, "");
	keyboard_reset(pw_keyboard);
	keyboard_set_visible(pw_keyboard, true);
	lv_obj_set_hidden(pw_panel, false);
	lv_obj_move_foreground(pw_panel);
}

// ---------------------------------------------------------------------------
// The networks
// ---------------------------------------------------------------------------

static void row_free_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); }

static void row_clicked_cb(lv_event_t *e) {
	const char *ssid = lv_event_get_user_data(e);
	lv_obj_t *row = lv_event_get_current_target(e);
	if (!ssid || !ssid[0] || joining) {
		return;
	}
	uintptr_t needs = (uintptr_t)lv_obj_get_user_data(row);
	if (needs == ROW_ASK) {
		ask_password(ssid);
	} else {
		joining_saved = needs == ROW_SAVED;
		join(ssid, NULL);
	}
}

static void add_row(const wifi_network_t *net) {
	char *ssid = strdup(net->ssid);
	if (!ssid) {
		return;
	}

	lv_obj_t *row = lv_btn_create(list);
	settingsrow_plain(row);
	// A passphrase to ask for: secured and not already known.
	lv_obj_set_user_data(row, (void *)(uintptr_t)(!net->secured ? ROW_OPEN : net->saved ? ROW_SAVED : ROW_ASK));
	lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_CLICKED, ssid);
	lv_obj_add_event_cb(row, row_free_cb, LV_EVENT_DELETE, ssid);

	const char *state = net->saved ? "wifi_saved" : (net->secured ? "wifi_secured" : "wifi_open");
	wireless_row_text(row, net->ssid, tr(state), false);

	lv_obj_t *icon = lv_image_create(row);
	lv_image_set_src(icon, glyph_for_bars(net->bars));
	lv_obj_add_style(icon, &theme_style_icon, 0);
}

static void rebuild_list(void) {
	int32_t scrolled = lv_obj_get_scroll_y(list);
	lv_obj_clean(list);
	wifi_network_t networks[WIFI_MAX_NETWORKS];
	int count = wifi_get_networks(networks, WIFI_MAX_NETWORKS);
	int shown = 0;
	for (int i = 0; i < count; i++) {
		// Only what is on the air: a saved network out of range cannot be
		// joined from here.
		if (networks[i].ssid[0] && networks[i].signal) {
			add_row(&networks[i]);
			shown++;
		}
	}
	// Back to where it was read, or to the end of a list now shorter.
	lv_obj_update_layout(list);
	lv_obj_scroll_by_bounded(list, 0, lv_obj_get_scroll_y(list) - scrolled, LV_ANIM_OFF);
	if (!joining) {
		status_set(shown ? NULL : tr(wifi_scan_running() ? "wifi_searching_again" : "wifi_no_networks_found"));
	}
}

static void poll_cb(lv_timer_t *t) {
	(void)t;

	wifi_status_t status;
	wifi_get_status(&status);

	char ssid[WIFI_SSID_MAX] = "";
	wifi_op_t op = wifi_take_op_result(ssid, sizeof(ssid));
	if (op == WIFI_OP_OK || (status.state == WIFI_STATE_CONNECTED && !joining)) {
		// Joined, from here or by the radio itself to a network it knew. The
		// toast comes after the next page, so it is drawn over it.
		finish(true);
		toast_success(ssid[0] ? ssid : status.ssid);
		return;
	}
	if (op == WIFI_OP_FAILED) {
		joining = false;
		bool wrong_key = wifi_last_failure() == WIFI_FAIL_WRONG_KEY;
		const char *why = wrong_key ? "wifi_incorrect_password" : "wifi_connection_failed";
		status_set(tr(why));
		// The passphrase a saved network knew may be an old one: nothing says so
		// when it fails, and there is no other page to give it a new one yet.
		if ((wrong_key || joining_saved) && pending_ssid[0]) {
			ask_password(pending_ssid);
		}
		// After the passphrase panel, so the toast is drawn over it.
		toast_error(why);
		return;
	}

	if (!wifi_get_enabled() || wifi_busy()) {
		status_set(tr("turning_on"));
		return;
	}

	uint32_t now = lv_tick_get();
	if (!joining && !wifi_scan_running() && (last_scan == 0 || now - last_scan >= RESCAN_MS)) {
		last_scan = now ? now : 1;
		wifi_scan_start();
	}

	uint32_t serial = wifi_networks_serial();
	// Never under a finger, which would lose its row or its scroll.
	if (serial != drawn_serial && lv_display_get_inactive_time(NULL) >= POLL_MS && !lv_obj_is_scrolling(list)) {
		drawn_serial = serial;
		rebuild_list();
	}
}

// On two lines the second starts with the last word: left to itself the label
// also breaks after the hyphen of "wi-fi".
static void write_heading(void) {
	settingsrow_set_name(heading, "setupwifi_title");
	lv_obj_update_layout(heading);
	char *space = strrchr(lv_label_get_text(heading), ' ');
	if (space && lv_obj_get_height(heading) > lv_font_get_line_height(fonts_metro_fit())) {
		*space = '\n';
		lv_label_set_text(heading, NULL); // measured again
	}
}

void setupwifi_show(void) {
	if (!panel || !wifi_available()) {
		timeset_show_first_boot();
		return;
	}

	radio_was_on = wifi_get_enabled();
	if (!radio_was_on) {
		wifi_set_enabled(true);
	}
	joining = false;
	pending_ssid[0] = '\0';
	last_scan = 0;
	drawn_serial = wifi_networks_serial() - 1; // the first poll draws the list
	lv_obj_clean(list);
	status_set(tr("wifi_searching_again"));

	lv_obj_set_hidden(panel, false);
	lv_obj_move_foreground(panel);
	power_hold_screen_on(true);
	write_heading();

	if (!poll_timer) {
		poll_timer = lv_timer_create(poll_cb, POLL_MS, NULL);
	}
	poll_cb(NULL);
}

static void build_password_panel(gui_config_t *cfg) {
	pw_panel = setuppage_create(cfg);
	lv_obj_set_layout(pw_panel, LV_LAYOUT_NONE);
	lv_obj_set_style_pad_all(pw_panel, 0, 0);

	back_ring_create(pw_panel, pw_back_cb);
	pw_title = settingsrow_title(pw_panel, cfg, "");
	settingsrow_title_corner_slots(pw_title, cfg, 0);

	int top = settingsrow_content_top(cfg); // under the ring
	lv_obj_t *hint = lv_label_create(pw_panel);
	lv_label_set_text(hint, tr("wifi_network_password"));
	lv_obj_add_style(hint, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(hint, fonts_metro_line(), 0);
	lv_obj_align(hint, LV_ALIGN_TOP_LEFT, cfg->padding, top);

	pw_field = lv_textarea_create(pw_panel);
	lv_textarea_set_one_line(pw_field, true);
	lv_textarea_set_placeholder_text(pw_field, tr("password"));
	lv_obj_set_size(pw_field, cfg->screen_width - 2 * cfg->padding, 62);
	lv_obj_set_scrollbar_mode(pw_field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(pw_field, LV_ALIGN_TOP_LEFT, cfg->padding, top + 36);
	lv_obj_add_style(pw_field, &theme_style_card, 0);
	lv_obj_set_style_radius(pw_field, 0, 0);
	lv_obj_set_style_border_width(pw_field, 0, 0);
	lv_obj_set_style_shadow_width(pw_field, 0, 0);
	lv_obj_set_style_pad_all(pw_field, 14, 0);
	lv_obj_set_style_text_font(pw_field, &font_ui_24, 0);
	keyboard_style_caret(pw_field);
	keyboard_style_password(pw_field, 0);

	pw_keyboard = keyboard_create(pw_panel, cfg->screen_width, PASSWORD_KEYBOARD_H, pw_field, NULL, "ok", pw_accept_cb, NULL);
}

void setupwifi_init(gui_config_t *cfg) {
	panel = setuppage_create(cfg);
	heading = setuppage_heading(panel, "setupwifi_title");

	lv_obj_t *const lines[] = {lv_label_create(panel), lv_label_create(panel)};
	for (int i = 0; i < 2; i++) {
		lv_obj_set_width(lines[i], lv_pct(100));
		lv_obj_add_style(lines[i], &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(lines[i], fonts_metro_line(), 0);
	}
	lv_label_set_text(lines[0], tr("setupwifi_note"));
	status_label = lines[1];
	status_set(NULL);

	list = setuppage_list(panel);
	dialog_button(panel, "setupwifi_skip", false, skip_cb, NULL);

	build_password_panel(cfg);
}
