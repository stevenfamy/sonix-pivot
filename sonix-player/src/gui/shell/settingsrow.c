#include "settingsrow.h"

// LVGL 9.2 made lv_event_t opaque and moved its fields here. This file swaps
// e->user_data around a wrapped callback, which is a write, and there is no
// public setter for it.
#include "lvgl/src/misc/lv_event_private.h"
#include "lvgl/src/misc/lv_text_private.h" // lv_text_get_width()

#include "lvgl/lvgl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

// Matches the floating back button, which the heading sits beside.
#define CORNER_BTN_SIZE 56
// Gap pages leave between two corner buttons: 6 px where they are placed by
// slot, 4 px in the flex shelf medialist uses. The larger value is the one to
// reserve, since underestimating it lets a heading run under a button.
#define CORNER_SLOT_GAP 6

#define ROW_MIN_HEIGHT 72
#define ROW_PAD 10
#define ROW_GAP 4

#define SWITCH_WIDTH 68
#define SWITCH_HEIGHT 28
#define SWITCH_BORDER 3
#define SWITCH_TOP 12 // level with the name's first line
// How far beyond itself a switch still takes a tap: a fingertip on this panel
// is wider than the switch is tall.
#define SWITCH_TOUCH_MARGIN 24
// What a name must stay clear of: the switch, or a caller's picture.
#define SWITCH_ROOM (SWITCH_WIDTH + 20)
#define IMAGE_ROOM 56

// Stepped slider: a thin track with a small mark on each intermediate value.
#define SLIDER_TRACK_HEIGHT 6
#define SLIDER_TICK_WIDTH 3
#define BAR_WIDTH 12 // the knobs of sliders and switches
#define SLIDER_BAR_HEIGHT 32
#define SWITCH_BAR_HEIGHT 38
// Past this many positions the marks stop helping: on a 400 px track forty
// notches read as a dotted line, not a scale. Finer sliders (Soundfield width,
// 0.00 to 2.00 in steps of 0.05) go without.
#define SLIDER_TICK_MAX_STEPS 16

// Every page heading, row name and card name goes through this file, so the
// tr() calls live here rather than in thirty call sites. A name that is not a
// known key (a user-typed preset, an SSID) comes back from tr() unchanged.
//
// The words are shown in lowercase, the user's own as they wrote them.
void settingsrow_set_name(lv_obj_t *label, const char *name) {
	const char *text = tr(name);
	char lower[256];
	if (text != name) {
		metro_lower(text, lower, sizeof(lower));
		text = lower;
	}
	lv_obj_set_user_data(label, text == lower ? (void *)LANG_LOWERCASE : NULL);
	lv_label_set_text(label, text);
}

static void fit_title(lv_obj_t *label, int width);

// A change of language has rewritten the heading.
static void title_changed_cb(lv_event_t *e) {
	lv_obj_t *label = lv_event_get_target(e);
	fit_title(label, lv_obj_get_style_width(label, LV_PART_MAIN));
}

lv_obj_t *settingsrow_title(lv_obj_t *screen, gui_config_t *cfg, const char *text) {
	lv_obj_t *label = lv_label_create(screen);
	settingsrow_set_name(label, text);
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);

	// Beside the back button, not above it: the two read as one header row.
	// Always one line, which fit_title() sees to.
	int left = BACK_TITLE_X;
	int width = cfg->screen_width - left - cfg->padding - CORNER_BTN_SIZE - 14;
	lv_obj_set_width(label, width);
	fit_title(label, width);
	lv_obj_align(label, LV_ALIGN_TOP_LEFT, left, cfg->top_bar_height + cfg->padding + 6);
	lv_obj_add_event_cb(label, title_changed_cb, LV_EVENT_REFRESH, NULL);
	return label;
}

int settingsrow_content_top(gui_config_t *cfg) {
	return cfg->top_bar_height + cfg->padding + CORNER_BTN_SIZE + cfg->padding;
}

// Every page built by settingsrow_page() reopens scrolled to the top; a long
// page would otherwise stay wherever it was last left.
//
// The reset runs on unload, not on load. On load it would race: many pages
// rebuild their content inside LV_EVENT_SCREEN_LOADED, and LVGL calls callbacks
// in registration order, so this one -- registered inside settingsrow_page() --
// would run before the content exists. On unload the page is already off
// screen, so it scrolls back invisibly.
//
// The sheet player needs no handling: it opens on the top layer without a
// screen change, so the page beneath is never unloaded and keeps its position.
static void page_scroll_top_cb(lv_event_t *e) {
	lv_obj_t *container = (lv_obj_t *)lv_event_get_user_data(e);
	if (container) {
		lv_obj_scroll_to_y(container, 0, LV_ANIM_OFF);
	}
}

lv_obj_t *settingsrow_body(lv_obj_t *screen, gui_config_t *cfg, int top) {
	lv_obj_add_style(screen, &theme_style_screen, 0);

	lv_obj_t *container = lv_obj_create(screen);
	lv_obj_set_size(container, lv_pct(100), cfg->screen_height - top);
	lv_obj_align(container, LV_ALIGN_TOP_LEFT, 0, top);
	lv_obj_set_style_bg_opa(container, 0, 0);
	lv_obj_set_style_border_width(container, 0, 0);
	lv_obj_set_style_radius(container, 0, 0);
	lv_obj_set_style_pad_hor(container, SETTINGSROW_LEFT, 0);
	lv_obj_set_flex_flow(container, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(container, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_gap(container, ROW_GAP, 0);

	// Settings pages do not pull the player sheet in: a stray horizontal drag
	// would drag it over the option being adjusted. The swipe-back gesture must
	// still be able to start on the page body.
	switcher_attach_back_gesture(container);

	lv_obj_add_event_cb(screen, page_scroll_top_cb, LV_EVENT_SCREEN_UNLOADED, container);

	return container;
}

lv_obj_t *settingsrow_page(lv_obj_t *screen, gui_config_t *cfg, const char *title) {
	settingsrow_title(screen, cfg, title);
	return settingsrow_body(screen, cfg, settingsrow_content_top(cfg));
}

// Steps the heading font down instead of truncating it.
//
// Two corner buttons leave a track list 246 px, which is not enough for a
// heading like "Tous les morceaux" at 32 px. Only a name too long even at the
// smaller size (an album title out of a tag, say) still gets the ellipsis.
static void fit_title(lv_obj_t *label, int width) {
	const lv_font_t *const STEPS[] = {fonts_metro_row(), fonts_metro_line()};

	// The text must be sized with the ellipsis out of the way: a
	// LV_LABEL_LONG_DOT label does not keep the original string, so once LVGL
	// has shortened it lv_label_get_text() returns the truncated form, which
	// fits, and the step-down would never trigger. Setting the text to NULL is
	// LVGL's own "restore and refresh" and puts the covered characters back;
	// changing the long mode only asks for a refresh that has not happened yet
	// when the text is read on the next line.
	lv_label_set_text(label, NULL);

	const char *text = lv_label_get_text(label);
	if (!text || !text[0] || width <= 0) {
		return;
	}

	for (size_t i = 0; i < sizeof(STEPS) / sizeof(STEPS[0]); i++) {
		lv_point_t size;
		lv_text_get_size(&size, text, STEPS[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x <= width || i + 1 == sizeof(STEPS) / sizeof(STEPS[0])) {
			lv_obj_set_style_text_font(label, STEPS[i], 0);
			lv_obj_set_height(label, lv_font_get_line_height(STEPS[i]));
			break;
		}
	}
}

// The same for a row name, which wraps when the smaller size is not enough
// either: German has names that no size would fit on one line.
static void name_changed_cb(lv_event_t *e) {
	lv_obj_t *label = lv_event_get_target(e);
	int32_t width = lv_obj_get_content_width(label);
	if (width <= 0) {
		return;
	}
	const lv_font_t *font = fonts_metro_row();
	lv_text_attributes_t plain = {0};
	for (const char *word = lv_label_get_text(label); *word;) {
		size_t length = strcspn(word, " ");
		if (lv_text_get_width(word, (uint32_t)length, font, &plain) > width) {
			font = fonts_metro_line();
			break;
		}
		word += length + (word[length] != '\0');
	}
	// Only when it actually changes: this runs from the layout.
	if (lv_obj_get_style_text_font(label, LV_PART_MAIN) != font) {
		lv_obj_set_style_text_font(label, font, 0);
	}
}

lv_obj_t *settingsrow_name(lv_obj_t *parent, const char *name) {
	lv_obj_t *label = lv_label_create(parent);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, fonts_metro_row(), 0);
	settingsrow_set_name(label, name);
	lv_obj_add_event_cb(label, name_changed_cb, LV_EVENT_SIZE_CHANGED, NULL);
	lv_obj_add_event_cb(label, name_changed_cb, LV_EVENT_STYLE_CHANGED, NULL);
	lv_obj_add_event_cb(label, name_changed_cb, LV_EVENT_REFRESH, NULL);
	return label;
}

// Reduces the heading width on pages that keep more than one control in the
// top right corner.
//
// settingsrow_title() reserves room for exactly one button, which is not enough
// for the Music page (four) or for a track list (up to three): a long heading
// runs straight under the buttons.
void settingsrow_title_corner_slots(lv_obj_t *title, gui_config_t *cfg, int buttons) {
	if (!title || buttons < 0) {
		return;
	}
	int left = BACK_TITLE_X;
	// Zero is a real answer and not "leave it alone": a page with no corner
	// buttons gets the whole width, which is the difference between a heading
	// that reads and one that ends in an ellipsis.
	int reserved = buttons > 0 ? buttons * CORNER_BTN_SIZE + (buttons - 1) * CORNER_SLOT_GAP : 0;
	int width = cfg->screen_width - left - cfg->padding - reserved - 14;
	lv_obj_set_width(title, width);
	fit_title(title, width);
}

// Returns the heading settingsrow_page() created, for pages whose title is not
// fixed text. Found by class rather than by index, so callers do not depend on
// the order in which this file creates children.
lv_obj_t *settingsrow_page_title(lv_obj_t *screen) {
	uint32_t count = lv_obj_get_child_count(screen);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(screen, (int32_t)i);
		if (lv_obj_check_type(child, &lv_label_class)) {
			return child;
		}
	}
	return NULL;
}

void settingsrow_plain(lv_obj_t *row) {
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_pad_ver(row, ROW_PAD, 0);
	lv_obj_add_style(row, &theme_style_text, 0); // for labels without a colour of their own
	lv_obj_set_scrollable(row, false);
	// Presses on the row reach the page container, so the swipe-back drag can
	// start on it; a control inside keeps its own presses.
	lv_obj_set_event_bubble(row, true);
	if (lv_obj_check_type(row, &lv_button_class)) {
		lv_obj_set_style_opa(row, LV_OPA_50, LV_STATE_PRESSED);
	}
}

// The pictures some pages put in a row (a tick, a headphone) stand at its right
// edge, outside the column of its lines.
static void row_child_cb(lv_event_t *e) {
	lv_obj_t *child = lv_event_get_param(e);
	if (child && lv_obj_check_type(child, &lv_image_class)) {
		lv_obj_set_ignore_layout(child, true);
		lv_obj_set_style_pad_right(lv_obj_get_child(lv_event_get_current_target(e), 0), IMAGE_ROOM, 0);
	}
}

// Every row: its name, and under it whatever else it has, one below the other.
// The name is child 0. `room` is kept free to the right of the lines.
static lv_obj_t *make_row(lv_obj_t *row, const char *name, int room) {
	settingsrow_plain(row);
	lv_obj_set_style_min_height(row, ROW_MIN_HEIGHT, 0);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

	lv_obj_set_style_pad_right(settingsrow_name(row, name), room, 0);

	lv_obj_add_event_cb(row, row_child_cb, LV_EVENT_CHILD_CREATED, NULL);
	return row;
}

lv_obj_t *settingsrow_line(lv_obj_t *row, const char *text) {
	lv_obj_t *line = lv_label_create(row);
	lv_obj_set_width(line, lv_pct(100));
	lv_obj_add_style(line, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(line, fonts_metro_line(), 0);
	lv_obj_set_style_pad_right(line, lv_obj_get_style_pad_right(lv_obj_get_child(row, 0), LV_PART_MAIN), 0);
	settingsrow_set_name(line, text);
	return line;
}

void settingsrow_flat_slider(lv_obj_t *slider) {
	lv_obj_remove_style_all(slider);
	lv_obj_set_size(slider, lv_pct(100), SLIDER_TRACK_HEIGHT);
	// Shared styles rather than hand-set colours: a colour set here would freeze
	// the accent that was live when the page was built.
	lv_obj_add_style(slider, &theme_style_slider_track, LV_PART_MAIN);
	lv_obj_add_style(slider, &theme_style_accent_bg, LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(slider, lv_color_white(), LV_PART_KNOB);
	lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
	lv_obj_set_style_pad_hor(slider, (BAR_WIDTH - SLIDER_TRACK_HEIGHT) / 2, LV_PART_KNOB);
	lv_obj_set_style_pad_ver(slider, (SLIDER_BAR_HEIGHT - SLIDER_TRACK_HEIGHT) / 2, LV_PART_KNOB);
	// Room for the knob, which stands out over and under the track.
	lv_obj_set_style_margin_top(slider, 24, 0);
	lv_obj_set_style_margin_bottom(slider, 18, 0);
	lv_obj_set_ext_click_area(slider, 24);
}

// With a 0..steps-1 range the slider lands on whole steps: the value is an
// index into a list of choices, not a continuous number. A mark on every value
// it can stop on except the two ends, which the track itself already shows.
static lv_obj_t *make_slider(lv_obj_t *row, int steps, lv_event_cb_t cb) {
	lv_obj_t *slider = lv_slider_create(row);
	settingsrow_flat_slider(slider);
	lv_slider_set_range(slider, 0, steps > 1 ? steps - 1 : 1);
	if (cb) {
		lv_obj_add_event_cb(slider, cb, LV_EVENT_VALUE_CHANGED, NULL);
	}

	lv_obj_update_layout(slider);
	int width = lv_obj_get_width(slider);
	for (int i = 1; i < steps - 1 && steps <= SLIDER_TICK_MAX_STEPS; i++) {
		lv_obj_t *tick = lv_obj_create(slider);
		lv_obj_remove_style_all(tick);
		lv_obj_set_size(tick, SLIDER_TICK_WIDTH, SLIDER_TRACK_HEIGHT);
		lv_obj_set_pos(tick, ((width - SLIDER_TICK_WIDTH) * i) / (steps - 1), 0);
		lv_obj_set_style_bg_color(tick, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(tick, LV_OPA_60, 0);
		lv_obj_set_clickable(tick, false);
	}
	return slider;
}

lv_obj_t *settingsrow_slider(lv_obj_t *parent, const char *name, int steps, lv_obj_t **value_out,
							 lv_obj_t **slider_out, lv_event_cb_t cb) {
	lv_obj_t *row = make_row(lv_obj_create(parent), name, 0);
	if (value_out) {
		*value_out = settingsrow_line(row, "");
	}
	lv_obj_t *slider = make_slider(row, steps, cb);
	if (slider_out) {
		*slider_out = slider;
	}
	return row;
}

// A tap, and only a tap, flips the switch. LVGL flips a checkable widget on
// RELEASED, which also arrives at the end of a drag that started on it and that
// no scroll claimed: a swipe-back, or a scroll that latched late. CLICKED is
// the event a drag never produces: LVGL drops it once a scroll has started,
// and the tap guard in main.c drops it once the finger has moved.
static void switch_tap_cb(lv_event_t *e) {
	lv_obj_t *sw = lv_event_get_user_data(e);
	if (!sw || lv_obj_has_state(sw, LV_STATE_DISABLED)) {
		return;
	}
	if (player_sheet_drag_active() || switcher_back_drag_active() || pivothead_swiped()) {
		return;
	}
	if (lv_obj_has_state(sw, LV_STATE_CHECKED)) {
		lv_obj_remove_state(sw, LV_STATE_CHECKED);
	} else {
		lv_obj_add_state(sw, LV_STATE_CHECKED);
	}
	lv_obj_send_event(sw, LV_EVENT_VALUE_CHANGED, NULL);
}

lv_obj_t *settingsrow_switch(lv_obj_t *parent, lv_event_cb_t cb) {
	lv_obj_t *sw = lv_switch_create(parent);
	lv_obj_remove_style_all(sw);
	lv_obj_set_size(sw, SWITCH_WIDTH, SWITCH_HEIGHT);
	// Not checkable: the state changes in switch_tap_cb instead of on RELEASED.
	lv_obj_set_checkable(sw, false);
	lv_obj_set_ext_click_area(sw, SWITCH_TOUCH_MARGIN);

	lv_obj_set_style_border_width(sw, SWITCH_BORDER, 0);
	lv_obj_set_style_border_color(sw, theme()->text_primary, 0);
	// A shared style rather than a colour frozen at creation, so the switch
	// follows a change of accent.
	lv_obj_add_style(sw, &theme_style_switch_checked, LV_PART_INDICATOR | LV_STATE_CHECKED);
	// LVGL's knob is a square as tall as the switch, at one of its ends. The
	// padding makes it a bar standing out over and under that end.
	const int32_t narrow = BAR_WIDTH - SWITCH_HEIGHT;
	lv_obj_set_style_bg_color(sw, theme()->text_primary, LV_PART_KNOB);
	lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_KNOB);
	lv_obj_set_style_border_color(sw, theme()->text_secondary, LV_STATE_DISABLED);
	lv_obj_set_style_bg_color(sw, theme()->text_secondary, LV_PART_KNOB | LV_STATE_DISABLED);
	lv_obj_set_style_pad_ver(sw, (SWITCH_BAR_HEIGHT - SWITCH_HEIGHT) / 2, LV_PART_KNOB);
	lv_obj_set_style_pad_right(sw, narrow, LV_PART_KNOB);
	lv_obj_set_style_pad_left(sw, narrow, LV_PART_KNOB | LV_STATE_CHECKED);
	lv_obj_set_style_pad_right(sw, 0, LV_PART_KNOB | LV_STATE_CHECKED);

	lv_obj_add_event_cb(sw, switch_tap_cb, LV_EVENT_CLICKED, sw);
	if (cb) {
		lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
	}
	return sw;
}

// Writes "on" or "off", only when it is not what is there.
static void say_on(lv_obj_t *line, bool on) {
	char text[64];
	metro_lower(tr(on ? "on" : "peq_off"), text, sizeof(text));
	if (strcmp(lv_label_get_text(line), text) != 0) {
		settingsrow_set_name(line, on ? "on" : "peq_off");
	}
}

// However the switch came to change: a tap, or the page setting it.
static void switch_state_cb(lv_event_t *e) {
	say_on(lv_event_get_user_data(e), lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

// The children of a row with a switch, in this order. Pages rely on the first
// two.
enum { TOGGLE_NAME, TOGGLE_SWITCH, TOGGLE_STATE, TOGGLE_VALUE, TOGGLE_SLIDER };

lv_obj_t *settingsrow_toggle(lv_obj_t *parent, const char *name, lv_obj_t **switch_out, lv_event_cb_t cb) {
	lv_obj_t *row = make_row(lv_obj_create(parent), name, SWITCH_ROOM);

	lv_obj_t *toggle = settingsrow_switch(row, cb);
	lv_obj_set_ignore_layout(toggle, true);
	lv_obj_align(toggle, LV_ALIGN_TOP_RIGHT, 0, SWITCH_TOP);

	lv_obj_t *state = settingsrow_line(row, "peq_off");
	lv_obj_add_event_cb(toggle, switch_state_cb, LV_EVENT_STATE_CHANGED, state);
	// The one switch of a page is often called "On" itself.
	lv_obj_set_hidden(state, strcmp(name, "on") == 0);

	if (switch_out) {
		*switch_out = toggle;
	}
	return row;
}

void settingsrow_toggle_slider_expanded(lv_obj_t *row, bool expanded) {
	if (!row) {
		return;
	}
	// On, the wait it is set to takes the place of the word "on".
	lv_obj_set_hidden(lv_obj_get_child(row, TOGGLE_STATE), expanded);
	lv_obj_set_hidden(lv_obj_get_child(row, TOGGLE_VALUE), !expanded);
	lv_obj_set_hidden(lv_obj_get_child(row, TOGGLE_SLIDER), !expanded);
}

lv_obj_t *settingsrow_toggle_slider(lv_obj_t *parent, const char *name, int steps, lv_obj_t **switch_out,
									lv_obj_t **value_out, lv_obj_t **slider_out, lv_event_cb_t toggle_cb,
									lv_event_cb_t slider_cb) {
	lv_obj_t *row = settingsrow_toggle(parent, name, switch_out, toggle_cb);
	lv_obj_t *value = settingsrow_line(row, "");
	lv_obj_t *slider = make_slider(row, steps, slider_cb);
	// The caller closes it afterwards if the switch is off.
	settingsrow_toggle_slider_expanded(row, true);

	if (value_out) {
		*value_out = value;
	}
	if (slider_out) {
		*slider_out = slider;
	}
	return row;
}

// Row click actions go through this shim so that a swipe-back drag ending on a
// row does not also activate it, the same contract as the library lists.
typedef struct {
	lv_event_cb_t cb;
	void *user_data;
} row_action_t;

static void row_clicked_cb(lv_event_t *e) {
	row_action_t *action = lv_event_get_user_data(e);
	if (!action || !action->cb) {
		return;
	}
	if (player_sheet_drag_active() || switcher_back_drag_active() || pivothead_swiped()) {
		return; // a swipe across the row, not a tap on it
	}
	// Swap in the caller's user data so the wrapped callback sees what it was
	// registered with, then restore it for the next event.
	e->user_data = action->user_data;
	action->cb(e);
	e->user_data = action;
}

void settingsrow_state(lv_obj_t *row, bool on) {
	if (!row) {
		return;
	}
	lv_obj_t *line = lv_obj_get_child(row, 1);
	say_on(line ? line : settingsrow_line(row, "peq_off"), on);
}

lv_obj_t *settingsrow_check(lv_obj_t *row) {
	lv_obj_t *mark = lv_image_create(row);
	lv_image_set_src(mark, &icon_check);
	lv_obj_add_style(mark, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(mark, LV_OPA_COVER, 0);
	lv_obj_align(mark, LV_ALIGN_RIGHT_MID, 0, 0);
	lv_obj_set_hidden(mark, true);
	return mark;
}

lv_obj_t *settingsrow_action(lv_obj_t *parent, const char *name, lv_event_cb_t cb, void *user_data) {
	return settingsrow_add(parent, name, NULL, cb, user_data);
}

lv_obj_t *settingsrow_heading(lv_obj_t *parent, const char *title) {
	lv_obj_t *heading = lv_label_create(parent);
	settingsrow_set_name(heading, title);
	lv_label_set_long_mode(heading, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(heading, lv_pct(100));
	lv_obj_add_style(heading, &theme_style_accent_text, 0);
	lv_obj_set_style_text_font(heading, fonts_metro_row(), 0);
	lv_obj_set_style_pad_top(heading, 20, 0);
	return heading;
}

lv_obj_t *settingsrow_add(lv_obj_t *parent, const char *name, lv_obj_t **value_out, lv_event_cb_t cb,
						  void *user_data) {
	lv_obj_t *row = make_row(lv_button_create(parent), name, 0);

	// Rows live for the whole run, so these action records are never freed.
	row_action_t *action = malloc(sizeof(*action));
	if (action) {
		action->cb = cb;
		action->user_data = user_data;
		lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_CLICKED, action);
	}

	if (value_out) {
		*value_out = settingsrow_line(row, "");
	}
	return row;
}

// The name label is the first thing settingsrow_add() puts in a row, and the
// only child a caller could want back.
lv_obj_t *settingsrow_name_label(lv_obj_t *row) { return row ? lv_obj_get_child(row, 0) : NULL; }

void settingsrow_name_lines(lv_obj_t *row, int lines) {
	lv_obj_t *label = settingsrow_name_label(row);
	if (!label || lines < 1) {
		return;
	}
	// The name keeps to the smaller size and ends in dots instead of growing.
	lv_obj_remove_event_cb(label, name_changed_cb);
	const lv_font_t *font = fonts_metro_line();
	lv_obj_set_style_text_font(label, font, 0);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_obj_set_height(label, LV_SIZE_CONTENT);
	lv_obj_set_style_max_height(
		label, lines * lv_font_get_line_height(font) + (lines - 1) * lv_obj_get_style_text_line_space(label, LV_PART_MAIN),
		0);
}

// ---------------------------------------------------------------------------
// Choices: words under the name, the chosen one lit
// ---------------------------------------------------------------------------

static lv_obj_t *make_choices(lv_obj_t *row) {
	lv_obj_t *choices = lv_obj_create(row);
	lv_obj_remove_style_all(choices);
	lv_obj_set_size(choices, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_pad_column(choices, 24, 0);
	lv_obj_set_scrollable(choices, false);
	lv_obj_set_event_bubble(choices, true);
	lv_obj_set_flex_flow(choices, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_flex_align(choices, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
	return choices;
}

// With a switch the choices are only there while it is on: "track or album"
// means nothing while ReplayGain is off. The caller hides them.
lv_obj_t *settingsrow_toggle_pills(lv_obj_t *parent, const char *title, lv_event_cb_t toggle_cb,
								   lv_obj_t **switch_out, lv_obj_t **pills_out) {
	lv_obj_t *row = settingsrow_toggle(parent, title, switch_out, toggle_cb);
	*pills_out = make_choices(row);
	return row;
}

lv_obj_t *settingsrow_pills(lv_obj_t *parent, const char *title, lv_obj_t **pills_out) {
	lv_obj_t *row = make_row(lv_obj_create(parent), title, 0);
	*pills_out = make_choices(row);
	return row;
}

static lv_obj_t *pill_make(lv_obj_t *parent, const char *text, int value, lv_event_cb_t cb) {
	lv_obj_t *btn = lv_button_create(parent);
	lv_obj_remove_style_all(btn);
	lv_obj_set_size(btn, LV_SIZE_CONTENT, 48);
	lv_obj_set_ext_click_area(btn, 8);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, (void *)(intptr_t)value);

	lv_obj_t *label = lv_label_create(btn);
	lv_label_set_text(label, text);
	lv_obj_set_style_text_font(label, fonts_metro_line(), 0);
	lv_obj_center(label);

	settingsrow_pill_active(btn, false);
	return btn;
}

lv_obj_t *settingsrow_pill(lv_obj_t *parent, const char *text, int value, lv_event_cb_t cb) {
	lv_obj_t *pill = pill_make(parent, "", value, cb);
	settingsrow_set_name(lv_obj_get_child(pill, 0), text);
	return pill;
}

lv_obj_t *settingsrow_pill_text(lv_obj_t *parent, const char *text, int value, lv_event_cb_t cb) {
	return pill_make(parent, text, value, cb);
}

void settingsrow_pill_active(lv_obj_t *pill, bool active) {
	if (!pill) {
		return;
	}
	lv_obj_set_style_text_color(lv_obj_get_child(pill, 0), active ? theme()->text_primary : PIVOTHEAD_QUIET, 0);
}

// ---------------------------------------------------------------------------
// The duration wheels
// ---------------------------------------------------------------------------

static void paint_duration_roller(lv_obj_t *roller) {
	if (!roller) {
		return;
	}
	lv_obj_set_style_text_color(roller, theme()->text_secondary, 0);
	lv_obj_set_style_text_color(roller, theme()->accent, LV_PART_SELECTED);
}

static void fill_wheel_numbers(char *out, size_t size, int last, const char *format) {
	size_t used = 0;
	for (int value = 0; value <= last && used < size; value++) {
		used += (size_t)snprintf(out + used, size - used, format, value);
		if (value != last) {
			used += (size_t)snprintf(out + used, size - used, "\n");
		}
	}
}

static lv_obj_t *make_duration_roller(lv_obj_t *parent, const char *options, int width, lv_event_cb_t change_cb) {
	lv_obj_t *roller = lv_roller_create(parent);
	lv_roller_set_options(roller, options, LV_ROLLER_MODE_NORMAL);
	lv_obj_set_width(roller, width);

	lv_obj_set_style_bg_opa(roller, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(roller, 0, 0);
	lv_obj_set_style_shadow_width(roller, 0, 0);
	lv_obj_set_style_text_font(roller, &font_ui_24, 0);
	lv_obj_set_style_text_line_space(roller, 14, 0);

	lv_obj_set_style_bg_opa(roller, LV_OPA_TRANSP, LV_PART_SELECTED);
	lv_obj_set_style_text_font(roller, &font_ui_24_bold, LV_PART_SELECTED);

	paint_duration_roller(roller);
	if (change_cb) {
		lv_obj_add_event_cb(roller, change_cb, LV_EVENT_VALUE_CHANGED, NULL);
	}

	// After the font and the line spacing, never before: the call works the
	// height out there and then from the font in force, so asked first it sizes
	// the box for LVGL's default font and the rows either side come out cut in
	// half. Same trap as the clock's pickers.
	lv_roller_set_visible_row_count(roller, 3);
	return roller;
}

// The unit beside each wheel. "h" and "min" are left as they are, which is what
// the player already does everywhere it prints a length.
static void wheel_unit(lv_obj_t *parent, const char *text) {
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_text(label, text);
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, &font_ui_22, 0);
}

void settingsrow_toggle_duration(lv_obj_t *parent, const char *title, lv_event_cb_t toggle_cb,
								 lv_event_cb_t change_cb, settingsrow_duration_t *out) {
	memset(out, 0, sizeof(*out));
	out->card = settingsrow_toggle_pills(parent, title, toggle_cb, &out->toggle, &out->wheels);

	lv_obj_set_flex_align(out->wheels, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_gap(out->wheels, 10, 0);

	// Static because lv_roller keeps the pointer it is given rather than
	// copying the options, and these two lists are the same for every wheel on
	// every page.
	static char hours_options[24 * 4];
	static char minutes_options[60 * 4];
	if (!hours_options[0]) {
		fill_wheel_numbers(hours_options, sizeof(hours_options), 23, "%d");
		fill_wheel_numbers(minutes_options, sizeof(minutes_options), 59, "%02d");
	}

	out->hours = make_duration_roller(out->wheels, hours_options, 76, change_cb);
	wheel_unit(out->wheels, "h");
	out->minutes = make_duration_roller(out->wheels, minutes_options, 86, change_cb);
	wheel_unit(out->wheels, "min");
}

void settingsrow_duration_expanded(settingsrow_duration_t *d, bool on) {
	if (!d || !d->toggle) {
		return;
	}
	if (on) {
		lv_obj_add_state(d->toggle, LV_STATE_CHECKED);
		lv_obj_set_hidden(d->wheels, false);
	} else {
		lv_obj_remove_state(d->toggle, LV_STATE_CHECKED);
		lv_obj_set_hidden(d->wheels, true);
	}
}

int settingsrow_duration_minutes(const settingsrow_duration_t *d) {
	if (!d || !d->hours || !d->minutes) {
		return 0;
	}
	return (int)lv_roller_get_selected(d->hours) * 60 + (int)lv_roller_get_selected(d->minutes);
}

void settingsrow_duration_set_minutes(settingsrow_duration_t *d, int minutes) {
	if (!d || !d->hours || !d->minutes) {
		return;
	}
	if (minutes < 0) {
		minutes = 0;
	}
	lv_roller_set_selected(d->hours, (uint32_t)(minutes / 60), LV_ANIM_OFF);
	lv_roller_set_selected(d->minutes, (uint32_t)(minutes % 60), LV_ANIM_OFF);
}

void settingsrow_duration_repaint(settingsrow_duration_t *d) {
	if (!d) {
		return;
	}
	paint_duration_roller(d->hours);
	paint_duration_roller(d->minutes);
}
