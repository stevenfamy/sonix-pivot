#include "statspage.h"
#include "lvgl/src/misc/cache/instance/lv_image_cache.h"
#include "medialist.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/shell/pageflip.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/clock.h"
#include "src/system/device/power.h"
#include "src/system/library/library.h"
#include "src/system/library/listeningstats.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

lv_obj_t *statspage_screen, *statslist_screen;
#define STATS_ROWS 12
#define ART_CACHE_COUNT 24
#define ART_CACHE_TTL_MS 60000
#define ART_FADE_MS 200
// The rows of the music lists, level with the words above them.
#define PAGE_LEFT 29
#define COVER_SIZE 72
#define ROW_H 80
#define ROW_PITCH 88
#define TEXT_LEFT (COVER_SIZE + 16)
#define RANK_WIDTH 60
#define SECTION_GAP 26
#define LIST_TOP 60 // of the top 50, under its dates
#define ARROW_SIZE 60 // what takes the finger
#define CHART_HEIGHT 150
// The year in two halves, a column a week.
#define YEAR_HALF_WEEKS 27
#define YEAR_CELL_PITCH 15
#define YEAR_CELL_SIZE 13
#define YEAR_LABEL_HEIGHT 24
#define YEAR_HALF_HEIGHT (YEAR_LABEL_HEIGHT + 7 * YEAR_CELL_PITCH + 10)
#define LOADING_AFTER_MS 400 // a quick read shows no word about it

static pivothead_t heads[2];
static lv_obj_t *bodies[2], *ranges[2], *arrows[2][2], *empty[2], *extents[2];
static lv_obj_t *seconds_label, *chart, *note, *sections[STATS_KINDS];
static int section_rows[STATS_KINDS], edge_padding, page_width;
static stats_period_t period = STATS_WEEK;
static time_t looking_at; // the start of an earlier period, 0 for the present one
static stats_kind_t list_kind = STATS_ARTISTS;
static listening_stats_t *data;
static time_t data_at; // what looking_at was for it
static unsigned ticket, seen_revision;
static int seen_day, data_day;
static bool busy, dirty;
static bool changing_period = true; // the page is blank until it has been read
static uint32_t changed_at;
static int slide_from; // the side the new period comes in from, -1, 0 or 1
static uint32_t last_refresh, session_checked, art_checked;
static const char *const period_tags[] = {"stats_week", "stats_month", "stats_year", "stats_all"};
static const char *const kind_tags[] = {"artists", "albums", "search_tracks_2"};
static pthread_mutex_t result_lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct {
	unsigned ticket;
	int day;
	stats_period_t period;
	time_t at; // looking_at
	listening_stats_t result;
} stats_job_t;
static stats_job_t *completed;
typedef struct {
	lv_obj_t *box, *image, *placeholder, *rank, *title, *subtitle;
	int cache;
	int kind, index;
	bool waiting;
	char path[512];
} stats_row_t;
static stats_row_t rows[STATS_ROWS];
// GUI-owned LRU. Visible rows pin descriptors so eviction cannot invalidate a
// displayed image. One decoded image can serve several Stats rows.
typedef struct {
	char path[512];
	cover_image_t art;
	unsigned refs, used;
	uint32_t loaded;
} stats_art_t;
static stats_art_t art_cache[ART_CACHE_COUNT];
static unsigned art_clock, art_session, art_revision;

static void art_opacity(void *obj, int32_t opacity) { lv_obj_set_style_image_opa(obj, (lv_opa_t)opacity, 0); }
static void art_fade(lv_obj_t *image) {
	lv_anim_delete(image, art_opacity);
	lv_obj_set_style_image_opa(image, LV_OPA_TRANSP, 0);
	lv_anim_t fade;
	lv_anim_init(&fade);
	lv_anim_set_var(&fade, image);
	lv_anim_set_exec_cb(&fade, art_opacity);
	lv_anim_set_values(&fade, LV_OPA_TRANSP, LV_OPA_COVER);
	lv_anim_set_duration(&fade, ART_FADE_MS);
	lv_anim_start(&fade);
}
static int art_find(const char *path) {
	for (int i = 0; i < ART_CACHE_COUNT; i++) {
		stats_art_t *a = &art_cache[i];
		if (a->path[0] && !strcmp(a->path, path) && (a->refs || lv_tick_elaps(a->loaded) < ART_CACHE_TTL_MS))
			return i;
	}
	return -1;
}
static int art_store(const char *path, cover_image_t *image) {
	int candidate = -1;
	for (int i = 0; i < ART_CACHE_COUNT; i++) {
		stats_art_t *a = &art_cache[i];
		if (a->refs)
			continue;
		if (candidate < 0 || !a->path[0] || a->used < art_cache[candidate].used)
			candidate = i;
		if (!a->path[0])
			break;
	}
	if (candidate < 0) {
		cover_free(image);
		return -1;
	}
	stats_art_t *a = &art_cache[candidate];
	if (a->art.pixels)
		lv_image_cache_drop(&a->art.dsc);
	cover_free(&a->art);
	snprintf(a->path, sizeof(a->path), "%s", path);
	a->art = *image;
	memset(image, 0, sizeof(*image));
	a->loaded = lv_tick_get();
	a->used = ++art_clock;
	return candidate;
}
static void art_show(stats_row_t *r, int index, bool fade) {
	stats_art_t *a = &art_cache[index];
	a->refs++;
	a->used = ++art_clock;
	r->cache = index;
	r->waiting = false;
	if (a->art.pixels) {
		lv_image_set_src(r->image, &a->art.dsc);
		lv_obj_set_hidden(r->image, false);
		lv_obj_set_hidden(r->placeholder, true);
		if (fade)
			art_fade(r->image);
		else
			art_opacity(r->image, LV_OPA_COVER);
	} else {
		lv_obj_set_hidden(r->image, true);
		lv_obj_set_hidden(r->placeholder, false);
		art_opacity(r->placeholder, LV_OPA_COVER);
	}
}
static bool visible(void) {
	return lv_screen_active() == statspage_screen || lv_screen_active() == statslist_screen;
}
// Whether what has been read is what is being looked at.
static bool data_fits(void) { return data && data->period == period && data_at == looking_at; }
static int page(void) { return lv_screen_active() == statslist_screen ? 1 : 0; }
static lv_obj_t *label(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, bool secondary) {
	lv_obj_t *obj = lv_label_create(parent);
	lv_obj_add_style(obj, secondary ? &theme_style_text_dim : &theme_style_text, 0);
	lv_obj_set_style_text_font(obj, font, 0);
	lv_obj_set_pos(obj, x, y);
	lv_obj_set_size(obj, w, lv_font_get_line_height(font));
	lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
	lv_label_set_text(obj, "");
	return obj;
}
static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h) {
	lv_obj_t *obj = lv_obj_create(parent);
	lv_obj_remove_style_all(obj);
	lv_obj_set_pos(obj, x, y);
	lv_obj_set_size(obj, w, h);
	lv_obj_set_scrollable(obj, false);
	lv_obj_set_event_bubble(obj, true); // the page's swipes start anywhere on it
	return obj;
}
// A tap on something in the page, and not the end of a swipe.
static bool tapped(void) { return !pivothead_swiped() && !player_sheet_drag_active() && !switcher_back_drag_active(); }
static void release_row(int i) {
	stats_row_t *r = &rows[i];
	coverloader_release(COVERLOADER_STATS_BASE + i);
	lv_anim_delete(r->image, art_opacity);
	lv_anim_delete(r->placeholder, art_opacity);
	lv_obj_set_style_image_opa(r->image, LV_OPA_TRANSP, 0);
	lv_obj_set_style_image_opa(r->placeholder, LV_OPA_TRANSP, 0);
	lv_image_set_src(r->image, NULL);
	if (r->cache >= 0 && art_cache[r->cache].refs)
		art_cache[r->cache].refs--;
	r->cache = -1;
	r->path[0] = 0;
	r->waiting = false;
	lv_obj_set_hidden(r->image, true);
	// Leave the artwork area blank until either a cover or a missing-art
	// answer is ready, so a placeholder does not flash before the fade.
	lv_obj_set_hidden(r->placeholder, true);
}
static bool art_sync(void) {
	unsigned session = library_stats_session(), revision = library_revision(LIBRARY_LIST_TRACKS);
	if (session == art_session && revision == art_revision)
		return false;
	for (int i = 0; i < STATS_ROWS; i++)
		release_row(i);
	for (int i = 0; i < ART_CACHE_COUNT; i++) {
		if (art_cache[i].art.pixels)
			lv_image_cache_drop(&art_cache[i].art.dsc);
		cover_free(&art_cache[i].art);
		memset(&art_cache[i], 0, sizeof(art_cache[i]));
	}
	art_session = session;
	art_revision = revision;
	art_clock = 0;
	return true;
}
static void row_clicked(lv_event_t *e) {
	if (!tapped())
		return;
	stats_row_t *r = lv_event_get_user_data(e);
	if (!data || r->index < 0 || r->index >= data->counts[r->kind])
		return;
	stats_rank_t *entry = &data->ranks[r->kind][r->index];
	if (r->kind == STATS_ARTISTS && entry->value[0])
		medialist_open_artist(entry->value);
	else if (r->kind == STATS_ALBUMS && entry->value[0]) {
		const cover_image_t *preview = r->cache >= 0 ? &art_cache[r->cache].art : NULL;
		medialist_open_album(entry->title, entry->value, preview);
	} else {
		const char *paths[] = {entry->path}, *names[] = {entry->title};
		medialist_open_paths(entry->title, paths, names, NULL, 1, NULL);
	}
}
static void bind_row(int slot, int kind, int index, lv_obj_t *parent, int y) {
	stats_row_t *r = &rows[slot];
	if (!data || index >= data->counts[kind]) {
		release_row(slot);
		r->index = -1;
		lv_obj_set_hidden(r->box, true);
		return;
	}
	stats_rank_t *entry = &data->ranks[kind][index];
	r->kind = kind;
	r->index = index;
	if (lv_obj_get_parent(r->box) != parent)
		lv_obj_set_parent(r->box, parent);
	lv_obj_set_y(r->box, y);
	lv_obj_set_hidden(r->box, false);
	bool ranked = parent == bodies[1];
	lv_obj_set_hidden(r->rank, !ranked);
	lv_label_set_text_fmt(r->rank, "%d", index + 1);
	int text_width = page_width - TEXT_LEFT - (ranked ? RANK_WIDTH : 0);
	lv_obj_set_width(r->title, text_width);
	lv_obj_set_width(r->subtitle, text_width);
	lv_label_set_text(r->title, entry->title[0] ? entry->title : tr("stats_unknown"));
	char plays[64], more[256];
	snprintf(plays, sizeof(plays), tr(entry->plays == 1 ? "stats_one_play" : "stats_plays_count"), entry->plays);
	if (kind == STATS_ARTISTS)
		snprintf(more, sizeof(more), tr(entry->tracks == 1 ? "stats_one_track" : "stats_tracks_count"), entry->tracks);
	else
		snprintf(more, sizeof(more), "%s", entry->artist);
	lv_label_set_text_fmt(r->subtitle, more[0] ? "%s · %s" : "%s", plays, more);
	if (strcmp(r->path, entry->path)) {
		release_row(slot);
		snprintf(r->path, sizeof(r->path), "%s", entry->path);
		if (r->path[0]) {
			int cached = art_find(r->path);
			if (cached >= 0)
				art_show(r, cached, false);
			else {
				coverloader_request(COVERLOADER_STATS_BASE + slot, r->path, COVER_SIZE);
				r->waiting = true;
			}
		}
	}
}
static bool rows_ready(void) {
	return visible() && data_fits() && !changing_period;
}

static void bind_ranked_window(bool refresh) {
	int first = LV_MAX(0, (lv_obj_get_scroll_y(bodies[1]) - LIST_TOP) / ROW_PITCH - 1);
	// Each rank keeps its slot as the window moves. Overlapping rows keep
	// their artwork and any in-flight request; only entering ranks rebind.
	for (int index = first; index < first + STATS_ROWS; index++) {
		int slot = index % STATS_ROWS;
		int bound = index < data->counts[list_kind] ? index : -1;
		if (refresh || rows[slot].index != bound)
			bind_row(slot, list_kind, index, bodies[1], LIST_TOP + index * ROW_PITCH);
	}
}

static void paint_rows(void) {
	if (!rows_ready())
		return;
	if (page() == 1) {
		bind_ranked_window(true);
		return;
	}
	for (int k = 0; k < STATS_KINDS; k++)
		for (int i = 0; i < 3; i++)
			bind_row(k * 3 + i, k, i, bodies[0], section_rows[k] + i * ROW_PITCH);
	for (int i = 9; i < STATS_ROWS; i++) {
		release_row(i);
		lv_obj_set_hidden(rows[i].box, true);
	}
}

static void draw_chart_text(lv_layer_t *layer, const char *text, const lv_area_t *area, lv_text_align_t align) {
	lv_draw_label_dsc_t d;
	lv_draw_label_dsc_init(&d);
	d.color = theme()->text_secondary;
	d.font = fonts_metro(false);
	d.text = text;
	d.text_local = true;
	d.align = align;
	lv_draw_label(layer, &d, area);
}

static void block(lv_layer_t *layer, int x, int y, int w, int h, lv_color_t color, bool outlined) {
	lv_draw_rect_dsc_t d;
	lv_draw_rect_dsc_init(&d);
	d.bg_color = color;
	if (outlined) {
		d.border_width = 1;
		d.border_color = lv_color_white();
	}
	lv_area_t area = {x, y, x + w - 1, y + h - 1};
	lv_draw_rect(layer, &d, &area);
}

static void days_draw(lv_layer_t *layer, const lv_area_t *area) {
	int w = lv_area_get_width(area), n = data->bucket_count;
	int gap = period == STATS_WEEK ? 10 : 3;
	int baseline = area->y2 - 28; // the days' names go under it
	double maximum = 1;
	for (int i = 0; i < n; i++)
		if (data->daily_seconds[i] > maximum)
			maximum = data->daily_seconds[i];
	for (int i = 0; i < n; i++) {
		int x1 = area->x1 + i * (w + gap) / n, x2 = area->x1 + (i + 1) * (w + gap) / n - gap;
		int height = (int)((baseline - area->y1) * data->daily_seconds[i] / maximum);
		if (height > 2)
			block(layer, x1, baseline - height, x2 - x1, height, theme()->accent, false);
		else // a day without music
			block(layer, x1, baseline - 2, x2 - x1, 2, theme()->surface_pressed, false);
		if (period == STATS_MONTH && i % 7)
			continue;
		char text[8];
		if (period == STATS_MONTH)
			snprintf(text, sizeof(text), "%d", i + 1);
		else {
			struct tm d = {0};
			sscanf(data->bucket_keys[i], "%d-%d-%d", &d.tm_year, &d.tm_mon, &d.tm_mday);
			d.tm_year -= 1900;
			d.tm_mon--;
			d.tm_hour = 12;
			d.tm_isdst = -1;
			mktime(&d);
			strftime(text, sizeof(text), "%a", &d);
			text[1] = '\0';
		}
		lv_area_t under = {x1, area->y2 - 23, x1 + 40, area->y2};
		draw_chart_text(layer, text, &under, LV_TEXT_ALIGN_LEFT);
	}
}

static long long year_peak(void) {
	long long peak = 0;
	for (int i = 0; i < data->year_day_count; i++)
		peak = LV_MAX(peak, data->year_daily_plays[i]);
	return peak;
}

static int year_today(void) {
	time_t now = time(NULL);
	struct tm date;
	if (!localtime_r(&now, &date) || atoi(data->from) != date.tm_year + 1900) {
		return -1;
	}
	return date.tm_yday;
}

static void year_draw(lv_layer_t *layer, const lv_area_t *area) {
	static const lv_opa_t strength[] = {0, LV_OPA_30, LV_OPA_50, LV_OPA_70, LV_OPA_COVER};
	long long peak = year_peak();
	int today = year_today();
	for (int day = 0; day < data->year_day_count; day++) {
		int slot = data->year_first_weekday + day, week = slot / 7;
		long long plays = data->year_daily_plays[day];
		int level = plays > 0 ? 4 - (int)(4.0 * (peak - plays) / peak) : 0;
		block(layer, area->x1 + week % YEAR_HALF_WEEKS * YEAR_CELL_PITCH,
			  area->y1 + week / YEAR_HALF_WEEKS * YEAR_HALF_HEIGHT + YEAR_LABEL_HEIGHT + slot % 7 * YEAR_CELL_PITCH,
			  YEAR_CELL_SIZE, YEAR_CELL_SIZE,
			  lv_color_mix(theme()->accent, theme()->surface_pressed, strength[level]), day == today);
	}
	for (int month = 0; month < 12; month++) {
		// Over the first week that starts in it, so that two never meet.
		int week = (data->year_first_weekday + data->year_month_start[month] + 6) / 7;
		struct tm date = {.tm_mon = month};
		char name[24];
		strftime(name, sizeof(name), "%b", &date);
		int x = area->x1 + week % YEAR_HALF_WEEKS * YEAR_CELL_PITCH;
		int y = area->y1 + week / YEAR_HALF_WEEKS * YEAR_HALF_HEIGHT;
		lv_area_t at = {x, y, x + 55, y + YEAR_LABEL_HEIGHT - 1};
		draw_chart_text(layer, name, &at, LV_TEXT_ALIGN_LEFT);
	}
}

static void chart_draw(lv_event_t *e) {
	if (!data_fits() || changing_period)
		return;
	lv_area_t area;
	lv_obj_get_coords(lv_event_get_target(e), &area);
	(period == STATS_YEAR ? year_draw : days_draw)(lv_event_get_layer(e), &area);
}

static void format_day(const char *iso, int offset, const char *format, char *out, size_t size) {
	struct tm date = {0};
	if (sscanf(iso, "%d-%d-%d", &date.tm_year, &date.tm_mon, &date.tm_mday) != 3) {
		out[0] = '\0';
		return;
	}
	date.tm_year -= 1900;
	date.tm_mon--;
	date.tm_mday += offset;
	date.tm_hour = 12;
	date.tm_isdst = -1;
	mktime(&date);
	strftime(out, size, format, &date);
}

// Everything on both pages out of sight, but for what says that it is loading.
static void blank(void) {
	for (int i = 0; i < STATS_ROWS; i++)
		release_row(i);
	for (int p = 0; p < 2; p++)
		for (uint32_t i = 0; i < lv_obj_get_child_count(bodies[p]); i++)
			lv_obj_set_hidden(lv_obj_get_child(bodies[p], (int32_t)i), true);
}

// An earlier and a later period, each where there is one. They stay while it is
// read, so that several taps go several periods.
static void show_arrows(void) {
	bool dated = data && period != STATS_ALL;
	bool older = dated && data->first && data->first < library_stats_start(period, looking_at ? looking_at : time(NULL), 0);
	for (int p = 0; p < 2; p++) {
		for (int i = 0; i < 2; i++) {
			lv_obj_set_hidden(arrows[p][i], i ? !dated || !looking_at : !older);
			lv_obj_set_style_image_recolor(lv_obj_get_child(arrows[p][i], 0), theme()->accent, 0);
		}
	}
}

static void layout_overview(void) {
	int y = lv_obj_get_y(ranges[0]) + lv_obj_get_height(ranges[0]) + (period == STATS_ALL ? SECTION_GAP : 14);
	if (period != STATS_ALL) {
		int height = period == STATS_YEAR ? 2 * YEAR_HALF_HEIGHT : CHART_HEIGHT;
		lv_obj_set_y(chart, y);
		lv_obj_set_height(chart, height);
		y += height + SECTION_GAP;
	}
	if (!lv_obj_is_hidden(note)) {
		lv_obj_set_y(note, y);
		lv_obj_update_layout(note);
		y += lv_obj_get_height(note) + SECTION_GAP;
	}
	lv_obj_set_y(empty[0], y);
	for (int k = 0; k < STATS_KINDS; k++) {
		if (!data->counts[k])
			continue;
		lv_obj_set_y(sections[k], y);
		section_rows[k] = y + lv_obj_get_height(sections[k]) + 8;
		y = section_rows[k] + LV_MIN(data->counts[k], 3) * ROW_PITCH - (ROW_PITCH - ROW_H) + SECTION_GAP;
	}
	// Keeps the margin after the last row.
	lv_obj_set_y(extents[0], y - SECTION_GAP + edge_padding - 1);
}

static void paint(void) {
	if (!data_fits())
		return;
	char range[80];
	if (period == STATS_ALL)
		snprintf(range, sizeof(range), "%s", tr("stats_all_time"));
	else if (period == STATS_YEAR)
		snprintf(range, sizeof(range), "%.4s", data->from);
	else {
		char from[32], until[32];
		format_day(data->from, 0, "%-d %b", from, sizeof(from));
		// Further back the year has to be said.
		format_day(data->until, -1, looking_at ? "%-d %b %Y" : "%-d %b", until, sizeof(until));
		snprintf(range, sizeof(range), "%s – %s", from, until);
	}
	char plays[64];
	snprintf(plays, sizeof(plays), tr(data->plays == 1 ? "stats_one_play" : "stats_plays_count"), data->plays);
	long long minutes = (long long)(data->seconds / 60);
	lv_label_set_text_fmt(seconds_label, "%lldh %02lldm", minutes / 60, minutes % 60);
	lv_obj_set_hidden(seconds_label, false);
	for (int p = 0; p < 2; p++) {
		lv_label_set_text_fmt(ranges[p], "%s · %s", plays, range);
		lv_obj_set_hidden(ranges[p], false);
		lv_obj_set_hidden(extents[p], false);
		bool none = !data->available || !data->counts[p ? (int)list_kind : STATS_TRACKS];
		lv_label_set_text(empty[p], tr(data->available ? "stats_empty" : "stats_no_card"));
		lv_obj_set_hidden(empty[p], !none);
	}
	show_arrows();
	lv_obj_set_hidden(chart, period == STATS_ALL);
	lv_obj_invalidate(chart);
	lv_obj_set_hidden(note, !data->available || clock_is_set());
	art_sync();
	for (int k = 0; k < STATS_KINDS; k++)
		lv_obj_set_hidden(sections[k], !data->counts[k]);
	layout_overview();
	lv_obj_set_y(extents[1], LIST_TOP + LV_MAX(1, data->counts[list_kind]) * ROW_PITCH - (ROW_PITCH - ROW_H) +
								 edge_padding - 1);
	bool was_changing = changing_period;
	changing_period = false;
	paint_rows();
	// Recalculate the new content bounds before bringing the scrollbar back.
	for (int p = 0; p < 2; p++) {
		lv_obj_update_layout(bodies[p]);
		lv_obj_readjust_scroll(bodies[p], LV_ANIM_OFF);
		lv_obj_set_scrollbar_mode(bodies[p], LV_SCROLLBAR_MODE_AUTO);
	}
	if (was_changing && slide_from)
		pivothead_slide(bodies[page()], slide_from * page_width / 3);
	slide_from = 0;
}
static int local_day(time_t now) {
	struct tm local;
	localtime_r(&now, &local);
	return local.tm_year * 366 + local.tm_yday;
}

static void *worker(void *arg) {
	stats_job_t *job = arg;
	thread_be_low_priority("listening stats");
	time_t now = time(NULL);
	job->day = local_day(now);
	library_stats_read(job->period, job->at ? job->at : now, &job->result);
	pthread_mutex_lock(&result_lock);
	completed = job;
	pthread_mutex_unlock(&result_lock);
	return NULL;
}
static void request(void) {
	ticket++;
	dirty = true;
}
static void change_started(void) {
	changing_period = true;
	changed_at = lv_tick_get();
	for (int p = 0; p < 2; p++) {
		lv_obj_stop_scroll_anim(bodies[p]);
		lv_obj_set_scrollbar_mode(bodies[p], LV_SCROLLBAR_MODE_OFF);
		lv_obj_scroll_to_y(bodies[p], 0, LV_ANIM_OFF);
	}
	blank();
	show_arrows();
}
// An earlier period, or 0 for the present one; it comes in from the side `from`.
static void look(time_t at, int from) {
	looking_at = at;
	slide_from = from;
	change_started();
	request();
}
// The clock was set back, and what was the past is not any more.
static void leave_future(void) {
	if (looking_at && looking_at >= library_stats_start(period, time(NULL), 0))
		look(0, 0);
}
static void arrow_clicked(lv_event_t *e) {
	if (!tapped())
		return;
	int step = (int)(intptr_t)lv_event_get_user_data(e);
	time_t now = time(NULL), to = library_stats_start(period, looking_at ? looking_at : now, step);
	look(to < library_stats_start(period, now, 0) ? to : 0, step);
}
static lv_timer_t *tick_timer;
static void tick(lv_timer_t *timer) {
	if (visible() && lv_tick_elaps(art_checked) > 1000) {
		art_checked = lv_tick_get();
		if (art_sync())
			paint_rows();
	}
	pthread_mutex_lock(&result_lock);
	stats_job_t *job = completed;
	completed = NULL;
	pthread_mutex_unlock(&result_lock);
	if (job) {
		busy = false;
		if (visible() && job->ticket == ticket && job->result.session == library_stats_session()) {
			if (!data)
				data = malloc(sizeof(*data));
			if (data) {
				memcpy(data, &job->result, sizeof(*data));
				data_at = job->at;
				seen_revision = data->revision;
				data_day = seen_day = job->day;
				paint();
			} else
				dirty = true; // no memory for it now
		} else if (visible() && (!data_fits() || data->session != library_stats_session() ||
				   data->revision != library_stats_revision() || data_day != local_day(time(NULL)))) {
			dirty = true;
		}
		free(job);
	}
	if (!visible()) {
		if (!busy)
			lv_timer_pause(timer); // until a page of it is opened again
		return;
	}
	if (lv_tick_elaps(session_checked) > 1000) {
		session_checked = lv_tick_get();
		if (data && data->session != library_stats_session()) {
			free(data);
			data = NULL;
			change_started();
			request();
		}
	}
	if (lv_tick_elaps(last_refresh) > 15000) {
		last_refresh = lv_tick_get();
		unsigned revision = library_stats_revision();
		int day = local_day(time(NULL));
		if (revision != seen_revision || day != seen_day) {
			seen_revision = revision;
			seen_day = day;
			request();
			leave_future();
		}
	}
	if (changing_period && lv_tick_elaps(changed_at) > LOADING_AFTER_MS && lv_obj_is_hidden(empty[page()])) {
		pivothead_slide(bodies[page()], 0);
		lv_label_set_text(empty[page()], tr("stats_loading"));
		lv_obj_set_y(empty[page()], page() ? LIST_TOP : 0);
		lv_obj_set_hidden(empty[page()], false);
	}
	if (dirty && !busy) {
		stats_job_t *next = calloc(1, sizeof(*next));
		if (next) {
			next->ticket = ticket;
			next->period = period;
			next->at = looking_at;
			pthread_t thread;
			if (pthread_create(&thread, NULL, worker, next) == 0) {
				pthread_detach(thread);
				busy = true;
				dirty = false;
			} else
				free(next);
		}
	}
	for (int i = 0; i < STATS_ROWS; i++)
		if (rows[i].waiting) {
			stats_row_t *r = &rows[i];
			int cached = art_find(r->path);
			if (cached >= 0) {
				coverloader_release(COVERLOADER_STATS_BASE + i);
				art_show(r, cached, true);
				continue;
			}
			bool finished = false;
			cover_image_t image = {0};
			coverloader_take(COVERLOADER_STATS_BASE + i, &image, &finished);
			if (finished) {
				int stored = art_store(r->path, &image);
				if (stored >= 0)
					art_show(r, stored, true);
				else
					r->waiting = false;
			}
		}
}
static void light_words(bool slide_words) {
	for (int p = 0; p < 2; p++)
		pivothead_light(&heads[p], period_tags, period, slide_words && p == page());
}
static void choose(stats_period_t selected) {
	if (selected == period && !looking_at)
		return;
	int from = selected >= period ? 1 : -1;
	period = selected;
	light_words(true);
	look(0, from);
}
static void word_clicked(lv_event_t *e) {
	if (switcher_back_drag_active() || player_sheet_drag_active())
		return;
	choose((stats_period_t)(intptr_t)lv_event_get_user_data(e));
}
static bool turn(int step, bool now) {
	int to = (int)period + step;
	bool there = to >= STATS_WEEK && to <= STATS_ALL;
	if (there && now)
		choose((stats_period_t)to);
	return there;
}
static void see_all(lv_event_t *e) {
	if (!tapped())
		return;
	list_kind = (stats_kind_t)(intptr_t)lv_event_get_user_data(e);
	pivothead_set_heading(&heads[1], kind_tags[list_kind]);
	lv_obj_scroll_to_y(bodies[1], 0, LV_ANIM_OFF);
	switch_screen(statslist_screen);
}
// In lower case, which a change of language does not find by itself.
static void name_sections(void) {
	char text[128];
	for (int k = 0; k < STATS_KINDS; k++) {
		lv_obj_t *name = lv_obj_get_child(sections[k], 0), *all = lv_obj_get_child(sections[k], 1);
		metro_lower(tr("stats_see_all"), text, sizeof(text));
		lv_point_t size;
		lv_text_get_size(&size, text, fonts_metro(false), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		lv_label_set_text(all, text);
		lv_obj_set_width(all, size.x);
		lv_obj_set_x(all, page_width - size.x);
		metro_lower(tr(kind_tags[k]), text, sizeof(text));
		lv_label_set_text(name, text);
		lv_obj_set_width(name, page_width - size.x - 16);
	}
}
static void loaded(lv_event_t *e) {
	(void)e;
	lv_timer_resume(tick_timer);
	pivothead_set_heading(&heads[0], "stats"); // in the language of now
	pivothead_set_heading(&heads[1], kind_tags[list_kind]);
	light_words(false);
	name_sections();
	last_refresh = changed_at = lv_tick_get();
	leave_future();
	paint();
	if (!data_fits() || data->session != library_stats_session() ||
		data->revision != library_stats_revision() || data_day != local_day(time(NULL))) {
		request();
	} else {
		dirty = false;
	}
}
static void unload_start(lv_event_t *e) {
	(void)e;
	// Both Stats screens use the same rows. Clear outgoing bindings before
	// SCREEN_LOADED paints the destination and requests artwork for its rows.
	ticket++;
	for (int i = 0; i < STATS_ROWS; i++)
		release_row(i);
	for (int p = 0; p < 2; p++)
		pivothead_slide(bodies[p], 0);
}
// From Home or More it starts at the top, with the present; back from a list,
// where it was left.
static void unloaded(lv_event_t *e) {
	(void)e;
	if (lv_screen_active() == main_menu_screen || lv_screen_active() == morepage_screen) {
		lv_obj_scroll_to_y(bodies[0], 0, LV_ANIM_OFF);
		if (looking_at)
			look(0, 0);
	}
}
static void scrolled(lv_event_t *e) {
	(void)e;
	if (page() == 1 && rows_ready())
		bind_ranked_window(false);
}
static void refresh_theme(void) {
	if (visible())
		paint();
}

void statspage_init(gui_config_t *cfg) {
	edge_padding = cfg->padding;
	page_width = cfg->screen_width - 2 * PAGE_LEFT;
	int top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;
	const lv_font_t *small = fonts_metro(false);
	lv_obj_t *screens[] = {statspage_screen, statslist_screen};
	for (int p = 0; p < 2; p++) {
		lv_obj_add_style(screens[p], &theme_style_screen, 0);
		lv_obj_set_scrollable(screens[p], false); // or a page swiped right takes its heading along
		pivothead_build(&heads[p], screens[p], cfg, p ? NULL : "stats", cfg->screen_width - edge_padding);
		player_sheet_attach_drag(heads[p].heading, true);
		for (int i = 0; i < 4; i++)
			pivothead_add_word(&heads[p], word_clicked, (void *)(intptr_t)i);
		lv_obj_t *body = bodies[p] = lv_obj_create(screens[p]);
		lv_obj_remove_style_all(body);
		lv_obj_set_pos(body, 0, top);
		lv_obj_set_size(body, cfg->screen_width, cfg->screen_height - top);
		lv_obj_set_scroll_dir(body, LV_DIR_VER);
		lv_obj_set_scroll_elastic(body, false);
		// Last, as it takes back what the first two have begun.
		switcher_attach_back_gesture(body);
		player_sheet_attach_drag(body, true);
		pivothead_swipe(body, turn);
		lv_obj_add_event_cb(screens[p], loaded, LV_EVENT_SCREEN_LOADED, NULL);
		lv_obj_add_event_cb(screens[p], unload_start, LV_EVENT_SCREEN_UNLOAD_START, NULL);
		lv_obj_add_event_cb(screens[p], unloaded, LV_EVENT_SCREEN_UNLOADED, NULL);

		int y = (LIST_TOP - lv_font_get_line_height(small)) / 2;
		if (!p) {
			seconds_label = label(body, PAGE_LEFT - 3, 0, page_width, fonts_metro(true), false);
			y = lv_obj_get_style_height(seconds_label, 0) - 6;
		}
		ranges[p] = label(body, PAGE_LEFT, y, page_width, small, true);
		for (int i = 0; i < 2; i++) {
			// In the margins, so that the line stays level with all under it.
			lv_obj_t *arrow = arrows[p][i] = box(body, i ? cfg->screen_width - ARROW_SIZE : 0,
												 y + (lv_font_get_line_height(small) - ARROW_SIZE) / 2, ARROW_SIZE, ARROW_SIZE);
			lv_obj_set_style_opa(arrow, LV_OPA_60, LV_STATE_PRESSED);
			lv_obj_add_event_cb(arrow, arrow_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)(i ? 1 : -1));
			lv_obj_t *icon = lv_image_create(arrow);
			lv_image_set_src(icon, i ? &icon_chevron_right : &icon_chevron_left);
			lv_obj_add_style(icon, &theme_style_icon, 0);
			lv_obj_align(icon, i ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, i ? 4 : -4, 0);
		}
		empty[p] = label(body, PAGE_LEFT, LIST_TOP, page_width, fonts_metro_row(), true);
		lv_label_set_long_mode(empty[p], LV_LABEL_LONG_WRAP);
		lv_obj_set_height(empty[p], LV_SIZE_CONTENT);
		// An extent, unseen, keeps a margin after the last row.
		extents[p] = box(body, 0, 0, 1, 1);
	}
	lv_obj_add_event_cb(bodies[1], scrolled, LV_EVENT_SCROLL, NULL);

	chart = box(bodies[0], PAGE_LEFT, 0, page_width, CHART_HEIGHT);
	lv_obj_add_event_cb(chart, chart_draw, LV_EVENT_DRAW_MAIN, NULL);
	note = label(bodies[0], PAGE_LEFT, 0, page_width, small, true);
	lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
	lv_obj_set_height(note, LV_SIZE_CONTENT);
	lv_label_set_text(note, tr("stats_clock_note"));

	const lv_font_t *name = fonts_metro_name(false);
	int name_height = lv_font_get_line_height(name);
	int foot = (name_height - name->base_line) - (lv_font_get_line_height(small) - small->base_line);
	for (int k = 0; k < STATS_KINDS; k++) {
		sections[k] = box(bodies[0], PAGE_LEFT, 0, page_width, name_height);
		lv_obj_add_event_cb(sections[k], see_all, LV_EVENT_CLICKED, (void *)(intptr_t)k);
		label(sections[k], 0, 0, page_width, name, false);
		label(sections[k], 0, foot, page_width, small, true);
	}
	const lv_font_t *line = fonts_metro_row();
	for (int i = 0; i < STATS_ROWS; i++) {
		stats_row_t *r = &rows[i];
		r->index = -1;
		r->cache = -1;
		r->box = box(bodies[0], PAGE_LEFT, 0, page_width, ROW_H);
		lv_obj_set_style_opa(r->box, LV_OPA_60, LV_STATE_PRESSED);
		lv_obj_add_event_cb(r->box, row_clicked, LV_EVENT_CLICKED, r);
		lv_obj_t **const pictures[] = {&r->image, &r->placeholder};
		for (int k = 0; k < 2; k++) {
			lv_obj_t *picture = *pictures[k] = lv_image_create(r->box);
			lv_obj_set_pos(picture, 0, (ROW_H - COVER_SIZE) / 2);
			lv_obj_set_size(picture, COVER_SIZE, COVER_SIZE);
			lv_obj_set_clickable(picture, false);
		}
		lv_image_set_src(r->placeholder, &icon_music_note);
		lv_image_set_inner_align(r->placeholder, LV_IMAGE_ALIGN_CENTER);
		lv_obj_add_style(r->placeholder, &theme_style_icon, 0);
		r->title = label(r->box, TEXT_LEFT, 4, page_width - TEXT_LEFT, line, false);
		r->subtitle = label(r->box, TEXT_LEFT, 48, page_width - TEXT_LEFT, small, true);
		r->rank = label(r->box, page_width - RANK_WIDTH, 4, RANK_WIDTH, line, true);
		lv_obj_set_style_text_align(r->rank, LV_TEXT_ALIGN_RIGHT, 0);
	}
	blank();
	theme_register_refresh(refresh_theme);
	tick_timer = lv_timer_create(tick, 75, NULL);
	power_pause_in_standby(tick_timer);
}
