#include "airpodspage.h"

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/pagetimer.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/bluetooth/airpods.h"
#include "src/system/core/lang.h"

lv_obj_t *airpodspage_screen;

#define POLL_MS 700
#define GROUP_GAP 14

// Where a level turns red, in the status bar's red.
#define LOW_PERCENT 25
#define COLOR_LOW lv_color_make(220, 60, 50)

#define BOLT_ROOM 28 // beside the percentage, for the bolt of a part on the charger

// The left one, the right one and the case; or the one battery of the Max.
enum { PART_LEFT, PART_RIGHT, PART_CASE, PART_SINGLE, PART_COUNT };
typedef struct {
	lv_obj_t *row, *value, *bolt, *bar;
} part_t;
static part_t parts[PART_COUNT];

static lv_obj_t *note; // in their place while there is nothing to show

// The three modes that do something. There is no "off" row: the headphones
// answer the off command with nothing at all -- on a pair whose owner has not
// enabled Off in the noise-control cycle, Apple's own firmware refuses it -- so
// a row for it would be a button that does nothing.
#define MODE_COUNT 3
static lv_obj_t *mode_rows[MODE_COUNT];
static lv_obj_t *mode_ticks[MODE_COUNT];
static const airpods_noise_t MODES[MODE_COUNT] = {AIRPODS_NOISE_CANCELLATION, AIRPODS_NOISE_TRANSPARENCY,
												  AIRPODS_NOISE_ADAPTIVE};

// The press-and-hold page: which noise modes the long press steps through.
// Apple's own screen is the same shape -- a list of the modes with a switch
// each, and at least two of them have to stay on.
//
// The three modes the headphones themselves offer, and nothing else. There is
// no "off" row: these headphones do not put the off mode in that cycle. And
// because two of the three cannot be arranged in more than one way, the whole
// page belongs only to the models that have all three -- see press_hold in
// airpods.c.
#define HOLD_COUNT 3
static lv_obj_t *hold_screen;
static lv_obj_t *hold_row;	// the row on this page that opens it
static lv_obj_t *hold_switches[HOLD_COUNT];
static const uint8_t HOLD_BITS[HOLD_COUNT] = {AIRPODS_CYCLE_CANCELLATION, AIRPODS_CYCLE_TRANSPARENCY,
											  AIRPODS_CYCLE_ADAPTIVE};

static uint32_t drawn_serial = 0xFFFFFFFFu;

// ---------------------------------------------------------------------------
// Which picture
// ---------------------------------------------------------------------------

const lv_image_dsc_t *airpodspage_model_icon(airpods_model_t model) {
	switch (model) {
	case AIRPODS_MODEL_GEN3:
		return &icon_airpods_gen3_hero;
	case AIRPODS_MODEL_GEN4:
		return &icon_airpods_gen4_hero;
	case AIRPODS_MODEL_PRO:
		return &icon_airpods_pro_hero;
	case AIRPODS_MODEL_MAX:
		return &icon_airpods_max_hero;
	case AIRPODS_MODEL_GEN1:
	case AIRPODS_MODEL_GEN2:
	case AIRPODS_MODEL_UNKNOWN:
	default:
		// The first two generations look the same from the outside, and an
		// unknown model gets the plain pair rather than nothing at all.
		return &icon_airpods_hero;
	}
}

// ---------------------------------------------------------------------------
// The batteries
// ---------------------------------------------------------------------------

static void set_part(int index, const airpods_level_t *level) {
	part_t *part = &parts[index];

	// A part that is not reporting -- an earbud sitting in the case, a case
	// that has not been opened -- keeps its row, with a dash instead of a
	// number: the headphones have three parts and this is the one with nothing
	// to say.
	bool reporting = level->known && level->charge != AIRPODS_CHARGE_ABSENT;
	bool charging = reporting && level->charge == AIRPODS_CHARGE_CHARGING;

	if (reporting) {
		lv_label_set_text_fmt(part->value, "%d%%", level->percent);
	} else {
		lv_label_set_text(part->value, "--");
	}
	lv_bar_set_value(part->bar, reporting ? level->percent : 0, LV_ANIM_OFF);
	lv_obj_set_hidden(part->bolt, !charging);

	if (reporting && !charging && level->percent <= LOW_PERCENT) {
		lv_obj_set_style_text_color(part->value, COLOR_LOW, 0);
		lv_obj_set_style_bg_color(part->bar, COLOR_LOW, LV_PART_INDICATOR);
	} else {
		lv_obj_remove_local_style_prop(part->value, LV_STYLE_TEXT_COLOR, 0);
		lv_obj_remove_local_style_prop(part->bar, LV_STYLE_BG_COLOR, LV_PART_INDICATOR);
	}
}

static void mode_clicked_cb(lv_event_t *e) {
	airpods_set_noise((airpods_noise_t)(intptr_t)lv_event_get_user_data(e));
}

// ---------------------------------------------------------------------------
// The press-and-hold page
// ---------------------------------------------------------------------------

static void redraw_hold(const airpods_state_t *state) {
	for (int i = 0; i < HOLD_COUNT; i++) {
		// Gone while their page is open: nothing to arrange any more.
		lv_obj_set_state(hold_switches[i], LV_STATE_DISABLED, !state->has_press_hold);
		if (state->noise_cycle & HOLD_BITS[i]) {
			lv_obj_add_state(hold_switches[i], LV_STATE_CHECKED);
		} else {
			lv_obj_remove_state(hold_switches[i], LV_STATE_CHECKED);
		}
	}
}

static void hold_toggled_cb(lv_event_t *e) {
	lv_obj_t *target = lv_event_get_target(e);

	airpods_state_t state;
	airpods_get(&state);

	uint8_t wanted = state.noise_cycle;
	for (int i = 0; i < HOLD_COUNT; i++) {
		if (hold_switches[i] != target) {
			continue;
		}
		if (lv_obj_has_state(target, LV_STATE_CHECKED)) {
			wanted |= HOLD_BITS[i];
		} else {
			wanted &= (uint8_t)~HOLD_BITS[i];
		}
		break;
	}

	// Refused rather than sent when it would leave fewer than two: the
	// headphones would keep what they had and the switch would be lying. The
	// redraw below puts it back where the state says it is.
	airpods_set_noise_cycle(wanted);
	airpods_get(&state);
	redraw_hold(&state);
	drawn_serial = state.serial;
}

static void open_hold_cb(lv_event_t *e) {
	(void)e;
	switch_screen(hold_screen);
}

// ---------------------------------------------------------------------------

static void redraw(const airpods_state_t *state) {
	lv_obj_t *title = settingsrow_page_title(airpodspage_screen);
	settingsrow_set_name(title, state->name[0] ? state->name : "airpods");
	lv_obj_send_event(title, LV_EVENT_REFRESH, NULL); // the largest size that fits

	// Between the session opening and the first report there is a second or so
	// with nothing to show; with the headphones gone there is nothing to wait
	// for.
	lv_label_set_text(note, tr(state->connected ? "airpods_battery_reading" : "btaudio_no_device"));
	lv_obj_set_hidden(note, state->have_battery);

	const airpods_level_t *const levels[PART_COUNT] = {&state->left, &state->right, &state->charging_case,
													   &state->single};
	for (int i = 0; i < PART_COUNT; i++) {
		// The Max are one headset with one battery and no case. Reporting a
		// single battery at all is what says so -- a pair never reports one.
		lv_obj_set_hidden(parts[i].row, !state->have_battery || (i == PART_SINGLE) != state->single.known);
		set_part(i, levels[i]);
	}

	for (int i = 0; i < MODE_COUNT; i++) {
		// The adaptive mode is the one not every model with noise control has.
		bool offered = state->has_noise_control && (MODES[i] != AIRPODS_NOISE_ADAPTIVE || state->has_adaptive);
		lv_obj_set_hidden(mode_rows[i], !offered);
		lv_obj_set_hidden(mode_ticks[i], state->noise != MODES[i]);
	}

	// The row into the press-and-hold page, on the models with three modes to
	// arrange. On the first Pro and the Max there are two and their order is
	// the only one there is; on the plain AirPods the long press is Siri.
	lv_obj_set_hidden(hold_row, !state->has_press_hold);
	redraw_hold(state);
}

static void refresh(bool force) {
	airpods_state_t state;
	airpods_get(&state);

	if (!force && state.serial == drawn_serial) {
		return;
	}
	drawn_serial = state.serial;
	redraw(&state);
}

static void poll_cb(lv_timer_t *timer) {
	(void)timer;
	refresh(false);
}

static void screen_loaded_cb(lv_event_t *e) {
	(void)e;
	refresh(true);
}

// ---------------------------------------------------------------------------
// Building it
// ---------------------------------------------------------------------------

static void build_part(lv_obj_t *container, int index, const char *name) {
	part_t *part = &parts[index];
	part->row = lv_obj_create(container);
	settingsrow_plain(part->row);
	lv_obj_set_flex_flow(part->row, LV_FLEX_FLOW_COLUMN);
	settingsrow_name(part->row, name);

	part->value = settingsrow_line(part->row, "");
	lv_obj_set_width(part->value, LV_SIZE_CONTENT);
	lv_obj_set_style_pad_right(part->value, BOLT_ROOM, 0);
	part->bolt = lv_image_create(part->value);
	lv_image_set_src(part->bolt, &icon_airpods_charge);
	lv_obj_add_style(part->bolt, &theme_style_icon, 0);
	lv_obj_align(part->bolt, LV_ALIGN_RIGHT_MID, BOLT_ROOM, 0);

	part->bar = lv_bar_create(part->row);
	dialog_bar(part->bar);
	lv_obj_set_height(part->bar, 4);
	lv_obj_set_style_margin_top(part->bar, 4, 0);
}

static void build_hold_page(gui_config_t *cfg) {
	hold_screen = lv_obj_create(NULL);
	lv_obj_add_style(hold_screen, &theme_style_screen, 0);

	lv_obj_t *container = settingsrow_page(hold_screen, cfg, "airpods_press_and_hold");

	lv_obj_t *hint = lv_label_create(container);
	lv_label_set_text(hint, tr("airpods_stem_note"));
	lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(hint, lv_pct(100));
	lv_obj_add_style(hint, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(hint, fonts_metro_line(), 0);
	lv_obj_set_style_margin_bottom(hint, 6, 0);

	// Written out rather than looped over a table of names: the tool that keeps
	// the language files honest follows literals into the function that
	// translates them, and a name reaching it through an array is a name that
	// silently never gets a line in any of them. Same order as HOLD_BITS.
	settingsrow_toggle(container, "airpods_noise_cancellation", &hold_switches[0], hold_toggled_cb);
	settingsrow_toggle(container, "airpods_transparency", &hold_switches[1], hold_toggled_cb);
	settingsrow_toggle(container, "airpods_adaptive", &hold_switches[2], hold_toggled_cb);

	switcher_attach_back_gesture(hold_screen);
}

void airpodspage_init(gui_config_t *cfg) {
	lv_obj_t *container = settingsrow_page(airpodspage_screen, cfg, "airpods");

	note = lv_label_create(container);
	lv_obj_set_width(note, lv_pct(100));
	lv_obj_add_style(note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(note, fonts_metro_line(), 0);

	build_part(container, PART_LEFT, "left");
	build_part(container, PART_RIGHT, "right");
	build_part(container, PART_CASE, "airpods_case");
	build_part(container, PART_SINGLE, "ebookbar_bar_show_battery");

	mode_rows[0] = settingsrow_action(container, "airpods_noise_cancellation", mode_clicked_cb, (void *)MODES[0]);
	mode_rows[1] = settingsrow_action(container, "airpods_transparency", mode_clicked_cb, (void *)MODES[1]);
	mode_rows[2] = settingsrow_action(container, "airpods_adaptive", mode_clicked_cb, (void *)MODES[2]);
	for (int i = 0; i < MODE_COUNT; i++) {
		mode_ticks[i] = settingsrow_check(mode_rows[i]);
	}
	lv_obj_set_style_margin_top(mode_rows[0], GROUP_GAP, 0);

	build_hold_page(cfg);
	hold_row = settingsrow_action(container, "airpods_press_and_hold", open_hold_cb, NULL);
	lv_obj_set_style_margin_top(hold_row, GROUP_GAP, 0);

	lv_obj_add_event_cb(airpodspage_screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(hold_screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	// The press-and-hold page follows the same session, so it keeps the same
	// tick.
	pagetimer_bind(lv_timer_create(poll_cb, POLL_MS, NULL), airpodspage_screen, hold_screen);
	switcher_attach_back_gesture(airpodspage_screen);
}
