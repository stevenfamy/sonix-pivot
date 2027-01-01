#include "metrohome.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/music.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/homepanel.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/shell/pagetimer.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/streaming/globe.h"
#include "src/gui/streaming/radio_globe.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/power.h"
#include "src/system/library/listeningstats.h"
#include "src/system/streaming/radio.h"

// Room on the left for the album art strip; the words start after it.
#define METRO_STRIP_W 96
#define METRO_TOP_PAD 12
#define METRO_ROW_GAP 6
#define METRO_COVER_SIZE 80
#define METRO_COVER_X 8
// The section subtitles name this many, so they end on a whole word.
#define METRO_SUBTITLE_NAMES 4
// The subtitle sits this far up into the word's line, under its descenders,
// the way the Zune set them.
#define METRO_SUBTITLE_PULL 16
#define METRO_WORD_TAIL 8 // a "g" reaches below its line; what is under it stays put
#define METRO_CJK_LIFT 8  // kana and CJK stand a little below the line with their whole width

// Each row holds the word, then the subtitle.
#define ROW_WORD_CHILD 0
#define ROW_SUBTITLE_CHILD 1

static lv_obj_t *metro_view;
static lv_obj_t *metro_list;
static lv_obj_t *metro_screen;
static lv_obj_t *metro_cover;
static unsigned cover_shown_revision = ~0u;
static lv_obj_t *metro_globe; // in its place, for a station

static void action_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return; // a swipe across the row, not a tap on it
	}
	void (*action)(void) = (void (*)(void))lv_event_get_user_data(e);
	action();
}

static lv_obj_t *find_row(const char *label_tag) {
	if (!metro_list) return NULL;
	uint32_t count = lv_obj_get_child_count(metro_list);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *row = lv_obj_get_child(metro_list, i);
		const char *tag = lv_obj_get_user_data(row);
		if (tag && !strcmp(tag, label_tag)) return row;
	}
	return NULL;
}

void metrohome_set_subtitle(lv_obj_t *view, const char *label_tag, const char *text) {
	(void)view;
	lv_obj_t *row = find_row(label_tag);
	if (!row) return;
	lv_obj_t *subtitle = lv_obj_get_child(row, ROW_SUBTITLE_CHILD);
	lv_label_set_text(subtitle, text);
	// No subtitle, no blank line under the word.
	bool shown = text[0] != '\0';
	lv_obj_set_hidden(subtitle, !shown);
	lv_obj_set_style_pad_bottom(row, -METRO_WORD_TAIL - (shown ? METRO_SUBTITLE_PULL : 0), 0);
}

// "WI-FI BLUETOOTH ...", for a page whose words are always the same.
static void set_names_subtitle(const char *label_tag, const char *const tags[METRO_SUBTITLE_NAMES]) {
	const char *names[METRO_SUBTITLE_NAMES];
	for (int i = 0; i < METRO_SUBTITLE_NAMES; i++) {
		names[i] = tr(tags[i]);
	}
	char text[256];
	metro_join_upper(names, METRO_SUBTITLE_NAMES, text, sizeof text);
	metrohome_set_subtitle(metro_view, label_tag, text);
}

// "ALL TRACKS ALBUMS ARTISTS ..." from the sections a page shows, in its order.
static void set_section_subtitle(const char *label_tag, tile_order_t *order) {
	const char *names[TILE_ORDER_MAX];
	int count = tile_order_count(order, TILE_VISIBLE);
	if (count > METRO_SUBTITLE_NAMES) count = METRO_SUBTITLE_NAMES;
	for (int i = 0; i < count; i++) {
		names[i] = tr(order->choices[tile_order_at(order, TILE_VISIBLE, i)].entry.label);
	}
	char text[256];
	metro_join_upper(names, count, text, sizeof text);
	metrohome_set_subtitle(metro_view, label_tag, text);
}

// The word, in the larger Metro size that fits beside the strip: Selawik at
// 80px is wider than the list for words like "audiobooks", and those drop to
// 60px instead of running off the screen.
// ponytail: two sizes; a word too wide even at 60px is clipped.
static void set_word(lv_obj_t *word, const char *text) {
	lv_label_set_text(word, text);
	const lv_font_t *font = fonts_metro(true);
	lv_point_t size;
	lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	if (size.x > lv_obj_get_style_width(metro_list, 0)) {
		font = fonts_metro_fit();
	}
	lv_obj_set_style_text_font(word, font, 0);
	bool cjk = (unsigned char)text[0] >= 0xE3; // U+3000 and up
	lv_obj_set_style_translate_y(word, cjk ? -METRO_CJK_LIFT : 0, 0);
}

// The words again from their tags, and the section subtitles. A language
// change relabels every label in place, which leaves these capitalised or in
// the old language; the next visit home puts them right.
static void refresh_rows(void) {
	uint32_t count = metro_list ? lv_obj_get_child_count(metro_list) : 0;
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *row = lv_obj_get_child(metro_list, i);
		char text[128];
		metro_lower(tr(lv_obj_get_user_data(row)), text, sizeof text);
		set_word(lv_obj_get_child(row, ROW_WORD_CHILD), text);
	}
	set_section_subtitle("music", &music_tile_order);
	set_section_subtitle("more", &app_tile_order);
	set_names_subtitle("wireless", (const char *const[]){"wi_fi", "bluetooth", "airplay", "transfer"});
	set_names_subtitle("settings", (const char *const[]){"appearance", "settings_screen", "language", "settings_keys"});
}

// This week's listening time under "stats". The read is a heavy query, so it
// runs on its own thread and hands the one number back through gui_post.
// ponytail: reads the whole stats struct for one number; add a seconds-only
// query if it shows up in profiling.
typedef struct {
	bool available;
	unsigned session;
	double seconds;
	unsigned revision; // what the library held when the read was asked for
	int day;
} week_total_t;

static atomic_bool stats_busy;

// What the subtitle shows now, so a visit home with nothing new to count does
// not run the read (and hold the library lock) again.
static bool shown_valid;
static unsigned shown_session, shown_revision;
static int shown_day;

static int local_day(void) {
	time_t now = time(NULL);
	struct tm local;
	localtime_r(&now, &local);
	return local.tm_year * 366 + local.tm_yday;
}

static void stats_done(void *user) {
	week_total_t *total = user;
	// A result from a card that has since been swapped out says nothing, and
	// neither does no library at all: blank, never the last card's number.
	bool current = total->session == library_stats_session();
	char text[64];
	metro_stats_subtitle(total->available, current, total->seconds, tr("stats_week"), text, sizeof text);
	metrohome_set_subtitle(metro_view, "stats", text);
	shown_valid = total->available && current;
	shown_session = total->session;
	shown_revision = total->revision;
	shown_day = total->day;
	free(total);
}

static void *stats_worker(void *arg) {
	week_total_t *total = arg;
	thread_be_low_priority("metro stats");
	listening_stats_t *stats = malloc(sizeof(*stats));
	if (stats) {
		library_stats_read(STATS_WEEK, time(NULL), stats);
		total->available = stats->available;
		total->session = stats->session;
		total->seconds = stats->seconds;
		free(stats);
	}
	// Cleared here, not in stats_done, so a dropped post cannot leave it set.
	atomic_store(&stats_busy, false);
	if (!gui_post(stats_done, total)) {
		free(total);
	}
	return NULL;
}

static void request_week_total(void) {
	if (!find_row("stats")) return; // not on the home screen: nothing to show it on
	unsigned revision = library_stats_revision();
	int day = local_day();
	if (shown_valid && shown_session == library_stats_session() && shown_revision == revision && shown_day == day) {
		return; // nothing listened to since the number on screen
	}
	if (atomic_exchange(&stats_busy, true)) return; // one read at a time
	week_total_t *total = calloc(1, sizeof(*total));
	if (total) {
		total->revision = revision;
		total->day = day;
	}
	pthread_t thread;
	if (total && pthread_create(&thread, NULL, stats_worker, total) == 0) {
		pthread_detach(thread);
		return;
	}
	free(total);
	atomic_store(&stats_busy, false);
}

// Where the station is, as a small globe. False with no station loaded.
static bool refresh_globe(void) {
	if (!metro_globe) return false;
	static unsigned shown_serial;
	bool live = radio_is_active();
	unsigned serial = radio_now_serial();
	radio_station_t station;
	if (live && (lv_obj_is_hidden(metro_globe) || serial != shown_serial) && radio_current_station(&station)) {
		shown_serial = serial;
		radio_globe_point(metro_globe, &station, false);
	}
	lv_obj_set_hidden(metro_globe, !live);
	globe_set_active(metro_globe, live);
	if (live && power_screen_is_on()) globe_update_daylight(metro_globe);
	return live;
}

// The playing album's art in the strip; hidden when nothing is loaded or the
// track has none. The image is the player's, borrowed until the next track.
static void refresh_cover(void) {
	unsigned revision = player_cover_revision();
	if (refresh_globe()) {
		// Under the globe, for its tap: a station has no cover.
		if (cover_shown_revision != ~0u) lv_image_set_src(metro_cover, NULL); // which draws it again
		lv_obj_set_hidden(metro_cover, false);
		cover_shown_revision = ~0u;
		return;
	}
	if (revision == cover_shown_revision) return;
	cover_shown_revision = revision;
	const lv_image_dsc_t *art = player_cover_image();
	lv_image_set_src(metro_cover, art);
	lv_obj_set_hidden(metro_cover, art == NULL);
}

void metrohome_release_artwork(void) {
	if (!metro_cover) return;
	lv_image_set_src(metro_cover, NULL);
	lv_obj_set_hidden(metro_cover, true);
	cover_shown_revision = ~0u; // look again once the next cover lands
}

static void cover_timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == metro_screen) {
		refresh_cover();
	}
}

static void cover_clicked_cb(lv_event_t *e) {
	(void)e;
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	player_sheet_open(true);
}

static void screen_loaded_cb(lv_event_t *e) {
	(void)e;
	refresh_rows();
	refresh_cover();
	homepanel_shown();
	request_week_total();
}

static bool read_word(lv_obj_t *row, pageflip_word_t *word) {
	lv_area_t view;
	lv_obj_get_coords(metro_view, &view);
	lv_obj_t *label = lv_obj_get_child(row, ROW_WORD_CHILD);
	if (!pageflip_word_read(label, view.y1, word)) return false;
	// The subtitle is drawn over the last rows of the word's line.
	if (!lv_obj_is_hidden(lv_obj_get_child(row, ROW_SUBTITLE_CHILD))) {
		word->area.y2 -= METRO_SUBTITLE_PULL + METRO_WORD_TAIL + lv_obj_get_style_translate_y(label, 0);
	}
	return word->area.y2 >= word->area.y1;
}

bool metrohome_word(const char *label_tag, pageflip_word_t *word) {
	lv_obj_t *row = find_row(label_tag);
	return row && !homepanel_is_open() && read_word(row, word);
}

// Round the row's own handler: the page it opens grows out of its word.
static void word_out_cb(lv_event_t *e) {
	pageflip_word_t word;
	pageflip_from_word(read_word(lv_event_get_current_target(e), &word) ? &word : NULL);
}

static void word_over_cb(lv_event_t *e) {
	(void)e;
	pageflip_from_word(NULL);
}

static void add_row(const grid_entry_t *entry) {
	lv_obj_t *row = lv_obj_create(metro_list);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_clickable(row, true);
	lv_obj_set_scrollable(row, false);
	// Presses go on to the view, which carries the player and back swipes.
	lv_obj_set_event_bubble(row, true);
	lv_obj_set_user_data(row, (void *)entry->label);

	char text[128];
	lv_obj_t *word = lv_label_create(row);
	metro_lower(tr(entry->label), text, sizeof text);
	lv_label_set_long_mode(word, LV_LABEL_LONG_CLIP);
	lv_obj_set_width(word, lv_pct(100));
	lv_obj_set_style_pad_bottom(word, METRO_WORD_TAIL, 0);
	lv_obj_set_style_pad_bottom(row, -METRO_WORD_TAIL, 0);
	lv_obj_set_overflow_visible(row, true);
	lv_obj_add_style(word, &theme_style_text, 0);
	set_word(word, text);

	lv_obj_t *subtitle = lv_label_create(row);
	lv_label_set_text(subtitle, "");
	lv_label_set_long_mode(subtitle, LV_LABEL_LONG_CLIP);
	lv_obj_set_width(subtitle, lv_pct(100));
	lv_obj_add_style(subtitle, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(subtitle, fonts_metro(false), 0);
	lv_obj_set_style_translate_y(subtitle, -METRO_SUBTITLE_PULL - METRO_WORD_TAIL, 0);
	lv_obj_set_hidden(subtitle, true);

	lv_obj_add_event_cb(row, word_out_cb, LV_EVENT_CLICKED, NULL);
	// The entries array is the caller's and short-lived: keep only what the
	// tap needs, as the grid's tiles do.
	if (entry->target) {
		lv_obj_add_event_cb(row, switch_screen_cb, LV_EVENT_CLICKED, *entry->target);
	} else if (entry->action) {
		lv_obj_add_event_cb(row, action_cb, LV_EVENT_CLICKED, (void *)entry->action);
	} else {
		lv_obj_add_style(word, &theme_style_text_dim, 0);
	}
	lv_obj_add_event_cb(row, word_over_cb, LV_EVENT_CLICKED, NULL);
}

void metrohome_set_entries(lv_obj_t *view, const grid_entry_t *entries, int count) {
	(void)view;
	if (!metro_list) return;
	lv_obj_clean(metro_list);
	shown_valid = false; // the new rows say nothing yet
	for (int i = 0; i < count; i++) {
		add_row(&entries[i]);
	}
	refresh_rows();
}

lv_obj_t *metrohome_build(lv_obj_t *screen, gui_config_t *cfg) {
	lv_obj_add_style(screen, &theme_style_screen, 0);
	lv_obj_t *view = lv_obj_create(screen);
	lv_obj_remove_style_all(view);
	lv_obj_set_size(view, cfg->screen_width, cfg->screen_height - cfg->top_bar_height);
	lv_obj_set_pos(view, 0, cfg->top_bar_height);
	lv_obj_set_style_bg_color(view, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(view, LV_OPA_COVER, 0);
	lv_obj_set_scroll_dir(view, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(view, LV_SCROLLBAR_MODE_ACTIVE);
	lv_obj_set_scroll_elastic(view, false);

	lv_obj_t *list = lv_obj_create(view);
	lv_obj_remove_style_all(list);
	lv_obj_set_size(list, cfg->screen_width - METRO_STRIP_W, LV_SIZE_CONTENT);
	lv_obj_set_pos(list, METRO_STRIP_W, 0);
	lv_obj_set_style_pad_top(list, METRO_TOP_PAD, 0);
	lv_obj_set_style_pad_bottom(list, METRO_TOP_PAD, 0);
	lv_obj_set_style_pad_row(list, METRO_ROW_GAP, 0);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scrollable(list, false);
	lv_obj_set_event_bubble(list, true);

	lv_obj_t *cover = lv_image_create(view);
	lv_obj_set_size(cover, METRO_COVER_SIZE, METRO_COVER_SIZE);
	lv_obj_set_pos(cover, METRO_COVER_X, METRO_TOP_PAD + 8);
	lv_image_set_inner_align(cover, LV_IMAGE_ALIGN_CONTAIN);
	lv_obj_set_clickable(cover, true);
	lv_obj_set_event_bubble(cover, true);
	lv_obj_add_event_cb(cover, cover_clicked_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_set_hidden(cover, true);

	metro_globe = globe_create(view, METRO_COVER_SIZE, METRO_COVER_SIZE, METRO_COVER_SIZE);
	if (metro_globe) {
		lv_obj_set_pos(metro_globe, METRO_COVER_X, METRO_TOP_PAD + 8);
		lv_obj_set_clickable(metro_globe, false); // the cover's tap, and the page's swipes
		lv_obj_set_hidden(metro_globe, true);
	}

	metro_view = view;
	metro_list = list;
	metro_screen = screen;
	metro_cover = cover;
	lv_timer_t *cover_timer = lv_timer_create(cover_timer_cb, 500, NULL);
	pagetimer_bind(cover_timer, screen, NULL);
	power_pause_in_standby(cover_timer);

	homepanel_build(screen, view, cfg);
	player_sheet_attach_drag(view, true);
	switcher_attach_back_gesture(view);
	lv_obj_add_event_cb(screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	return view;
}

