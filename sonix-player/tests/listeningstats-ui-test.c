#include <assert.h>
#include <math.h>
#include <time.h>
static time_t frozen_time = 1795176000;
static time_t test_now(time_t *out) {
	time_t t = frozen_time;
	if (out)
		*out = t;
	return t;
}
#define time test_now
#include "src/gui/library/statspage.c"
#undef time
#include "src/gui/library/pickspage.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/morepage.h"
#include "src/system/device/power.h"
static int test_stage;
static char test_paths[4][512];
static char test_db[1024];
void __real_gui_init(gui_config_t *cfg);
static time_t date(int year, int month, int day) {
	struct tm d = {
	    .tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day, .tm_hour = 12, .tm_isdst = -1};
	return mktime(&d);
}
static void check_period(stats_period_t p, double seconds, long long plays, int buckets) {
	listening_stats_t *s = malloc(sizeof(*s));
	assert(s);
	library_stats_read(p, date(2026, 11, 20), s);
	printf("CHECK period=%d seconds=%.1f plays=%lld buckets=%d from=%s until=%s\n", p, s->seconds, s->plays,
	       s->bucket_count, s->from, s->until);
	fflush(stdout);
	assert(s->available && fabs(s->seconds - seconds) < .01 && s->plays == plays &&
	       s->bucket_count == buckets);
	if (p == STATS_WEEK) {
		assert(!strcmp(s->from, "2026-11-16") && !strcmp(s->until, "2026-11-23"));
		assert(s->counts[STATS_ALBUMS] == 2);
		assert(strcmp(s->ranks[STATS_ALBUMS][0].value, s->ranks[STATS_ALBUMS][1].value));
	}
	if (p == STATS_YEAR) {
		assert(s->year_day_count == 365 && s->year_first_weekday == 4);
		assert(s->year_month_start[10] == 304);
		assert(s->year_daily_plays[9] == 5 && s->year_daily_plays[304] == 4);
		assert(s->year_daily_plays[321] == 3 && s->year_daily_plays[323] == 2);
		assert(s->year_daily_plays[10] == 0);
	}
	free(s);
}
static lv_obj_t *test_find_label(lv_obj_t *obj, const char *value) {
	if (lv_obj_check_type(obj, &lv_label_class) && !strcmp(lv_label_get_text(obj), value))
		return obj;
	for (unsigned i = 0; i < lv_obj_get_child_count(obj); i++) {
		lv_obj_t *found = test_find_label(lv_obj_get_child(obj, i), value);
		if (found)
			return found;
	}
	return NULL;
}
// A finger across the page, through LVGL's own input: down, along, up.
static lv_indev_t *finger;
static lv_indev_data_t finger_at;
static void finger_read(lv_indev_t *indev, lv_indev_data_t *out) {
	(void)indev;
	*out = finger_at;
}
static void finger_drag(int x, int y, int dx, int dy) {
	if (!finger) {
		finger = lv_indev_create();
		lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
		lv_indev_set_read_cb(finger, finger_read);
		lv_indev_set_mode(finger, LV_INDEV_MODE_EVENT);
	}
	for (int i = 0; i <= 11; i++) {
		int step = LV_MIN(i, 10);
		finger_at.point = (lv_point_t){x + dx * step / 10, y + dy * step / 10};
		finger_at.state = i <= 10 ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
		lv_indev_read(finger);
		// As on the glass, where a frame is drawn between two of these.
		lv_obj_update_layout(lv_screen_active());
		if (lv_screen_active() == statspage_screen)
			assert(lv_obj_get_scroll_x(statspage_screen) == 0); // only the page moves, not its heading
	}
}
static void click_word(stats_period_t p) {
	lv_obj_send_event(lv_obj_get_child(heads[page()].strip, p), LV_EVENT_CLICKED, NULL);
}
static char picks[4][256];
// The names of the albums on the page that are not hidden.
static void picked(char out[4][256]) {
	memset(out, 0, 4 * 256);
	int count = 0;
	for (unsigned i = 0; i < lv_obj_get_child_count(pickspage_screen); i++) {
		lv_obj_t *box = lv_obj_get_child(pickspage_screen, i);
		if (lv_obj_get_child_count(box) == 3 && !lv_obj_is_hidden(box) && count < 4)
			snprintf(out[count++], 256, "%s", lv_label_get_text(lv_obj_get_child(box, 1)));
	}
}
static void check_sections(void) {
	lv_obj_update_layout(statspage_screen);
	for (int k = 0; k < STATS_KINDS; k++) {
		lv_obj_t *name = lv_obj_get_child(sections[k], 0), *all = lv_obj_get_child(sections[k], 1);
		assert(lv_obj_get_x(name) + lv_obj_get_width(name) <= lv_obj_get_x(all));
		assert(lv_obj_get_x(all) + lv_obj_get_width(all) == page_width);
		assert(section_rows[k] >= lv_obj_get_y(sections[k]) + lv_obj_get_height(sections[k]));
	}
}
static void test_tick(lv_timer_t *timer) {
	(void)timer;
	switch (test_stage++) {
	case 0: {
		if (library_scan_running()) {
			test_stage--;
			break;
		}
		if (library_track_count() == 0) {
			assert(library_scan_start(getenv("ORIGINAL_CARD")));
			test_stage--;
			break;
		}
		snprintf(test_db, sizeof(test_db), "%s/.local/library.db", getenv("SONIX_SD_ROOT"));
		for (int i = 0; i < 4; i++)
			snprintf(test_paths[i], sizeof(test_paths[i]), "%s/album-%02d/01.flac", getenv("ORIGINAL_CARD"),
			         i);
		for (int i = 0; i < 12; i++)
			library_note_play(test_paths[0]);
		for (int i = 0; i < 3; i++)
			library_note_play(test_paths[1]);
		library_note_play(test_paths[3]);
		unsigned s = library_stats_session();
		library_stats_record(s, test_paths[0], "2026-11-20", 600, 2);
		library_stats_record(s, test_paths[1], "2026-11-18", 900, 3);
		library_stats_record(s, test_paths[2], "2026-11-01", 1200, 4);
		library_stats_record(s, test_paths[3], "2026-01-10", 1800, 5);
		library_stats_record(s, test_paths[0], "", 60, 1);
		check_period(STATS_WEEK, 1500, 5, 7);
		check_period(STATS_MONTH, 2700, 9, 30);
		check_period(STATS_YEAR, 4500, 14, 12);
		check_period(STATS_ALL, 4560, 16, 7);
		listening_stats_t *snap = malloc(sizeof(*snap));
		assert(snap);
		library_stats_read(STATS_MONTH, date(2024, 2, 29), snap);
		assert(snap->bucket_count == 29 && !strcmp(snap->until, "2024-03-01"));
		library_stats_read(STATS_WEEK, date(2026, 1, 1), snap);
		assert(!strcmp(snap->from, "2025-12-29") && !strcmp(snap->until, "2026-01-05"));
		library_stats_read(STATS_WEEK, date(2026, 3, 29), snap);
		assert(!strcmp(snap->from, "2026-03-23") && !strcmp(snap->until, "2026-03-30"));
		free(snap);
		library_close();
		library_stats_record(s, test_paths[0], "2026-11-20", 999, 99);
		assert(library_open(test_db));
		library_stats_record(s, test_paths[0], "2026-11-20", 999, 99);
		check_period(STATS_WEEK, 1500, 5, 7);
		assert(test_find_label(main_menu_screen, "stats") && !test_find_label(main_menu_screen, "streaming"));
		assert(test_find_label(morepage_screen, "streaming") && test_find_label(morepage_screen, "radio") &&
		       test_find_label(morepage_screen, "metronome"));
		puts("PASS: week/month/year/all totals, legacy counts, album identities, leap year, year boundary, "
		     "DST, reopen persistence and stale SD writes");
		switch_screen(statspage_screen);
		puts("SHOT stats");
		break;
	}
	case 1:
		assert(data && data->available && !strcmp(lv_label_get_text(ranges[0]), "5 plays · 16 Nov – 22 Nov"));
		assert(!strcmp(lv_label_get_text(seconds_label), "0h 25m"));
		assert(!lv_obj_is_hidden(rows[0].box));
		assert(data->counts[STATS_TRACKS] == 2);
		assert(rows[0].cache >= 0 && art_cache[rows[0].cache].art.pixels);
		int cached = rows[0].cache;
		uint8_t *pixels = art_cache[cached].art.pixels;
		assert(lv_obj_get_style_image_opa(rows[0].image, 0) == LV_OPA_COVER);
		unsigned refs = art_cache[cached].refs;
		bind_row(10, STATS_ARTISTS, 0, bodies[0], section_rows[0]);
		assert(!rows[10].waiting && rows[10].cache == cached && art_cache[cached].art.pixels == pixels);
		assert(art_cache[cached].refs == refs + 1);
		assert(lv_obj_get_style_image_opa(rows[10].image, 0) == LV_OPA_COVER);
		assert(!lv_anim_get(rows[10].image, art_opacity));
		release_row(10);
		lv_obj_set_hidden(rows[10].box, true);
		assert(art_cache[cached].refs == refs && art_cache[cached].art.pixels == pixels);
		puts("PASS: shared decoded cover cache, immediate reuse and pinned references");
		lv_obj_update_layout(statspage_screen);
		assert(lv_obj_is_hidden(note));
		char formatted[32];
		format_day("2026-11-20", 0, "%-d %b", formatted, sizeof(formatted));
		assert(!strcmp(formatted, "20 Nov"));
		assert(lv_obj_get_x(ranges[0]) == PAGE_LEFT && lv_obj_get_x(rows[0].box) == PAGE_LEFT);
		assert(lv_obj_is_hidden(rows[0].rank));
		assert(!strcmp(lv_label_get_text(lv_obj_get_child(sections[STATS_TRACKS], 0)), "tracks"));
		check_sections();
		assert(lang_set("Russian"));
		lv_obj_send_event(statspage_screen, LV_EVENT_SCREEN_LOADED, NULL);
		assert(strcmp(lv_label_get_text(lv_obj_get_child(sections[STATS_TRACKS], 0)), "tracks"));
		check_sections();
		assert(lang_set("English"));
		lv_obj_send_event(statspage_screen, LV_EVENT_SCREEN_LOADED, NULL);
		assert(!strcmp(lv_label_get_text(lv_obj_get_child(sections[STATS_TRACKS], 0)), "tracks"));
		puts("PASS: section names follow the language and leave room for their link");
		lv_obj_send_event(sections[STATS_ARTISTS], LV_EVENT_CLICKED, NULL);
		assert(lv_screen_active() == statslist_screen && list_kind == STATS_ARTISTS);
		assert(!strcmp(lv_label_get_text(heads[1].heading), "artists") && !lv_obj_is_hidden(rows[0].rank));
		assert(rows[0].cache == cached && lv_image_get_src(rows[0].image) == &art_cache[cached].art.dsc);
		assert(!lv_obj_is_hidden(rows[0].image));
		back_btn_cb(NULL);
		assert(lv_screen_active() == statspage_screen && rows[0].cache == cached &&
		       !lv_obj_is_hidden(rows[0].image));
		puts("PASS: Top Artists and Stats show thumbnails on entry with no period change");
		lv_obj_send_event(sections[STATS_ALBUMS], LV_EVENT_CLICKED, NULL);
		puts("SHOT albums");
		break;
	case 2:
		assert(rows[0].kind == STATS_ALBUMS && rows[0].index == 0);
		assert(lv_obj_get_y(rows[0].box) == LIST_TOP);
		// Recycle a fixed pool over a ranked list, rather than allocating a row per item.
		data->counts[STATS_ALBUMS] = LISTENING_STATS_TOP;
		for (int i = 2; i < LISTENING_STATS_TOP; i++)
			data->ranks[STATS_ALBUMS][i] = data->ranks[STATS_ALBUMS][0];
		paint();
		lv_obj_scroll_to_y(bodies[1], LIST_TOP + 3 * ROW_PITCH - 1, LV_ANIM_OFF);
		stats_row_t *retained = &rows[2];
		const void *retained_art = lv_image_get_src(retained->image);
		assert(retained->index == 2 && retained_art && retained->cache >= 0);
		lv_obj_scroll_to_y(bodies[1], LIST_TOP + 3 * ROW_PITCH + 1, LV_ANIM_OFF);
		assert(retained->index == 2 && lv_image_get_src(retained->image) == retained_art);
		assert(lv_obj_get_style_image_opa(retained->image, 0) == LV_OPA_COVER);
		assert(!retained->waiting && !lv_anim_get(retained->image, art_opacity));
		assert(rows[0].index == STATS_ROWS);
		lv_obj_scroll_to_y(bodies[1], 2000, LV_ANIM_OFF);
		assert(rows[0].index > 10);
		puts("PASS: moving the ranked window preserves artwork for overlapping rows");
		period = STATS_ALL;
		request();
		break;
	case 3:
		assert(data && data->period == STATS_ALL && data->plays == 16);
		assert(lv_obj_is_hidden(chart));
		assert(lv_obj_get_y(sections[0]) == lv_obj_get_y(ranges[0]) + lv_obj_get_height(ranges[0]) + SECTION_GAP);
		switch_screen(main_menu_screen);
		puts("SHOT home");
		break;
	case 4:
		switch_screen(morepage_screen);
		puts("SHOT more");
		break;
	case 5: {
		// Its second word by a swipe; back on Home it starts at the first again.
		lv_obj_t *app = lv_obj_get_parent(lv_obj_get_parent(test_find_label(morepage_screen, "metronome")));
		lv_obj_t *radio = lv_obj_get_parent(lv_obj_get_parent(test_find_label(morepage_screen, "radio")));
		assert(!lv_obj_is_hidden(app) && lv_obj_is_hidden(radio));
		finger_drag(400, 600, -300, 0);
		assert(lv_obj_is_hidden(app) && !lv_obj_is_hidden(radio) && lv_screen_active() == morepage_screen);
		puts("SHOT more-streaming");
		break;
	}
	case 6:
		library_close();
		switch_screen(statspage_screen);
		break;
	case 7:
		assert(data && !data->available);
		assert(library_open(test_db));
		request();
		break;
	case 8:
		assert(data && data->available && data->plays == 16);
		puts("PASS: background UI refresh, thumbnails, ranked-list row recycling, period changes, More's "
		     "words, SD removal/reinsertion");
		assert(library_scan_start(getenv("ORIGINAL_CARD")));
		break;
	case 9:
		if (library_scan_running()) {
			test_stage--;
			break;
		}
		assert(library_scan_found() > 0);
		check_period(STATS_WEEK, 1500, 5, 7);
		check_period(STATS_ALL, 4560, 16, 7);
		puts("PASS: full library rescan preserves listening records and lifetime play counts");
		break;
	case 10:
		assert(data && !busy);
		for (int k = 0; k < STATS_KINDS; k++)
			data->counts[k] = 1;
		snprintf(data->ranks[STATS_ARTISTS][0].title, sizeof(data->ranks[STATS_ARTISTS][0].title),
		         "A particularly long artist name that should always end with dots");
		snprintf(data->ranks[STATS_ALBUMS][0].title, sizeof(data->ranks[STATS_ALBUMS][0].title),
		         "A particularly long album name that should always end with dots");
		snprintf(data->ranks[STATS_TRACKS][0].title, sizeof(data->ranks[STATS_TRACKS][0].title),
		         "A particularly long track name that should always end with dots");
		paint();
		lv_obj_update_layout(statspage_screen);
		for (int k = 0; k < STATS_KINDS; k++) {
			assert(lv_obj_get_height(rows[k * 3].title) == lv_font_get_line_height(fonts_metro_row()));
			assert(lv_label_get_long_mode(rows[k * 3].title) == LV_LABEL_LONG_DOT);
			if (k)
				assert(lv_obj_get_y(sections[k]) == section_rows[k - 1] + ROW_H + SECTION_GAP);
		}
		puts("SHOT stats-single");
		break;
	case 11: {
		lv_obj_scroll_to_y(bodies[0], 9999, LV_ANIM_OFF);
		lv_obj_update_layout(bodies[0]);
		lv_area_t body, last;
		lv_obj_get_coords(bodies[0], &body);
		lv_obj_get_coords(rows[6].box, &last);
		assert(body.y2 - last.y2 == edge_padding);
		puts("SHOT stats-bottom");
		break;
	}
	case 12:
		puts("PASS: readable dates, single-line ellipses, compact sections and bottom margin");
		// Switch during an animated scroll to a shorter period. The old bar
		// must be hidden immediately, with no animation carrying its position on.
		lv_obj_scroll_to_y(bodies[0], 500, LV_ANIM_ON);
		click_word(STATS_WEEK);
		assert(period == STATS_WEEK && changing_period);
		assert(lv_obj_get_scrollbar_mode(bodies[0]) == LV_SCROLLBAR_MODE_OFF);
		assert(lv_obj_get_scroll_y(bodies[0]) == 0);
		assert(!lv_obj_is_scrolling(bodies[0]));
		puts("SHOT stats-tab-loading");
		break;
	case 13:
		assert(data && data->period == STATS_WEEK && !changing_period);
		assert(lv_obj_get_scrollbar_mode(bodies[0]) == LV_SCROLLBAR_MODE_AUTO);
		assert(lv_obj_get_scroll_y(bodies[0]) == 0);
		assert(rows[0].cache >= 0 && !rows[0].waiting);
		puts("SHOT stats-tab-reloaded");
		break;
	case 14: {
		// Saturate the LRU with missing-art entries; displayed covers stay pinned.
		int pinned = rows[0].cache;
		uint8_t *pixels = art_cache[pinned].art.pixels;
		for (int i = 0; i < ART_CACHE_COUNT * 2; i++) {
			char path[64];
			snprintf(path, sizeof(path), "/fake-cover-%d", i);
			cover_image_t blank = {0};
			assert(art_store(path, &blank) >= 0);
		}
		assert(art_cache[pinned].art.pixels == pixels && art_cache[pinned].refs > 0);
		library_close();
		assert(art_sync());
		for (int i = 0; i < ART_CACHE_COUNT; i++)
			assert(!art_cache[i].path[0] && !art_cache[i].art.pixels && !art_cache[i].refs);
		assert(library_open(test_db));
		request();
		break;
	}
	case 15:
		assert(data && data->available);
		click_word(STATS_MONTH);
		break;
	case 16:
		assert(data && data->period == STATS_MONTH && !changing_period);
		assert(lv_obj_get_scrollbar_mode(bodies[0]) == LV_SCROLLBAR_MODE_AUTO &&
		       lv_obj_get_scroll_y(bodies[0]) == 0);
		assert(!lv_obj_is_hidden(chart));
		puts("SHOT stats-month");
		break;
	case 17:
		click_word(STATS_YEAR);
		break;
	case 18: {
		assert(data && data->period == STATS_YEAR && !changing_period);
		assert(lv_obj_get_scrollbar_mode(bodies[0]) == LV_SCROLLBAR_MODE_AUTO &&
		       lv_obj_get_scroll_y(bodies[0]) == 0);
		assert(!lv_obj_is_hidden(chart) && lv_obj_get_height(chart) == 2 * YEAR_HALF_HEIGHT);
		assert(year_today() == 323);
		listening_stats_t *leap = calloc(1, sizeof(*leap));
		assert(leap);
		library_stats_read(STATS_YEAR, date(2024, 2, 29), leap);
		assert(leap->year_day_count == 366 && leap->year_month_start[2] == 60);
		free(leap);
		// Populate the screenshot with several intensity levels.
		for (int i = 0; i < data->year_day_count; i++) {
			if (data->year_daily_plays[i] == 0 && i % 5 < 3)
				data->year_daily_plays[i] = (i * 13) % 19;
		}
		lv_obj_invalidate(chart);
		puts("SHOT stats-year");
		break;
	}
	case 19: {
		lv_area_t grid;
		lv_obj_get_coords(chart, &grid);
		int slot = data->year_first_weekday + year_today(), week = slot / 7;
		int x = grid.x1 + week % YEAR_HALF_WEEKS * YEAR_CELL_PITCH + YEAR_CELL_SIZE / 2;
		int y = grid.y1 + week / YEAR_HALF_WEEKS * YEAR_HALF_HEIGHT + YEAR_LABEL_HEIGHT + slot % 7 * YEAR_CELL_PITCH;
		int w, h;
		const uint16_t *frame = display_capture_frame(&w, &h);
		assert(frame && x >= 0 && x < w && y >= 0 && y + 1 < h);
		assert(frame[y * w + x] == 0xffff && frame[(y + 1) * w + x] != 0xffff);
		// The last day of a leap year that begins on a Sunday is still on it.
		assert((6 + 365) / 7 < 2 * YEAR_HALF_WEEKS);
		assert(YEAR_HALF_WEEKS * YEAR_CELL_PITCH <= page_width);
		puts("PASS: Year shows every day at once and draws a one-pixel outline on today");
		click_word(STATS_WEEK);
		break;
	}
	case 20: {
		// Looking back. The arrows take a finger, and there is no later week than this one.
		assert(data_fits() && !looking_at);
		assert(!lv_obj_is_hidden(arrows[0][0]) && lv_obj_is_hidden(arrows[0][1]));
		lv_area_t at;
		lv_obj_update_layout(statspage_screen);
		lv_obj_get_coords(arrows[0][0], &at);
		assert(at.x1 >= 0 && lv_area_get_width(&at) >= 56 && lv_area_get_height(&at) >= 56);
		finger_drag((at.x1 + at.x2) / 2, (at.y1 + at.y2) / 2, 0, 0); // the week before
		assert(looking_at == date(2026, 11, 9) && changing_period && !lv_obj_is_hidden(arrows[0][1]));
		puts("SHOT stats-week-before");
		break;
	}
	case 21:
		assert(!strcmp(lv_label_get_text(ranges[0]), "0 plays · 9 Nov – 15 Nov 2026"));
		assert(!strcmp(lv_label_get_text(ranges[1]), lv_label_get_text(ranges[0])));
		// Several taps, sooner than it can be read, to the first week there is.
		for (int i = 0; i < 100 && !lv_obj_is_hidden(arrows[0][0]); i++)
			lv_obj_send_event(arrows[0][0], LV_EVENT_CLICKED, NULL);
		assert(looking_at == date(2026, 1, 5));
		break;
	case 22:
		assert(!strcmp(lv_label_get_text(ranges[0]), "5 plays · 5 Jan – 11 Jan 2026"));
		assert(lv_obj_is_hidden(arrows[0][0]) && !lv_obj_is_hidden(arrows[0][1]));
		// The full list is of the same week, and what is played now does not end it.
		lv_obj_send_event(sections[STATS_TRACKS], LV_EVENT_CLICKED, NULL);
		assert(lv_screen_active() == statslist_screen && rows[0].index == 0 && data->counts[STATS_TRACKS] == 1);
		lv_obj_update_layout(statslist_screen);
		lv_area_t one, list;
		lv_obj_get_coords(arrows[1][1], &one);
		lv_obj_get_coords(bodies[1], &list);
		assert(one.y1 >= list.y1 && lv_area_get_height(&one) >= 56 && one.y2 < list.y1 + LIST_TOP);
		library_stats_record(library_stats_session(), test_paths[2], "2026-11-20", 60, 1);
		last_refresh = lv_tick_get() - 15001;
		puts("SHOT stats-list-before");
		break;
	case 23:
		assert(data_fits() && data->revision == library_stats_revision());
		assert(!strcmp(lv_label_get_text(ranges[1]), "5 plays · 5 Jan – 11 Jan 2026"));
		lv_obj_send_event(arrows[1][1], LV_EVENT_CLICKED, NULL);
		assert(looking_at == date(2026, 1, 12));
		back_btn_cb(NULL);
		assert(lv_screen_active() == statspage_screen);
		// The clock is set back to before it: then that is the present.
		time_t then = frozen_time;
		frozen_time = date(2026, 1, 13);
		leave_future();
		assert(!looking_at);
		frozen_time = then;
		click_word(STATS_YEAR);
		break;
	case 24:
		assert(data->period == STATS_YEAR && lv_obj_is_hidden(arrows[0][0]) && lv_obj_is_hidden(arrows[0][1]));
		library_stats_record(library_stats_session(), test_paths[2], "2024-12-31", 60, 1);
		last_refresh = lv_tick_get() - 15001;
		break;
	case 25:
		lv_obj_send_event(arrows[0][0], LV_EVENT_CLICKED, NULL);
		lv_obj_send_event(arrows[0][0], LV_EVENT_CLICKED, NULL);
		assert(looking_at == date(2024, 1, 1) && lv_obj_is_hidden(arrows[0][0]));
		puts("SHOT stats-year-before");
		break;
	case 26:
		assert(!strcmp(lv_label_get_text(ranges[0]), "1 play · 2024") && year_today() == -1);
		assert(data->year_daily_plays[365] == 1);
		click_word(STATS_YEAR); // the word that is lit
		assert(!looking_at && changing_period);
		click_word(STATS_WEEK);
		puts("PASS: weeks, months and years before this one, by arrows, in the lists too, and back");
		break;
	case 27:
		assert(data && data->period == STATS_WEEK && !changing_period);
		assert(lv_obj_get_scrollbar_mode(bodies[0]) == LV_SCROLLBAR_MODE_AUTO &&
		       lv_obj_get_scroll_y(bodies[0]) == 0);
		puts("PASS: Week/Month/Year/All transitions stop scrolling and rebuild bars; cover cache reuses "
		     "images, protects pinned entries and clears on SD changes");
		// Starts on a row, so that this also finds a swipe taken for a tap.
		finger_drag(300, 640, -40, 0);
		assert(period == STATS_WEEK && lv_screen_active() == statspage_screen);
		finger_drag(300, 640, 0, -200);
		assert(period == STATS_WEEK && lv_obj_get_scroll_y(bodies[0]) > 0);
		lv_obj_stop_scroll_anim(bodies[0]);
		finger_drag(300, 640, -200, 0);
		assert(period == STATS_MONTH && changing_period && lv_screen_active() == statspage_screen);
		break;
	case 28:
		assert(data->period == STATS_MONTH && !changing_period);
		assert(lv_obj_get_style_translate_x(bodies[0], 0) == 0);
		finger_drag(100, 640, 200, 0);
		assert(period == STATS_WEEK && lv_screen_active() == statspage_screen);
		puts("PASS: a swipe changes the period, a short one and a scroll do not, and none opens a row");
		break;
	case 29:
		assert(data->period == STATS_WEEK && !changing_period);
		finger_drag(100, 640, 250, 0);
		assert(period == STATS_WEEK);
		break;
	case 30:
		assert(lv_screen_active() != statspage_screen); // it went back
		switch_screen(statspage_screen);
		click_word(STATS_ALL);
		break;
	case 31:
		assert(data->period == STATS_ALL && !changing_period && !player_sheet_is_open());
		finger_drag(400, 640, -300, 0);
		assert(period == STATS_ALL);
		break;
	case 32:
		assert(player_sheet_is_open());
		puts("PASS: at the ends a swipe goes back, or opens the player");
		player_sheet_close(false);
		switch_screen(pickspage_screen);
		break;
	case 33: {
		// The four albums to pick from stay through a card that is pulled and put back.
		lv_obj_t *word = test_find_label(pickspage_screen, "four others");
		assert(word && !lv_obj_is_hidden(word));
		picked(picks);
		assert(picks[0][0] && picks[3][0] && strcmp(picks[0], picks[3]));
		library_close();
		break;
	}
	case 34: {
		lv_obj_t *note = test_find_label(pickspage_screen, "No microSD card inserted");
		assert(note && !lv_obj_is_hidden(note));
		assert(lv_obj_is_hidden(test_find_label(pickspage_screen, "four others")));
		assert(library_open(test_db));
		break;
	}
	case 35: {
		char now[4][256];
		picked(now);
		assert(!memcmp(now, picks, sizeof(now)));
		lv_obj_send_event(test_find_label(pickspage_screen, "four others"), LV_EVENT_CLICKED, NULL);
		break;
	}
	case 36: {
		char now[4][256];
		picked(now);
		for (int i = 0; i < 4; i++)
			for (int j = 0; j < 4; j++)
				assert(now[i][0] && strcmp(now[i], picks[j]));
		puts("PASS: albums to pick from, dealt again, and kept while the card is away");
		fflush(stdout);
		exit(0);
	}
	}
	fflush(stdout);
}
void __wrap_gui_init(gui_config_t *cfg) {
	__real_gui_init(cfg);
	lv_timer_create(test_tick, 1800, NULL);
}
