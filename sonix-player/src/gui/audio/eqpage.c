#include "eqpage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "lvgl/src/misc/lv_area_private.h" // lv_area_intersect()
#include "src/gui/audio/eqsettings.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/audio/eq.h"
#include "src/system/bluetooth/bluetooth.h"
#include "src/system/core/lang.h"

#define STRIP_HEIGHT 56
#define WORD_GAP 24
#define WORD_MAX 300 // a preset's name wider than this ends in dots

// The board, as wide as the screen: a column to a band, its value at the top,
// its frequency at the foot and the curve between them, where a pixel is a
// tenth of a dB.
#define COLUMN 48
#define VALUE_TOP 8
#define PLOT_TOP 38
#define PLOT_HEIGHT 264
#define FREQ_TOP (PLOT_TOP + PLOT_HEIGHT + 6)
#define BOARD_HEIGHT (FREQ_TOP + 30)
#define HANDLE 24
#define CURVE_WIDTH 4
#define STEP_X (COLUMN / EQ_CURVE_STEPS) // pixels between two points of the curve

#define RING 56
// How far a finger moves before a press on the board is a drag.
#define DRAG_SLOP 4

static struct {
	lv_obj_t *screen;
	lv_obj_t *enable_sw;
	lv_obj_t *reset_btn;
	lv_obj_t *strip;
	lv_obj_t *lit; // the word of the preset in use, NULL for none
	lv_obj_t *board;
	lv_obj_t *band_row;
	lv_obj_t *band_value;
	lv_obj_t *band_freq;
	lv_obj_t *band_btns[3];
	lv_obj_t *width_pills[EQ_WIDTHS];
	lv_obj_t *headroom;
	lv_obj_t *own_sw;

	int selected;
	bool pressing;
	bool dragging;
	lv_point_t press_at;
	int press_value;
} eq;

// The curve. Each band's part of it is kept, so that moving one band works out
// that one again and no other; and the line is kept as a mask, so that only the
// columns it moved in are traced and drawn again.
static int16_t part[EQ_BANDS][EQ_CURVE_POINTS];
static int sum[EQ_CURVE_POINTS];   // thousandths of a dB
static int shown[EQ_CURVE_POINTS]; // the same when the line was last traced there
static lv_draw_buf_t *mask;		   // there only while the page is on screen
static struct {
	int top, bottom;
} traced[EQ_BANDS]; // the rows of the mask the line is in, column by column

// ---------------------------------------------------------------------------
// Numbers
// ---------------------------------------------------------------------------

// "3,5", "-12", "0": a band's value above it. The decimal comma follows the
// Italian base interface, as on the parametric's page.
static void short_db(int tenths, char *out, size_t size) {
	int a = abs(tenths);
	const char *sign = tenths < 0 ? "-" : "";
	if (a % 10 == 0) {
		snprintf(out, size, "%s%d", sign, a / 10);
	} else {
		snprintf(out, size, "%s%d,%d", sign, a / 10, a % 10);
	}
}

static void long_db(int tenths, char *out, size_t size) {
	int a = abs(tenths);
	const char *sign = tenths < 0 ? "-" : (tenths > 0 ? "+" : "");
	snprintf(out, size, "%s%d,%d dB", sign, a / 10, a % 10);
}

static void freq_text(int hz, const char *kilo, const char *plain, char *out, size_t size) {
	snprintf(out, size, "%d%s", hz >= 1000 ? hz / 1000 : hz, hz >= 1000 ? kilo : plain);
}

// ---------------------------------------------------------------------------
// The curve
// ---------------------------------------------------------------------------

static void part_update(int band) {
	int16_t now[EQ_CURVE_POINTS];
	eq_band_curve(band, now);
	for (int i = 0; i < EQ_CURVE_POINTS; i++) {
		sum[i] += now[i] - part[band][i];
	}
	memcpy(part[band], now, sizeof(now));
}

// How far down the mask a point is, in 1/256 of a pixel.
static int curve_y(int point) { return PLOT_HEIGHT / 2 * 256 - sum[point] * 256 / 100; }

// The line through one column of the mask, its edges smoothed by the distance
// to it. The old one is wiped out first.
static void trace(int column) {
	uint32_t stride = mask->header.stride;
	uint8_t *corner = mask->data + column * COLUMN;
	for (int y = traced[column].top; y <= traced[column].bottom; y++) {
		memset(corner + y * stride, 0, COLUMN);
	}
	int top = PLOT_HEIGHT, bottom = -1;
	for (int x = 0; x < COLUMN; x++) {
		int point = column * EQ_CURVE_STEPS + x / STEP_X;
		int from = curve_y(point), rise = curve_y(point + 1) - from;
		int middle = from + rise * (2 * (x % STEP_X) + 1) / (2 * STEP_X);
		int slope = rise / STEP_X;
		int along = lv_sqrt32((uint32_t)(256 * 256 + slope * slope)); // a slanting line is taller in a column
		int reach = (CURVE_WIDTH + 1) * along / 2;
		int a = LV_MAX((middle - reach) >> 8, 0), b = LV_MIN((middle + reach) >> 8, PLOT_HEIGHT - 1);
		for (int y = a; y <= b; y++) {
			int cover = (reach - LV_ABS(y * 256 + 128 - middle)) * 256 / along;
			if (cover > 0) {
				corner[y * stride + x] = (uint8_t)LV_MIN(cover, 255);
			}
		}
		if (a <= b) {
			top = LV_MIN(top, a);
			bottom = LV_MAX(bottom, b);
		}
	}
	traced[column].top = top;
	traced[column].bottom = bottom;
	memcpy(shown + column * EQ_CURVE_STEPS, sum + column * EQ_CURVE_STEPS, EQ_CURVE_STEPS * sizeof(int));
}

// Whether the line has moved in a column by more than an eighth of a pixel since
// it was traced: a band reaches everywhere, but hardly.
static bool moved(int column) {
	for (int i = column * EQ_CURVE_STEPS; i < (column + 1) * EQ_CURVE_STEPS; i++) {
		if (abs(sum[i] - shown[i]) > 12) {
			return true;
		}
	}
	return false;
}

static void mask_free(void) {
	if (mask) {
		lv_draw_buf_destroy(mask);
		mask = NULL;
	}
}

static void mask_create(void) {
	mask = lv_draw_buf_create(EQ_BANDS * COLUMN, PLOT_HEIGHT, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
	if (!mask) {
		return;
	}
	lv_draw_buf_clear(mask, NULL);
	for (int i = 0; i < EQ_BANDS; i++) {
		traced[i].top = 0;
		traced[i].bottom = -1;
		trace(i);
	}
}

static void mask_away_cb(void *unused) {
	(void)unused;
	if (lv_screen_active() != eq.screen) {
		mask_free();
	}
}

// ---------------------------------------------------------------------------
// The board
// ---------------------------------------------------------------------------

static int handle_top(int band) { return PLOT_TOP + PLOT_HEIGHT / 2 - eq_get_band_tenths(band) - HANDLE / 2; }

static void redraw(int x, int y, int w, int h) {
	lv_area_t at;
	lv_obj_get_coords(eq.board, &at);
	lv_area_t area = {at.x1 + x, at.y1 + y, at.x1 + x + w - 1, at.y1 + y + h - 1};
	lv_obj_invalidate_area(eq.board, &area);
}

// A step of a drag draws ten small areas, each of which has almost nothing of
// the board in it.
static bool wanted(const lv_layer_t *layer, const lv_area_t *area) {
	lv_area_t common;
	return lv_area_intersect(&common, &layer->_clip_area, area);
}

static void block(lv_layer_t *layer, int x, int y, int w, int h, lv_color_t color) {
	lv_draw_rect_dsc_t dsc;
	lv_draw_rect_dsc_init(&dsc);
	dsc.bg_color = color;
	lv_area_t area = {x, y, x + w - 1, y + h - 1};
	if (wanted(layer, &area)) {
		lv_draw_rect(layer, &dsc, &area);
	}
}

static void number(lv_layer_t *layer, lv_draw_label_dsc_t *dsc, const char *text, int x, int y) {
	lv_area_t area = {x, y, x + COLUMN - 1, y + lv_font_get_line_height(dsc->font) - 1};
	if (wanted(layer, &area)) {
		dsc->text = text;
		lv_draw_label(layer, dsc, &area);
	}
}

static void board_draw_cb(lv_event_t *e) {
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t at;
	lv_obj_get_coords(eq.board, &at);
	bool on = eq_get_enabled();
	int plot = at.y1 + PLOT_TOP;

	if (on) {
		block(layer, at.x1 + eq.selected * COLUMN, at.y1, COLUMN, BOARD_HEIGHT, lv_color_hex(0x212121));
	}
	block(layer, at.x1, plot + PLOT_HEIGHT / 2 - 1, EQ_BANDS * COLUMN, 2, lv_color_hex(0x444444));

	// The page on its way in or out is drawn while it is not on screen.
	if (!mask) {
		mask_create();
		lv_async_call(mask_away_cb, NULL);
	}
	if (mask) {
		lv_draw_image_dsc_t line;
		lv_draw_image_dsc_init(&line);
		line.src = mask;
		line.recolor = on ? theme()->accent : PIVOTHEAD_QUIET;
		lv_area_t area = {at.x1, plot, at.x1 + EQ_BANDS * COLUMN - 1, plot + PLOT_HEIGHT - 1};
		if (wanted(layer, &area)) {
			lv_draw_image(layer, &line, &area);
		}
	}

	lv_draw_label_dsc_t text;
	lv_draw_label_dsc_init(&text);
	text.font = fonts_metro(false);
	text.align = LV_TEXT_ALIGN_CENTER;
	text.text_local = true;
	for (int i = 0; i < EQ_BANDS; i++) {
		int x = at.x1 + i * COLUMN;
		block(layer, x + (COLUMN - HANDLE) / 2, at.y1 + handle_top(i), HANDLE, HANDLE, on ? lv_color_white() : PIVOTHEAD_QUIET);

		char written[16];
		text.color = !on ? PIVOTHEAD_QUIET : i == eq.selected ? theme()->text_primary : theme()->text_secondary;
		short_db(eq_get_band_tenths(i), written, sizeof(written));
		number(layer, &text, written, x, at.y1 + VALUE_TOP);
		freq_text(eq_band_freq[i], "k", "", written, sizeof(written));
		number(layer, &text, written, x, at.y1 + FREQ_TOP);
	}
}

// ---------------------------------------------------------------------------
// The presets
// ---------------------------------------------------------------------------

// The ready-made ones stand first; a word of the user's keeps its own.
static const char *word_preset(lv_obj_t *word) {
	int index = lv_obj_get_index(word);
	return index < EQ_DEFAULT_PRESET_COUNT ? EQ_DEFAULT_PRESETS[index].name : lv_obj_get_user_data(word);
}

static void light_preset(void) {
	const char *now = eq_preset_current();
	if (eq.lit ? strcasecmp(word_preset(eq.lit), now) == 0 : !now[0]) {
		return;
	}
	if (eq.lit) {
		lv_obj_set_style_text_color(eq.lit, PIVOTHEAD_QUIET, 0);
		eq.lit = NULL;
	}
	for (uint32_t i = 0; now[0] && i < lv_obj_get_child_count(eq.strip); i++) {
		lv_obj_t *word = lv_obj_get_child(eq.strip, (int32_t)i);
		if (strcasecmp(word_preset(word), now) == 0) { // the card keeps a file's first spelling
			lv_obj_set_style_text_color(word, theme()->text_primary, 0);
			eq.lit = word;
			break;
		}
	}
}

static void preset_cb(lv_event_t *e) {
	if (!eq_get_enabled() || switcher_back_drag_active()) {
		return;
	}
	lv_obj_t *word = lv_event_get_current_target(e);
	const char *preset = word_preset(word);
	if (preset[0] != '/') {
		eq_apply_preset(&EQ_DEFAULT_PRESETS[lv_obj_get_index(word)]);
	} else if (!eq_preset_load(preset + 1)) {
		gui_notify_popup("cannot_load_the_preset");
	}
	eqpage_refresh();
	lv_obj_scroll_to_view(word, LV_ANIM_ON);
}

static lv_obj_t *add_word(void) {
	lv_obj_t *word = lv_label_create(eq.strip);
	lv_obj_set_style_text_font(word, fonts_metro_line(), 0);
	lv_obj_set_style_text_color(word, PIVOTHEAD_QUIET, 0);
	lv_obj_set_style_max_width(word, WORD_MAX, 0);
	lv_obj_set_clickable(word, true);
	lv_obj_set_event_bubble(word, true); // a swipe may start on it
	lv_obj_set_ext_click_area(word, WORD_GAP / 2);
	lv_obj_add_event_cb(word, preset_cb, LV_EVENT_CLICKED, NULL);
	return word;
}

static void word_deleted_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); }

static bool add_own(const char *name, void *unused) {
	(void)unused;
	size_t size = strlen(name) + 2;
	char *preset = malloc(size);
	if (!preset) {
		return false;
	}
	snprintf(preset, size, "/%s", name);
	lv_obj_t *word = add_word();
	lv_label_set_long_mode(word, LV_LABEL_LONG_DOT);
	lv_obj_set_height(word, lv_font_get_line_height(fonts_metro_line()));
	lv_label_set_text(word, name);
	lv_obj_set_user_data(word, preset);
	lv_obj_add_event_cb(word, word_deleted_cb, LV_EVENT_DELETE, preset);
	return true;
}

// Read again every time the page comes on screen, like the page behind the
// button: a preset may have been saved or deleted, or the card changed.
static void build_words(void) {
	eq.lit = NULL;
	lv_obj_clean(eq.strip);
	lv_obj_set_scroll_dir(eq.strip, LV_DIR_HOR); // it was left by a swipe from the edge
	for (int i = 0; i < EQ_DEFAULT_PRESET_COUNT; i++) {
		settingsrow_set_name(add_word(), EQ_DEFAULT_PRESETS[i].name);
	}
	eq_preset_for_each(add_own, NULL);
	light_preset();
	lv_obj_update_layout(eq.strip);
	if (eq.lit) {
		lv_obj_scroll_to_view(eq.lit, LV_ANIM_OFF);
	}
}

// A press at the edge of the screen is a swipe back, wherever the words have
// been scrolled to. Elsewhere it is one only while they are at their beginning:
// a quick finger has gone far enough for it before the scroll sets in.
static void strip_pressed_cb(lv_event_t *e) {
	(void)e;
	lv_point_t at;
	lv_indev_get_point(lv_indev_active(), &at);
	bool edge = at.x < SETTINGSROW_LEFT;
	lv_obj_set_scroll_dir(eq.strip, edge ? LV_DIR_NONE : LV_DIR_HOR);
	if (!edge && lv_obj_get_scroll_left(eq.strip) > 0) {
		switcher_back_drag_drop();
	}
}

// ---------------------------------------------------------------------------
// Which output it is for
// ---------------------------------------------------------------------------

// The three main pages and the one of a parametric band.
static lv_obj_t *output_lines[4];

// The name of a Bluetooth device, or only "Bluetooth" for one that has none: its
// address is no name.
static void output_name(const char *id, char *out, size_t size) {
	if (strcmp(id, EQ_OUTPUT_JACK) == 0) {
		snprintf(out, size, "%s", tr("musicsettings_volume_limit_phones"));
		return;
	}
	if (strcmp(id, EQ_OUTPUT_USB) == 0) {
		snprintf(out, size, "%s", tr("musicsettings_volume_limit_usb"));
		return;
	}
	snprintf(out, size, "%s", tr("bluetooth"));
	bt_device_t paired[BT_MAX_DEVICES];
	int count = bluetooth_get_paired(paired, BT_MAX_DEVICES);
	for (int i = 0; i < count; i++) {
		if (strcasecmp(paired[i].mac, id) == 0 && paired[i].name[0] && strcasecmp(paired[i].name, id) != 0) {
			snprintf(out, size, "%s", paired[i].name);
		}
	}
}

void eqpage_paint_outputs(void) {
	char id[EQ_OUTPUT_ID_MAX], name[BT_NAME_MAX + 64], text[BT_NAME_MAX + 128];
	eq_output_now(id);
	bool shown = eq_output_own() && id[0];
	if (shown) {
		output_name(id, name, sizeof(name));
		snprintf(text, sizeof(text), tr("eq_output"), name);
	}
	for (size_t i = 0; i < sizeof(output_lines) / sizeof(output_lines[0]) && output_lines[i]; i++) {
		lv_obj_set_hidden(output_lines[i], !shown);
		if (shown) {
			lv_label_set_text(output_lines[i], text);
		}
	}
}

void eqpage_add_output_line(lv_obj_t *parent) {
	size_t i = 0;
	while (output_lines[i]) {
		i++;
	}
	lv_obj_t *line = output_lines[i] = lv_label_create(parent);
	lv_obj_add_style(line, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(line, fonts_metro_line(), 0);
	lv_label_set_long_mode(line, LV_LABEL_LONG_DOT);
	lv_obj_set_size(line, lv_pct(100), lv_font_get_line_height(fonts_metro_line()));
	eqpage_paint_outputs();
}

static void output_changed_cb(void *unused) {
	(void)unused;
	eq_save();
	eqpage_paint_outputs();
	lv_obj_t *page = lv_screen_active();
	for (size_t i = 0; i < sizeof(output_lines) / sizeof(output_lines[0]) && output_lines[i]; i++) {
		if (lv_obj_get_screen(output_lines[i]) != page) {
			continue;
		}
		// What the finger was moving belongs to the output before this one.
		for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
			if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
				lv_indev_wait_release(indev);
			}
		}
	}
	eq_output_seen();
	lv_obj_send_event(page, LV_EVENT_REFRESH, NULL);
}

// On the playback thread, or on this one.
static void output_changed(void) {
	if (!gui_post(output_changed_cb, NULL)) {
		eq_output_seen();
	}
}

static void own_cb(lv_event_t *e) {
	(void)e;
	eq_output_set_own(lv_obj_has_state(eq.own_sw, LV_STATE_CHECKED));
	// The line comes or goes at the top of the page; the switch stays under the finger.
	lv_area_t before, after;
	lv_obj_get_coords(eq.own_sw, &before);
	eqpage_paint_outputs();
	lv_obj_update_layout(eq.screen);
	lv_obj_get_coords(eq.own_sw, &after);
	lv_obj_scroll_by_bounded(lv_obj_get_parent(eq.board), 0, before.y1 - after.y1, LV_ANIM_OFF);
}

// ---------------------------------------------------------------------------
// The chosen band and the rest
// ---------------------------------------------------------------------------

static void paint_band_value(void) {
	char text[24];
	long_db(eq_get_band_tenths(eq.selected), text, sizeof(text));
	lv_label_set_text(eq.band_value, text);
}

static void paint_band_row(void) {
	paint_band_value();
	char text[24];
	freq_text(eq_band_freq[eq.selected], " kHz", " Hz", text, sizeof(text));
	lv_label_set_text(eq.band_freq, text);
}

static void paint_headroom(void) {
	int tenths = eq_get_enabled() ? eq_auto_headroom_tenths() : 0;
	if (tenths >= 0) {
		lv_obj_set_hidden(eq.headroom, true);
		return;
	}
	char db[20], text[160];
	snprintf(db, sizeof(db), "%d,%d dB", -tenths / 10, -tenths % 10);
	snprintf(text, sizeof(text), tr("eq_headroom_note"), db);
	lv_label_set_text(eq.headroom, text);
	lv_obj_set_hidden(eq.headroom, false);
}

static void set_controls_enabled(bool on) {
	lv_obj_set_clickable(eq.board, on);
	for (int i = 0; i < 3; i++) {
		lv_obj_set_state(eq.band_btns[i], LV_STATE_DISABLED, !on);
	}
	lv_obj_set_style_opa(eq.strip, on ? LV_OPA_COVER : LV_OPA_50, 0);
	lv_obj_set_style_opa(eq.band_row, on ? LV_OPA_COVER : LV_OPA_50, 0);
	lv_obj_set_clickable(eq.reset_btn, on);
	lv_obj_set_style_opa(eq.reset_btn, on ? LV_OPA_COVER : LV_OPA_40, 0);
}

// The chosen band was `was` before: what that moves on the page.
static void band_changed(int was) {
	int band = eq.selected, now = handle_top(band);
	int old = now + eq_get_band_tenths(band) - was;
	redraw(band * COLUMN, VALUE_TOP, COLUMN, PLOT_TOP - VALUE_TOP);
	redraw(band * COLUMN + (COLUMN - HANDLE) / 2, LV_MIN(old, now), HANDLE, LV_ABS(old - now) + HANDLE);

	part_update(band);
	for (int i = 0; mask && i < EQ_BANDS; i++) {
		if (!moved(i)) {
			continue;
		}
		int top = traced[i].top, bottom = traced[i].bottom;
		trace(i);
		top = LV_MIN(top, traced[i].top);
		bottom = LV_MAX(bottom, traced[i].bottom);
		if (top <= bottom) {
			redraw(i * COLUMN, PLOT_TOP + top, COLUMN, bottom - top + 1);
		}
	}
	paint_band_value();
	light_preset();
}

// After a change is finished: the file, and what is worked out from all ten.
static void settled(void) {
	eq_save();
	paint_headroom();
}

static void select_band(int band) {
	if (band == eq.selected) {
		return;
	}
	redraw(eq.selected * COLUMN, 0, COLUMN, BOARD_HEIGHT);
	redraw(band * COLUMN, 0, COLUMN, BOARD_HEIGHT);
	eq.selected = band;
	paint_band_row();
}

void eqpage_refresh(void) {
	if (!eq.screen) {
		return;
	}
	bool on = eq_get_enabled();
	lv_obj_set_state(eq.enable_sw, LV_STATE_CHECKED, on);
	set_controls_enabled(on);
	for (int i = 0; i < EQ_WIDTHS; i++) {
		settingsrow_pill_active(eq.width_pills[i], eq_get_width() == i);
	}
	for (int i = 0; i < EQ_BANDS; i++) {
		part_update(i);
	}
	for (int i = 0; mask && i < EQ_BANDS; i++) {
		trace(i);
	}
	lv_obj_invalidate(eq.board);
	light_preset();
	paint_band_row();
	paint_headroom();
}

// ---------------------------------------------------------------------------
// Touch
// ---------------------------------------------------------------------------

// Up and down moves the band; clearly sideways is the page's swipe back.
static void board_cb(lv_event_t *e) {
	lv_event_code_t code = lv_event_get_code(e);
	lv_indev_t *indev = lv_indev_active();
	if (!indev || !eq_get_enabled()) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);

	if (code == LV_EVENT_PRESSED) {
		lv_area_t at;
		lv_obj_get_coords(eq.board, &at);
		select_band(LV_CLAMP(0, (p.x - at.x1) / COLUMN, EQ_BANDS - 1));
		eq.pressing = true;
		eq.dragging = false;
		eq.press_at = p;
		eq.press_value = eq_get_band_tenths(eq.selected);
	} else if (code == LV_EVENT_PRESSING && eq.pressing) {
		int dy = p.y - eq.press_at.y;
		if (!eq.dragging) {
			if (switcher_back_drag_active()) {
				eq.pressing = false;
				return;
			}
			if (abs(dy) < DRAG_SLOP || abs(dy) < abs(p.x - eq.press_at.x)) {
				return;
			}
			eq.dragging = true;
			switcher_back_drag_drop();
		}
		int before = eq_get_band_tenths(eq.selected);
		eq_set_band_tenths(eq.selected, eq.press_value - dy);
		if (eq_get_band_tenths(eq.selected) != before) {
			band_changed(before);
		}
	} else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		if (eq.pressing && eq.dragging) {
			settled();
		}
		eq.pressing = false;
		eq.dragging = false;
	}
}

static void step_cb(lv_event_t *e) {
	if (!eq_get_enabled()) {
		return;
	}
	int step = (int)(intptr_t)lv_event_get_user_data(e);
	int before = eq_get_band_tenths(eq.selected);
	eq_set_band_tenths(eq.selected, step == 0 ? 0 : before + step);
	if (eq_get_band_tenths(eq.selected) != before) {
		band_changed(before);
		settled();
	}
}

static void enable_cb(lv_event_t *e) {
	(void)e;
	eq_set_enabled(lv_obj_has_state(eq.enable_sw, LV_STATE_CHECKED));
	eqpage_refresh();
}

static void width_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	eq_set_width((int)(intptr_t)lv_event_get_user_data(e));
	eqpage_refresh();
}

static void reset_action(void *user) {
	(void)user;
	eq_reset();
	eqpage_refresh();
}

static void reset_cb(lv_event_t *e) {
	(void)e;
	confirm_show("musicsettings_reset_the_equaliser", "musicsettings_eq_reset_confirm_note", "reset", reset_action, NULL);
}

static void presets_cb(lv_event_t *e) {
	(void)e;
	eqsettings_open();
}

static void screen_loaded_cb(lv_event_t *e) {
	(void)e;
	eqpage_paint_outputs();
	build_words();
	eqpage_refresh();
}

// Something outside the page has changed what it shows.
static void screen_refresh_cb(lv_event_t *e) {
	(void)e;
	confirm_withdraw(reset_action);
	eqpage_refresh();
	if (eq.lit) {
		lv_obj_scroll_to_view(eq.lit, LV_ANIM_ON);
	}
}

static void screen_unloaded_cb(lv_event_t *e) {
	(void)e;
	mask_free();
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

static void build_strip(lv_obj_t *container) {
	eq.strip = lv_obj_create(container);
	lv_obj_remove_style_all(eq.strip);
	lv_obj_set_size(eq.strip, EQ_BANDS * COLUMN, STRIP_HEIGHT);
	lv_obj_set_flex_flow(eq.strip, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(eq.strip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_hor(eq.strip, SETTINGSROW_LEFT, 0);
	lv_obj_set_style_pad_column(eq.strip, WORD_GAP, 0);
	lv_obj_set_scroll_dir(eq.strip, LV_DIR_HOR);
	lv_obj_set_scrollbar_mode(eq.strip, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_scroll_elastic(eq.strip, false);
	switcher_attach_back_gesture(eq.strip);
	lv_obj_add_event_cb(eq.strip, strip_pressed_cb, LV_EVENT_PRESSED, NULL); // after the gesture's own
}

static void build_board(lv_obj_t *container) {
	eq.board = lv_obj_create(container);
	lv_obj_remove_style_all(eq.board);
	lv_obj_set_size(eq.board, EQ_BANDS * COLUMN, BOARD_HEIGHT);
	lv_obj_set_scrollable(eq.board, false);
	lv_obj_set_scroll_chain_hor(eq.board, false);
	lv_obj_set_scroll_chain_ver(eq.board, false);
	lv_obj_add_event_cb(eq.board, board_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	static const lv_event_code_t codes[] = {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST};
	for (int i = 0; i < 4; i++) {
		lv_obj_add_event_cb(eq.board, board_cb, codes[i], NULL);
	}
	switcher_attach_back_gesture(eq.board);
}

static lv_obj_t *ring(const lv_image_dsc_t *glyph, int step) {
	lv_obj_t *b = lv_button_create(eq.band_row);
	lv_obj_remove_style_all(b);
	lv_obj_set_size(b, RING, RING);
	lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(b, 4, 0);
	lv_obj_set_style_border_color(b, lv_color_white(), 0);
	lv_obj_set_style_opa(b, LV_OPA_50, LV_STATE_PRESSED);
	lv_obj_add_event_cb(b, step_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)step);
	if (step != 0) {
		// Held, it keeps stepping.
		lv_obj_add_event_cb(b, step_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)step);
	}
	lv_obj_t *icon = lv_image_create(b);
	lv_image_set_src(icon, glyph);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_center(icon);
	return b;
}

static void build_band_row(lv_obj_t *container) {
	eq.band_row = lv_obj_create(container);
	settingsrow_plain(eq.band_row);
	lv_obj_set_style_pad_column(eq.band_row, 8, 0);
	lv_obj_set_flex_flow(eq.band_row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(eq.band_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	lv_obj_t *text = lv_obj_create(eq.band_row);
	lv_obj_remove_style_all(text);
	lv_obj_set_flex_grow(text, 1);
	lv_obj_set_height(text, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_clickable(text, false);

	eq.band_value = lv_label_create(text);
	lv_obj_add_style(eq.band_value, &theme_style_text, 0);
	lv_obj_set_style_text_font(eq.band_value, fonts_metro_heading_least(), 0);
	eq.band_freq = lv_label_create(text);
	lv_obj_add_style(eq.band_freq, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(eq.band_freq, fonts_metro_line(), 0);

	eq.band_btns[0] = ring(&icon_minus, -EQ_STEP_TENTHS);
	eq.band_btns[1] = ring(&icon_plus, EQ_STEP_TENTHS);
	eq.band_btns[2] = ring(&icon_reset, 0);
}

static lv_obj_t *note(lv_obj_t *parent, const char *text) {
	lv_obj_t *l = lv_label_create(parent);
	lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(l, lv_pct(100));
	lv_obj_add_style(l, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(l, fonts_metro_line(), 0);
	if (text) {
		lv_label_set_text(l, tr(text));
	}
	return l;
}

void eqpage_init(gui_config_t *cfg) {
	eq.selected = 5;
	eqsettings_set_reload_cb(eqpage_refresh);

	eq.screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(eq.screen, cfg, "equaliser");
	settingsrow_title_corner_slots(settingsrow_page_title(eq.screen), cfg, 2);

	// The strip and the board are wider than the rows.
	lv_obj_set_scroll_dir(container, LV_DIR_VER);
	lv_obj_set_style_pad_top(container, 0, 0);

	eqpage_add_output_line(container);
	build_strip(container);
	build_board(container);
	build_band_row(container);
	settingsrow_toggle(container, "on", &eq.enable_sw, enable_cb);

	lv_obj_t *pills = NULL;
	settingsrow_pills(container, "eq_width", &pills);
	static const char *const WIDTH_KEYS[EQ_WIDTHS] = {"eq_width_wide", "eq_width_normal", "eq_width_narrow"};
	for (int i = 0; i < EQ_WIDTHS; i++) {
		eq.width_pills[i] = settingsrow_pill(pills, WIDTH_KEYS[i], i, width_cb);
	}
	note(container, "eq_width_note");

	eq.headroom = note(container, NULL);
	note(container, "eq_page_note");

	settingsrow_toggle(container, "eq_own", &eq.own_sw, own_cb);
	lv_obj_set_state(eq.own_sw, LV_STATE_CHECKED, eq_output_own());
	note(container, "eq_own_note");
	eq_output_set_cb(output_changed);

	eq.reset_btn = metrolist_button(eq.screen, cfg, 0, &icon_reset, reset_cb);
	metrolist_button(eq.screen, cfg, 1, &icon_music_settings, presets_cb);

	eqpage_refresh();
	lv_obj_add_event_cb(eq.screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(eq.screen, screen_refresh_cb, LV_EVENT_REFRESH, NULL);
	lv_obj_add_event_cb(eq.screen, screen_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
	switcher_attach_back_gesture(eq.screen);
	theme_register_refresh(eqpage_refresh);
}

lv_obj_t *eqpage_screen(void) { return eq.screen; }
