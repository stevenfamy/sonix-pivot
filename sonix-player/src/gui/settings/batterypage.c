#include "batterypage.h"

#include <stdio.h>
#include <stdlib.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pagetimer.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/device/batterylog.h"
#include "src/system/device/power.h"
#include "src/system/device/system.h"

#define REFRESH_MS 5000

#define CHART_HEIGHT 190
#define CHART_UNDER 34	// the times, under it
#define CHART_BESIDE 50 // the percentages, right of it
#define COLUMN_PITCH 5
#define COLUMN_WIDTH 4
#define CHART_MAX_SECONDS (48 * 3600)
#define CHART_MIN_SECONDS 3600

static lv_obj_t *page;
static lv_obj_t *row, *row_line;
static lv_obj_t *level_label, *state_label, *left_label, *chart, *heading, *small_print;

enum { SINCE, USED, PLAYING, SCREEN_ON, STANDBY, FACTS };
static lv_obj_t *fact_names[FACTS], *fact_values[FACTS];

// ---------------------------------------------------------------------------
// what it says
// ---------------------------------------------------------------------------

static int level_now(void) {
	const char *text = read_battery_percent();
	return text && text[0] >= '0' && text[0] <= '9' ? atoi(text) : -1;
}

static const char *state_tag(int percent) {
	if (!read_battery_cable()) {
		return "battery_on_battery";
	}
	if (percent >= 100) {
		return "battery_full";
	}
	if (!read_battery_charging()) {
		return "battery_not_charging"; // the DAC page's choice
	}
	return power_charging_held() ? "battery_held" : "battery_charging";
}

// "about 9 h left", in minutes near the end. Nothing where nothing can be said.
static void say_left(const battery_record_t *records, int count, int percent, char *out, size_t size) {
	long seconds = records && !read_battery_cable() ? batterylog_seconds_left(records, count, percent) : -1;
	char text[96] = "";
	if (seconds >= 90 * 60) {
		snprintf(text, sizeof(text), tr("battery_hours_left"), (int)((seconds + 1800) / 3600));
	} else if (seconds >= 0) {
		int tens = (int)((seconds + 300) / 600);
		snprintf(text, sizeof(text), tr("downloads_minutes"), (tens > 0 ? tens : 1) * 10);
	}
	metro_lower(text, out, size);
}

static void say_time(uint32_t seconds, char *out, size_t size) {
	unsigned minutes = seconds / 60;
	if (minutes < 60) {
		snprintf(out, size, "%um", minutes);
	} else {
		snprintf(out, size, "%uh %02um", minutes / 60, minutes % 60);
	}
}

static void say_ago(uint32_t seconds, char *out, size_t size) {
	char time[24];
	say_time(seconds, time, sizeof(time));
	snprintf(out, size, tr("battery_ago"), time);
}

static void fact(int which, const char *name, const char *value) {
	lv_obj_set_hidden(lv_obj_get_parent(fact_names[which]), !name);
	if (name) {
		settingsrow_set_name(fact_names[which], name);
		lv_label_set_text(fact_values[which], value);
	}
}

static void fact_time(int which, const char *name, uint32_t seconds) {
	char text[24];
	say_time(seconds, text, sizeof(text));
	fact(which, name, text);
}

static void facts_refresh(const battery_record_t *records, int count, const battery_record_t *now) {
	// On the cable it is the time before it that is told, which ended with the
	// record of the cable going in. Of a log that began on the cable there is
	// none.
	battery_record_t end = *now;
	bool cable = now->flags & BATTERYLOG_CABLE;
	for (int i = 0; cable && i < count; i++) {
		if (records[i].flags & BATTERYLOG_CABLE) {
			end = records[i];
			break;
		}
	}
	bool any = !(records[0].flags & BATTERYLOG_CABLE);
	lv_obj_set_hidden(heading, !any);
	if (!any) {
		for (int i = 0; i < FACTS; i++) {
			fact(i, NULL, NULL);
		}
		return;
	}

	bool seen = records[0].flags & BATTERYLOG_SEEN;
	settingsrow_set_name(heading, cable ? "battery_before" : seen ? "battery_since_charge" : "battery_so_far");
	// How long ago it was only when it was seen, and no time in between is
	// missing.
	char text[96];
	if (!seen || (end.flags & BATTERYLOG_UNSURE)) {
		fact(SINCE, NULL, NULL);
	} else if (cable) {
		fact_time(SINCE, "battery_on_battery", end.at);
	} else {
		say_ago(end.at, text, sizeof(text));
		fact(SINCE, "battery_last_charge", text);
	}
	int used = records[0].percent - end.percent;
	snprintf(text, sizeof(text), "%d%%", used > 0 ? used : 0);
	fact(USED, "battery_used", text);
	fact_time(PLAYING, "battery_playing", end.playing);
	fact_time(SCREEN_ON, "battery_screen_on", end.screen);
	fact_time(STANDBY, "power_standby_mem", end.standby);
}

static void refresh(void) {
	int percent = level_now();
	lv_obj_set_hidden(row, percent < 0);
	if (percent < 0) {
		return;
	}
	int count;
	battery_record_t now;
	const battery_record_t *records = batterylog_get(&count, &now);

	char state[96], left[96], text[256];
	metro_lower(tr(state_tag(percent)), state, sizeof(state));
	say_left(records, count, percent, left, sizeof(left));
	snprintf(text, sizeof(text), "%d%% · %s", percent, left[0] ? left : state);
	lv_label_set_text(row_line, text);

	lv_label_set_text_fmt(level_label, "%d%%", percent);
	lv_label_set_text(state_label, state);
	lv_label_set_text(left_label, left);
	lv_obj_set_hidden(left_label, !left[0]);
	lv_obj_set_hidden(chart, !records);
	if (records) {
		facts_refresh(records, count, &now);
		lv_obj_invalidate(chart);
	}

	int mv = read_battery_millivolts(), tenths;
	size_t used = 0;
	text[0] = '\0';
	if (mv > 0) {
		used = (size_t)snprintf(text, sizeof(text), "%d.%02d V", mv / 1000, mv % 1000 / 10);
	}
	if (read_battery_temperature(&tenths)) {
		snprintf(text + used, sizeof(text) - used, "%s%s%d.%d °C", used ? " · " : "", tenths < 0 ? "-" : "",
				 abs(tenths) / 10, abs(tenths) % 10);
	}
	lv_label_set_text(small_print, text);
	lv_obj_set_hidden(small_print, !text[0]);
}

static void refresh_cb(lv_timer_t *timer) {
	(void)timer;
	refresh();
}

static void loading_cb(lv_event_t *e) {
	(void)e;
	refresh();
}

// ---------------------------------------------------------------------------
// the chart: how full it was, a column for each few minutes
// ---------------------------------------------------------------------------

static void block(lv_layer_t *layer, int x, int y, int w, int h, lv_color_t colour) {
	lv_draw_rect_dsc_t d;
	lv_draw_rect_dsc_init(&d);
	d.bg_color = colour;
	lv_area_t area = {x, y, x + w - 1, y + h - 1};
	lv_draw_rect(layer, &d, &area);
}

static void words(lv_layer_t *layer, const char *text, int x1, int y1, int x2, lv_text_align_t align) {
	lv_draw_label_dsc_t d;
	lv_draw_label_dsc_init(&d);
	d.color = theme()->text_secondary;
	d.font = &font_ui_18;
	d.text = text;
	d.text_local = true;
	d.align = align;
	lv_area_t area = {x1, y1, x2, y1 + lv_font_get_line_height(d.font)};
	lv_draw_label(layer, &d, &area);
}

static void chart_draw(lv_event_t *e) {
	int count;
	battery_record_t now;
	const battery_record_t *records = batterylog_get(&count, &now);
	if (!records) {
		return;
	}
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t area;
	lv_obj_get_coords(lv_event_get_target(e), &area);
	int bottom = area.y2 - CHART_UNDER, height = bottom - area.y1 - 10, right = area.x2 - CHART_BESIDE;
	int line = lv_font_get_line_height(&font_ui_18);

	for (int percent = 0; percent <= 100; percent += 50) {
		int y = bottom - height * percent / 100;
		block(layer, area.x1, y, right - area.x1, 1, theme()->surface_pressed);
		if (percent) {
			char text[8];
			snprintf(text, sizeof(text), "%d", percent);
			words(layer, text, right, percent == 100 ? area.y1 : y - line / 2, area.x2, LV_TEXT_ALIGN_RIGHT);
		}
	}

	int64_t span = LV_CLAMP(CHART_MIN_SECONDS, now.at, CHART_MAX_SECONDS);
	int columns = (right - area.x1) / COLUMN_PITCH;
	int at = 0; // the last record before the column
	for (int i = 0; i < columns; i++) {
		int64_t when = now.at - span + (i + 1) * span / columns;
		if (when < 0) {
			continue; // before the first record
		}
		while (at + 1 < count && records[at + 1].at <= when) {
			at++;
		}
		const battery_record_t *from = &records[at], *to = at + 1 < count ? &records[at + 1] : &now;
		int64_t way = (int64_t)to->at - from->at;
		int percent = from->percent + (way > 0 ? (int)((to->percent - from->percent) * (when - from->at) / way) : 0);
		int tall = LV_MAX(height * percent / 100, 1);
		block(layer, area.x1 + i * COLUMN_PITCH, bottom - tall, COLUMN_WIDTH, tall, theme()->accent);
	}

	char text[96];
	say_ago((uint32_t)span, text, sizeof(text));
	words(layer, text, area.x1, bottom + 8, right, LV_TEXT_ALIGN_LEFT);
	metro_lower(tr("battery_now"), text, sizeof(text));
	words(layer, text, area.x1, bottom + 8, right, LV_TEXT_ALIGN_RIGHT);
}

// ---------------------------------------------------------------------------
// building it
// ---------------------------------------------------------------------------

static lv_obj_t *label(lv_obj_t *parent, lv_style_t *style, const lv_font_t *font) {
	lv_obj_t *made = lv_label_create(parent);
	lv_obj_set_width(made, lv_pct(100));
	lv_obj_add_style(made, style, 0);
	lv_obj_set_style_text_font(made, font, 0);
	lv_label_set_text(made, "");
	return made;
}

static void build_page(gui_config_t *cfg) {
	page = lv_obj_create(NULL);
	lv_obj_t *list = settingsrow_page(page, cfg, "ebookbar_bar_show_battery");
	settingsrow_title_corner_slots(settingsrow_page_title(page), cfg, 0);

	level_label = label(list, &theme_style_text, fonts_metro_number());
	state_label = label(list, &theme_style_text, fonts_metro_row());
	left_label = label(list, &theme_style_text_dim, fonts_metro_line());

	chart = lv_obj_create(list);
	lv_obj_remove_style_all(chart);
	lv_obj_set_size(chart, lv_pct(100), CHART_HEIGHT + CHART_UNDER);
	lv_obj_set_style_margin_top(chart, 20, 0);
	lv_obj_set_clickable(chart, false);
	lv_obj_add_event_cb(chart, chart_draw, LV_EVENT_DRAW_MAIN, NULL);

	heading = settingsrow_heading(list, "battery_since_charge");
	for (int i = 0; i < FACTS; i++) {
		lv_obj_t *line = lv_obj_create(list);
		settingsrow_plain(line);
		lv_obj_set_style_pad_ver(line, 5, 0);
		lv_obj_set_style_pad_column(line, 12, 0);
		lv_obj_set_flex_flow(line, LV_FLEX_FLOW_ROW);
		fact_names[i] = label(line, &theme_style_text_dim, fonts_metro_line());
		lv_obj_set_width(fact_names[i], 0);
		lv_obj_set_flex_grow(fact_names[i], 1);
		fact_values[i] = label(line, &theme_style_text, fonts_metro_line());
		lv_obj_set_width(fact_values[i], LV_SIZE_CONTENT);
	}
	small_print = label(list, &theme_style_text_dim, &font_ui_18);
	lv_obj_set_style_pad_top(small_print, 16, 0);
	lv_obj_set_style_pad_bottom(small_print, 16, 0);
	switcher_attach_back_gesture(page);
}

void batterypage_init(gui_config_t *cfg, lv_obj_t *screen, lv_obj_t *list) {
	build_page(cfg);
	row = settingsrow_add(list, "ebookbar_bar_show_battery", &row_line, switch_screen_cb, page);
	refresh();
	lv_obj_add_event_cb(screen, loading_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	lv_obj_add_event_cb(page, loading_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	lv_timer_t *timer = lv_timer_create(refresh_cb, REFRESH_MS, NULL);
	pagetimer_bind(timer, screen, page);
	power_pause_in_standby(timer);
}
