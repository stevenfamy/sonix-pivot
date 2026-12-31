#include "confirm.h"

#include <string.h>

#include "src/gui/shell/dialog.h"
#include "src/gui/shell/settingsrow.h"
#include "src/system/core/lang.h"

// The dialog is built once and reused: on a device with 64 MB and no
// allocator to speak of, a modal that builds and tears down its widgets on
// every question is a leak waiting to happen.

static lv_obj_t *veil;
static lv_obj_t *card;
static lv_obj_t *title_label;
static lv_obj_t *message_label;
static lv_obj_t *ok_btn;
static lv_obj_t *cancel_btn;

static void (*pending_action)(void *user);
static void *pending_user;

// The open question is one that a tap beside it or a swipe back may put away.
static bool dismissable;

bool confirm_is_open(void) { return veil && !lv_obj_is_hidden(veil); }

void confirm_close(void) {
	if (veil) {
		lv_obj_set_hidden(veil, true);
	}
}

// The action runs one tick after the card is down, so a callback that loads
// another screen never does it from under the dialog it was opened by.
static void run_pending_cb(void *unused) {
	(void)unused;
	void (*action)(void *) = pending_action;
	void *user = pending_user;
	pending_action = NULL;
	pending_user = NULL;
	if (action) {
		action(user);
	}
}

static void cancel_cb(lv_event_t *e) {
	(void)e;
	pending_action = NULL;
	pending_user = NULL;
	confirm_close();
}

static void ok_cb(lv_event_t *e) {
	(void)e;
	confirm_close();
	lv_async_call(run_pending_cb, NULL);
}

// Taps on the dark surround are swallowed, not treated as a "no": a scan or a
// deletion is worth an explicit answer, and a stray tap beside the card that
// dismissed the question would read as the dialog having done something. A
// choice is the exception: its second answer is what happens anyway.
static void veil_cb(lv_event_t *e) {
	if (dismissable) {
		cancel_cb(e);
	}
}

// The swipe back over a choice, wherever on it the finger starts: as far as on
// a page, a third of the width.
static void swipe_cb(lv_event_t *e) {
	static lv_point_t start;
	lv_indev_t *indev = lv_indev_active();
	if (!dismissable || !indev) {
		return;
	}
	lv_point_t point;
	lv_indev_get_point(indev, &point);
	if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
		start = point;
	} else if (point.x - start.x > lv_obj_get_width(veil) / 3 && point.x - start.x > LV_ABS(point.y - start.y)) {
		lv_indev_wait_release(indev); // or it ends as a tap on a button
		cancel_cb(e);
	}
}

void confirm_init(gui_config_t *cfg) {
	(void)cfg;
	if (veil) {
		return;
	}

	veil = lv_obj_create(lv_layer_top());
	dialog_veil(veil);
	lv_obj_add_event_cb(veil, veil_cb, LV_EVENT_CLICKED, NULL);

	card = lv_obj_create(veil);
	dialog_band(card);
	title_label = dialog_title(card, "");
	message_label = dialog_text(card, "");
	lv_obj_t *buttons = dialog_buttons(card);
	cancel_btn = dialog_button(buttons, "cancel", false, cancel_cb, NULL);
	ok_btn = dialog_button(buttons, "ok", true, ok_cb, NULL);

	lv_obj_t *const under_finger[] = {veil, card, cancel_btn, ok_btn};
	for (size_t i = 0; i < sizeof(under_finger) / sizeof(under_finger[0]); i++) {
		lv_obj_add_event_cb(under_finger[i], swipe_cb, LV_EVENT_PRESSED, NULL);
		lv_obj_add_event_cb(under_finger[i], swipe_cb, LV_EVENT_PRESSING, NULL);
	}
}

void confirm_show(const char *title, const char *message, const char *ok_text, void (*on_ok)(void *user),
				  void *user) {
	if (!veil) {
		return;
	}

	pending_action = on_ok;
	pending_user = user;

	settingsrow_set_name(title_label, title ? title : "");
	if (message && message[0]) {
		lv_label_set_text(message_label, tr(message));
		lv_obj_set_hidden(message_label, false);
	} else {
		lv_obj_set_hidden(message_label, true);
	}
	settingsrow_set_name(lv_obj_get_child(ok_btn, 0), ok_text && ok_text[0] ? ok_text : "ok");

	if (cancel_btn) {
		settingsrow_set_name(lv_obj_get_child(cancel_btn, 0), "cancel");
		lv_obj_set_hidden(cancel_btn, false);
	}
	dismissable = false;

	lv_obj_set_hidden(veil, false);
	lv_obj_move_foreground(veil);
}

void confirm_choose(const char *title, const char *message, const char *ok_text, const char *other_text,
					void (*on_ok)(void *user), void *user) {
	if (!veil) {
		return;
	}
	confirm_show(title, message, ok_text, on_ok, user);
	settingsrow_set_name(lv_obj_get_child(cancel_btn, 0), other_text);
	dismissable = true;
}

void confirm_withdraw(void (*on_ok)(void *user)) {
	if (confirm_is_open() && pending_action == on_ok) {
		cancel_cb(NULL);
	}
}

void confirm_notice(const char *title, const char *message) {
	confirm_show(title, message, "ok", NULL, NULL);
	// A notice has nothing to cancel: there is one way out and it is the same
	// as the other one. Two buttons that do the same thing ask a question that
	// was never put.
	if (cancel_btn) {
		lv_obj_set_hidden(cancel_btn, true);
	}
}
