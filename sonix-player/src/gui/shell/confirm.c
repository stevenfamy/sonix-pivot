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
// dismissed the question would read as the dialog having done something.
static void veil_cb(lv_event_t *e) {
	(void)e;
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
		lv_obj_set_hidden(cancel_btn, false);
	}

	lv_obj_set_hidden(veil, false);
	lv_obj_move_foreground(veil);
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
