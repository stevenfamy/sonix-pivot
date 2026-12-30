#include "stopwatch.h"

#include <time.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/stopwatchtime.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"

lv_obj_t *stopwatch_screen;

// Three refreshes of the panel. At an even 50 ms the last digit would go back
// and forth between the same two figures.
#define TICK_MS 48

#define DIGITS_MIDDLE 231 // the line the digits are centred on, whatever their size
#define DIGITS_GAP 2	  // before the point
#define CELLS 14		  // "1000:00:00.00" and one to spare

#define LAPS_TOP 350
#define LAPS_HEIGHT 272 // half a row at the end says that there are more
#define LAP_ROW 50
#define LAP_ROWS (LAPS_HEIGHT / LAP_ROW + 2)
#define LAP_TIME_X 59

#define RING 80
#define RING_WIDTH 4
#define RINGS_TOP 632 // of the area that takes the touch, the ring 10 below it
#define RINGS_PITCH 151

static stopwatch_t watch;
static uint64_t lap_pressed_at;

static pivothead_t head;
static lv_timer_t *display_timer;

// A digit has a place of its own, as wide as the widest of them, for in this
// face they are not equally wide. It also is all that is drawn again when it
// changes.
static struct {
	lv_obj_t *label;
	char shown;
} cells[CELLS];

static lv_obj_t *lap_button, *lap_word, *toggle_icon, *toggle_word, *reset_button, *reset_word;
static lv_obj_t *lap_heading, *total_heading, *list, *list_body;
static struct {
	lv_obj_t *row, *number, *time, *total;
	int lap; // the first is 0, -1 for none
} rows[LAP_ROWS];

static uint64_t now_ms(void) {
	struct timespec ts = {0};
#ifdef CLOCK_BOOTTIME
	if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0)
#endif
		clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (unsigned long)ts.tv_nsec / 1000000;
}

// ---------------------------------------------------------------------------
// the time
// ---------------------------------------------------------------------------

static int char_width(const lv_font_t *font, char c, bool natural) {
	if (natural || c < '0' || c > '9') return lv_font_get_glyph_width(font, (uint32_t)c, 0);
	int widest = 0;
	for (char digit = '0'; digit <= '9'; digit++) widest = LV_MAX(widest, lv_font_get_glyph_width(font, (uint32_t)digit, 0));
	return widest;
}

// Puts the cells where this text needs them, in the largest size that has room.
static void lay_out(const char *text, int point) {
	const lv_font_t *const sizes[] = {fonts_metro_number(), fonts_metro_clock(), fonts_metro(true)};
	const lv_font_t *small = fonts_metro_heading_least(), *large = NULL;
	bool one_hour_digit = text[1] == ':';
	int widths[CELLS] = {0}, right = 0;
	for (int size = 0; size < 3; size++) {
		large = sizes[size];
		right = SETTINGSROW_LEFT + DIGITS_GAP;
		for (int i = 0; i < CELLS && text[i]; i++) {
			// The hour alone at the left edge stands there as it is, a 1 with no air before it.
			widths[i] = char_width(i < point ? large : small, text[i], i == 0 && one_hour_digit);
			right += widths[i];
		}
		if (right <= lv_display_get_horizontal_resolution(NULL) - SETTINGSROW_LEFT) break;
	}
	lv_font_glyph_dsc_t zero;
	lv_font_get_glyph_dsc(large, &zero, '0', 0);
	int baseline = DIGITS_MIDDLE + zero.box_h / 2 + zero.ofs_y;
	// The air a round digit has on its left goes over the edge the names stand on.
	int x = SETTINGSROW_LEFT - zero.ofs_x / 2;
	for (int i = 0; i < CELLS; i++) {
		const lv_font_t *font = i < point ? large : small;
		if (i == point) x += DIGITS_GAP;
		lv_obj_set_hidden(cells[i].label, !widths[i]);
		lv_obj_set_style_text_font(cells[i].label, font, 0);
		lv_obj_set_size(cells[i].label, widths[i], lv_font_get_line_height(font));
		lv_obj_set_pos(cells[i].label, x, baseline - (lv_font_get_line_height(font) - font->base_line));
		lv_obj_remove_style(cells[i].label, &theme_style_accent_text, 0);
		lv_obj_remove_style(cells[i].label, &theme_style_text_dim, 0);
		// The hundredths say from afar whether it runs.
		if (i >= point) lv_obj_add_style(cells[i].label, watch.running ? &theme_style_accent_text : &theme_style_text_dim, 0);
		x += widths[i];
	}
}

static void show_time(bool again) {
	static uint64_t laid_out_hours = UINT64_MAX;
	uint64_t time = stopwatch_time(&watch, now_ms());
	char text[CELLS + 1] = "";
	int point = (int)stopwatch_text(time, text, sizeof(text));
	uint64_t hours = time / 360000;
	if (again || hours != laid_out_hours) {
		laid_out_hours = hours;
		lay_out(text, point);
	}
	for (int i = 0; i < CELLS && text[i]; i++) {
		if (cells[i].shown == text[i]) continue;
		cells[i].shown = text[i];
		lv_label_set_text(cells[i].label, (char[]){text[i], '\0'});
	}
}

static void tick_cb(lv_timer_t *timer) {
	(void)timer;
	// Under the player every digit would have the player drawn again.
	if (!player_sheet_is_open()) show_time(false);
}

// ---------------------------------------------------------------------------
// the laps, the newest on top
// ---------------------------------------------------------------------------

static void bind_rows(void) {
	int first = LV_MAX(lv_obj_get_scroll_y(list), 0) / LAP_ROW;
	for (int place = first; place < first + LAP_ROWS; place++) {
		int lap = watch.lap_count - 1 - place;
		// By the lap and not by the place: a new one then only moves the others.
		int slot = ((lap % LAP_ROWS) + LAP_ROWS) % LAP_ROWS;
		lv_obj_set_hidden(rows[slot].row, lap < 0);
		if (lap < 0) {
			rows[slot].lap = -1;
			continue;
		}
		lv_obj_set_y(rows[slot].row, place * LAP_ROW);
		if (rows[slot].lap == lap) continue;
		rows[slot].lap = lap;
		char text[24];
		lv_label_set_text_fmt(rows[slot].number, "%d", lap + 1);
		stopwatch_text(stopwatch_lap_time(&watch, lap), text, sizeof(text));
		lv_label_set_text(rows[slot].time, text);
		stopwatch_text(watch.totals[lap], text, sizeof(text));
		lv_label_set_text(rows[slot].total, text);
	}
}

static void scrolled_cb(lv_event_t *e) {
	(void)e;
	bind_rows();
}

static void show_laps(void) {
	metrolist_set_height(list, list_body, watch.lap_count * LAP_ROW);
	lv_obj_set_hidden(lap_heading, !watch.lap_count);
	lv_obj_set_hidden(total_heading, !watch.lap_count);
	bind_rows();
}

static void build_laps(gui_config_t *cfg) {
	lv_obj_t *none;
	list = metrolist_create(stopwatch_screen, cfg, LAPS_TOP, NULL, scrolled_cb, &list_body, &none);
	lv_obj_set_height(list, LAPS_HEIGHT);

	lv_obj_t **const headings[] = {&lap_heading, &total_heading};
	for (int i = 0; i < 2; i++) {
		lv_obj_t *heading = *headings[i] = lv_label_create(stopwatch_screen);
		lv_obj_add_style(heading, &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(heading, fonts_metro(false), 0);
		lv_obj_align(heading, i ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT, i ? -SETTINGSROW_LEFT : SETTINGSROW_LEFT,
					 LAPS_TOP - 30);
	}

	for (int i = 0; i < LAP_ROWS; i++) {
		lv_obj_t *row = rows[i].row = lv_obj_create(list_body);
		settingsrow_plain(row);
		lv_obj_set_height(row, LAP_ROW);
		lv_obj_set_style_pad_ver(row, 0, 0);
		lv_obj_set_style_text_font(row, fonts_metro_row(), 0);
		rows[i].number = lv_label_create(row);
		rows[i].time = lv_label_create(row);
		lv_obj_set_x(rows[i].time, LAP_TIME_X);
		rows[i].total = lv_label_create(row);
		lv_obj_align(rows[i].total, LV_ALIGN_TOP_RIGHT, 0, 0);
		lv_obj_add_style(rows[i].number, &theme_style_text_dim, 0);
		lv_obj_add_style(rows[i].total, &theme_style_text_dim, 0);
		rows[i].lap = -1;
	}
}

// ---------------------------------------------------------------------------
// the buttons
// ---------------------------------------------------------------------------

static void set_word(lv_obj_t *label, const char *tag) {
	char text[64];
	metro_lower(tr(tag), text, sizeof(text));
	lv_label_set_text(label, text);
}

static void set_enabled(lv_obj_t *button, bool enabled) {
	lv_obj_set_clickable(button, enabled);
	lv_obj_set_style_opa(button, enabled ? LV_OPA_COVER : LV_OPA_40, 0);
}

static void refresh(void) {
	bool begun = watch.running || watch.accumulated_ms;
	set_word(toggle_word, watch.running ? "stopwatch_pause" : begun ? "stopwatch_resume" : "stopwatch_start");
	lv_image_set_src(toggle_icon, watch.running ? &icon_stopwatch_pause : &icon_stopwatch_play);
	set_enabled(lap_button, stopwatch_can_lap(&watch));
	set_enabled(reset_button, begun);
	show_time(true);
	if (watch.running && lv_screen_active() == stopwatch_screen) {
		lv_timer_resume(display_timer);
	} else {
		lv_timer_pause(display_timer);
	}
}

static void toggle_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged()) return;
	stopwatch_toggle(&watch, now_ms());
	refresh();
}

static void reset_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged()) return;
	stopwatch_reset(&watch);
	refresh();
	show_laps();
}

// A lap ends when the finger comes down, though it only counts once it is known
// to be a tap.
static void lap_pressed_cb(lv_event_t *e) {
	(void)e;
	lap_pressed_at = now_ms();
}

static void lap_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged() || !stopwatch_lap(&watch, lap_pressed_at)) return;
	int scrolled = lv_obj_get_scroll_y(list);
	show_laps();
	// Further down the list the laps being read stay where they are, and the new
	// one waits at the top.
	if (scrolled >= LAP_ROW / 2) lv_obj_scroll_to_y(list, scrolled + LAP_ROW, LV_ANIM_OFF);
	if (!stopwatch_can_lap(&watch)) refresh();
}

static lv_obj_t *build_button(int place, const lv_image_dsc_t *icon, lv_event_cb_t clicked, lv_obj_t **icon_out,
							  lv_obj_t **word_out) {
	// The word and the air around both take the touch as well. A little wider than
	// its share of the page, for the longest of the words in large text.
	lv_obj_t *button = lv_button_create(stopwatch_screen);
	settingsrow_plain(button);
	lv_obj_set_style_pad_ver(button, 10, 0);
	lv_obj_set_width(button, RINGS_PITCH + 9);
	lv_obj_align(button, LV_ALIGN_TOP_MID, (place - 1) * RINGS_PITCH, RINGS_TOP);
	lv_obj_set_height(button, 144);
	lv_obj_add_event_cb(button, clicked, LV_EVENT_CLICKED, NULL);

	lv_obj_t *ring = lv_obj_create(button);
	lv_obj_remove_style_all(ring);
	lv_obj_set_size(ring, RING, RING);
	lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(ring, RING_WIDTH, 0);
	lv_obj_set_style_border_color(ring, theme()->text_primary, 0);
	lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);
	lv_obj_set_clickable(ring, false);
	lv_obj_align(ring, LV_ALIGN_TOP_MID, 0, 0);

	lv_obj_t *image = lv_image_create(ring);
	lv_image_set_src(image, icon);
	lv_obj_add_style(image, &theme_style_icon, 0);
	lv_obj_center(image);

	lv_obj_t *word = lv_label_create(button);
	lv_obj_set_style_text_font(word, fonts_metro_line(), 0);
	lv_obj_align(word, LV_ALIGN_TOP_MID, 0, RING + 8);

	if (icon_out) *icon_out = image;
	*word_out = word;
	return button;
}

// ---------------------------------------------------------------------------
// the page
// ---------------------------------------------------------------------------

// Everything with a word in it is written again, in the language of now.
static void loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "stopwatch");
	set_word(lap_word, "stopwatch_lap");
	set_word(reset_word, "reset");
	set_word(lap_heading, "stopwatch_lap");
	set_word(total_heading, "stopwatch_total");
	refresh();
}

static void unload_cb(lv_event_t *e) {
	(void)e;
	lv_timer_pause(display_timer);
}

void stopwatch_init(gui_config_t *cfg) {
	stopwatch_screen = lv_obj_create(NULL);
	lv_obj_add_style(stopwatch_screen, &theme_style_screen, 0);
	lv_obj_set_scrollable(stopwatch_screen, false);

	pivothead_build(&head, stopwatch_screen, cfg, "stopwatch", cfg->screen_width - cfg->padding);
	lv_obj_set_clickable(head.strip, false); // no words on it, and the digits stand there
	player_sheet_attach_drag(head.heading, true);

	for (int i = 0; i < CELLS; i++) {
		lv_obj_t *label = cells[i].label = lv_label_create(stopwatch_screen);
		lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
		lv_obj_add_style(label, &theme_style_text, 0);
		lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
	}
	build_laps(cfg);

	lap_button = build_button(0, &icon_stopwatch_lap, lap_cb, NULL, &lap_word);
	lv_obj_add_event_cb(lap_button, lap_pressed_cb, LV_EVENT_PRESSED, NULL);
	build_button(1, &icon_stopwatch_play, toggle_cb, &toggle_icon, &toggle_word);
	reset_button = build_button(2, &icon_reset, reset_cb, NULL, &reset_word);

	display_timer = lv_timer_create(tick_cb, TICK_MS, NULL);
	power_pause_in_standby(display_timer);
	show_laps();
	loaded_cb(NULL);

	lv_obj_add_event_cb(stopwatch_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(stopwatch_screen, unload_cb, LV_EVENT_SCREEN_UNLOAD_START, NULL);
	switcher_attach_back_gesture(stopwatch_screen);
	player_sheet_attach_drag(stopwatch_screen, true);
}
