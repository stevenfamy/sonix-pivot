#include "radiopage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/azindex.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/pagetimer.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/library/library.h"
#include "src/system/net/wifi.h"
#include "src/system/streaming/radio.h"

lv_obj_t *radiopage_screen;
lv_obj_t *radiolist_screen; // the stations of one country, language or genre, and what a search found
lv_obj_t *radiosearch_screen;

// The lists are windowed like every other long list here: a fixed pool of row
// widgets rides the scroll position. Two hundred stations is well past the
// point where building a widget per entry is felt on this hardware.
#define ROW_HEIGHT 76
#define ROW_PITCH (ROW_HEIGHT + 8)
#define ROW_POOL 12

#define POLL_MS 300
#define WIFI_EVERY 3 // polls, to look whether there is a network

// The words of the page: three lists from the card, then the directory's.
enum { WORD_FAVOURITES, WORD_RECENT, WORD_CUSTOM, WORD_COUNTRY, WORD_LANGUAGE, WORD_GENRE, WORDS };
static const char *const WORD_TAGS[WORDS] = {"favourites", "radio_recent", "radio_custom",
											 "radio_country", "language", "genre"};
static int lit = WORD_FAVOURITES;

static gui_config_t *g_cfg;
static int page_top; // where the lists start, under the words
static int row_width;

static pivothead_t head;
static lv_obj_t *search_btn;
static lv_obj_t *offline_body; // in place of the directory's lists without a network
static bool connected;

static lv_obj_t *search_field;
static keyboard_t *search_keyboard;

static bool turn(int step, bool now);
static void show_word(int word, bool slide);

static bool word_is_terms(int word) { return word >= WORD_COUNTRY; }

static radio_browse_t word_browse(int word) {
	return word == WORD_COUNTRY ? RADIO_BROWSE_COUNTRIES : word == WORD_LANGUAGE ? RADIO_BROWSE_LANGUAGES : RADIO_BROWSE_GENRES;
}

static bool wifi_is_connected(void) {
#ifdef HOST_BUILD
	// The simulator runs on a machine with a network and no wlan0 to ask about.
	// A file in its folder takes the network away.
	return access("nowifi", F_OK) != 0;
#else
	wifi_status_t status;
	wifi_get_status(&status);
	return status.state == WIFI_STATE_CONNECTED && status.ip[0] != '\0';
#endif
}

static void set_message(lv_obj_t *label, const char *text) {
	if (text) {
		lv_label_set_text(label, tr(text));
	}
	lv_obj_set_hidden(label, text == NULL);
}

// The first row to bind: one of overdraw above what is in view.
static int first_row(lv_obj_t *list, int count) {
	int first = lv_obj_get_scroll_y(list) / ROW_PITCH - 1;
	first = LV_MIN(first, count - ROW_POOL);
	return LV_MAX(first, 0);
}

// ---------------------------------------------------------------------------
// What has been asked of the directory
//
// One request at a time. Its number says whether an answer is still the one
// wanted: words change faster than the network answers.
// ---------------------------------------------------------------------------

static struct {
	enum { ASKED_NOTHING, ASKED_TERMS, ASKED_STATIONS } what;
	unsigned number;
	radio_browse_t browse; // for terms
	bool append;		   // for stations: a continuation, not a fresh list
} asked;

// ---------------------------------------------------------------------------
// The countries, the languages and the genres
//
// Listed alphabetically, either way round, in the music library's own
// collation: accents folded, a leading article skipped when the library skips
// them. The letters (azindex.h) come from the same collation, so each points at
// the rows it names. All three are kept once they have been read.
// ---------------------------------------------------------------------------

typedef struct {
	radio_term_t terms[300];
	int count;
	int first[LIBRARY_INDEX_BUCKETS]; // where each letter starts, -1 for none
	int scroll;
	bool failed; // asked for and not answered, since the word was opened
} terms_t;

typedef struct {
	lv_obj_t *button;
	lv_obj_t *name;
	lv_obj_t *line;
	int index;
} term_row_t;

static terms_t kept[3];
static radio_browse_t browse; // the one on the list
static lv_obj_t *term_list;
static lv_obj_t *term_body;
static lv_obj_t *term_message;
static term_row_t term_rows[ROW_POOL];
static lv_obj_t *sort_btn; // A-Z / Z-A
static azindex_t *term_index;

// Which of the three run Z-A, one bit per radio_browse_t, kept across restarts
// like the track lists' direction.
static bool terms_desc(radio_browse_t kind) { return (config_get_int("radio", "sort_desc", 0) & (1L << kind)) != 0; }

// The sort keys of the terms being sorted: qsort takes no context.
static char (*sort_keys)[LIBRARY_SORT_KEY_MAX];

static int term_order(const void *a, const void *b) {
	int x = *(const int *)a;
	int y = *(const int *)b;
	int order = strcmp(sort_keys[x], sort_keys[y]);
	return order ? order : x - y;
}

static void terms_sort(radio_browse_t kind) {
	terms_t *t = &kept[kind];
	bool desc = terms_desc(kind);
	for (int i = 0; i < LIBRARY_INDEX_BUCKETS; i++) {
		t->first[i] = -1;
	}
	if (t->count == 0) {
		return;
	}

	int *order = malloc((size_t)t->count * sizeof(*order));
	radio_term_t *sorted = malloc((size_t)t->count * sizeof(*sorted));
	sort_keys = malloc((size_t)t->count * sizeof(*sort_keys));
	if (sort_keys && order && sorted) {
		for (int i = 0; i < t->count; i++) {
			library_sort_key(t->terms[i].label, sort_keys[i], sizeof(sort_keys[i]));
			order[i] = i;
		}
		qsort(order, (size_t)t->count, sizeof(*order), term_order);
		for (int i = 0; i < t->count; i++) {
			int from = order[desc ? t->count - 1 - i : i];
			sorted[i] = t->terms[from];
			int bucket = library_index_slot(library_index_letter_of_key(sort_keys[from]));
			// The first row of a letter is where it starts reading down,
			// whichever way round the list runs.
			if (t->first[bucket] < 0) {
				t->first[bucket] = i;
			}
		}
		memcpy(t->terms, sorted, (size_t)t->count * sizeof(*sorted));
	}
	free(sort_keys);
	free(order);
	free(sorted);
	sort_keys = NULL;
}

static void term_row_bind(term_row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	const terms_t *t = &kept[browse];
	row->index = index;
	bool there = index >= 0 && index < t->count;
	lv_obj_set_hidden(row->button, !there);
	if (!there) {
		return;
	}
	lv_obj_set_y(row->button, index * ROW_PITCH);
	metrolist_name(row->name, t->terms[index].label, row_width, 1);
	int stations = t->terms[index].stationcount;
	if (stations == 1) {
		lv_label_set_text(row->line, tr("radio_station_one"));
	} else {
		lv_label_set_text_fmt(row->line, tr("radio_station_count"), stations);
	}
}

static void terms_window(void) {
	int count = kept[browse].count;
	int first = first_row(term_list, count);
	for (int i = first; i < first + ROW_POOL; i++) {
		term_row_bind(&term_rows[i % ROW_POOL], i < count ? i : -1);
	}
}

static void terms_scrolled_cb(lv_event_t *e) {
	(void)e;
	// A sideways drag that pulls the player in moves the list too.
	if (metrolist_dragged()) {
		return;
	}
	kept[browse].scroll = lv_obj_get_scroll_y(term_list);
	terms_window();
	azindex_flash(term_index, (LV_MAX(kept[browse].scroll, 0) + ROW_PITCH / 2) / ROW_PITCH);
}

static void terms_jump(void *user, int bucket) {
	(void)user;
	lv_obj_scroll_to_y(term_list, kept[browse].first[bucket] * ROW_PITCH, LV_ANIM_OFF);
}

// Draws the list of `browse`, where it was left.
static void terms_draw(void) {
	const terms_t *t = &kept[browse];
	int scroll = t->scroll;
	azindex_close(); // another list, or this one the other way round
	lv_image_set_src(lv_obj_get_child(sort_btn, 0), terms_desc(browse) ? &icon_sort_za : &icon_sort_az);
	set_message(term_message, t->count ? NULL : t->failed ? "radio_directory_unreachable" : "loading");
	for (int i = 0; i < ROW_POOL; i++) {
		term_rows[i].index = -2; // what an entry says may have changed
	}
	lv_obj_set_height(term_body, LV_MAX(t->count * ROW_PITCH, 1));
	lv_obj_update_layout(term_list);
	lv_obj_scroll_to_y(term_list, scroll, LV_ANIM_OFF);
	kept[browse].scroll = scroll;
	terms_window();
	azindex_set_rows(term_index, t->first, t->count);
}

static void sort_clicked_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged()) {
		return;
	}
	config_set_int("radio", "sort_desc", config_get_int("radio", "sort_desc", 0) ^ (1L << browse));
	config_save();
	terms_sort(browse);
	kept[browse].scroll = 0;
	terms_draw();
}

// Asks for the lit list when it is not there yet. Called from the poll and not
// when a word is lit, so that words only passed on the way ask for nothing.
static void terms_ask(void) {
	const terms_t *t = &kept[browse];
	if (!word_is_terms(lit) || !connected || t->count || t->failed ||
		(asked.what == ASKED_TERMS && asked.browse == browse)) {
		return;
	}
	asked.what = ASKED_TERMS;
	asked.browse = browse;
	asked.number = radio_request_terms(browse);
}

static void terms_take(void) {
	terms_t *t = &kept[asked.browse];
	if (radio_job_state() == RADIO_JOB_OK) {
		t->count = radio_get_terms(t->terms, (int)(sizeof(t->terms) / sizeof(t->terms[0])));
	}
	t->failed = t->count == 0;
	t->scroll = 0;
	terms_sort(asked.browse);
	if (asked.browse == browse) {
		terms_draw();
	}
}

// ---------------------------------------------------------------------------
// The stations
//
// One list, on the page for the three that come from the card and on a screen
// of its own for the ones of the directory.
// ---------------------------------------------------------------------------

typedef enum {
	LIST_FAVOURITES,
	LIST_RECENT,
	LIST_CUSTOM,   // the stations written down in radio.txt
	LIST_STATIONS, // the stations of a country, a language or a genre
	LIST_SEARCH,
} list_mode_t;

typedef struct {
	lv_obj_t *button;
	lv_obj_t *name;
	lv_obj_t *line;
	lv_obj_t *menu_btn; // the three dots, on the favourites only
	int index;
} row_t;

static lv_obj_t *station_list;
static lv_obj_t *station_body;
static lv_obj_t *station_message;
static lv_obj_t *list_title; // of radiolist_screen
static row_t rows[ROW_POOL];
static list_mode_t list_mode;

// Four pages held at once. A country can hold thousands of stations, so the
// list is paged rather than capped: the next hundred are asked for when the
// user scrolls near the bottom. Four hundred rows is not a ceiling anyone
// reaches by dragging a finger, and it is under half a megabyte.
#define RADIO_MAX_HELD (4 * RADIO_PAGE_SIZE)
static radio_station_t stations[RADIO_MAX_HELD];
static int station_count;

// What the directory's list is, so the next page can be asked for.
static char page_value[128]; // the term, or the search text
static radio_browse_t page_browse;
static int page_offset; // where the next page starts, in the server's terms
static bool page_more;	// the last page came back full: there may be more

static unsigned store_seen; // radio_store_serial() when the list was read

// radio.txt's headings: a line of grey text over the first station of each
// group, in the gap the group's rows are pushed down by. Only that list has
// them, so only that list's rows are placed from a table rather than at a
// fixed pitch.
#define HEADING_HEIGHT 56
static int custom_row_y[RADIO_CUSTOM_MAX];
static lv_obj_t *heading_labels[RADIO_CUSTOM_MAX];
static int heading_count;

// The station that is loaded, playing or stopped, has its name in the accent
// colour, as in Music. radio.txt marks its line by position, since the same
// address can be written down twice (-1 for none); every other list marks the
// station by who it is: its uuid, or its address when it has none.
static int marked_custom = -1;
static char marked_station[RADIO_URL_MAX];

static const char *station_key(const radio_station_t *s) { return s->uuid[0] ? s->uuid : s->url; }

// True when the answer differs from the one the rows were marked with.
static bool marks_read(void) {
	int custom = list_mode == LIST_CUSTOM ? radio_custom_current_index() : -1;
	radio_station_t now;
	const char *key = radio_current_station(&now) ? station_key(&now) : "";
	if (custom == marked_custom && strcmp(key, marked_station) == 0) {
		return false;
	}
	marked_custom = custom;
	snprintf(marked_station, sizeof(marked_station), "%s", key);
	return true;
}

static void row_mark(row_t *row) {
	bool marked = false;
	if (row->index >= 0 && row->index < station_count) {
		marked = list_mode == LIST_CUSTOM ? row->index == marked_custom
										  : marked_station[0] && strcmp(station_key(&stations[row->index]), marked_station) == 0;
	}
	lv_obj_set_style_text_color(row->name, marked ? theme()->accent : theme()->text_primary, 0);
}

// "MP3 320 · Indonesia", or what of it is known.
static void station_line(const radio_station_t *s, char *out, size_t size) {
	char quality[32] = "";
	if (s->codec[0] && strcasecmp(s->codec, "unknown") != 0) {
		// The rate of a lossless stream says nothing about it.
		if (s->bitrate > 0 && strncasecmp(s->codec, "FLAC", 4) != 0) {
			snprintf(quality, sizeof(quality), "%s %d", s->codec, s->bitrate);
		} else {
			snprintf(quality, sizeof(quality), "%s", s->codec);
		}
	}
	char country[96] = "";
	if (s->country[0] || s->country_name[0]) {
		radio_country_label(s->country_name, s->country, country, sizeof(country));
	}
	snprintf(out, size, "%s%s%s", quality, quality[0] && country[0] ? " \xC2\xB7 " : "", country);
}

static void row_bind(row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	row->index = index;
	bool there = index >= 0 && index < station_count;
	lv_obj_set_hidden(row->button, !there);
	if (!there) {
		return;
	}

	const radio_station_t *s = &stations[index];
	bool menu = list_mode == LIST_FAVOURITES; // the one list a row can be taken out of
	lv_obj_set_y(row->button, list_mode == LIST_CUSTOM ? custom_row_y[index] : index * ROW_PITCH);
	metrolist_name(row->name, s->name, row_width - (menu ? 52 + METROLIST_GAP : 0), 1);
	char line[160];
	station_line(s, line, sizeof(line));
	lv_label_set_text(row->line, line);
	lv_obj_set_hidden(row->line, !line[0]);
	lv_obj_set_hidden(row->menu_btn, !menu);
	row_mark(row);

	// A station that cannot be played is drawn faint: still there, still
	// tappable (it says why), but plainly not one of the ones that will.
	lv_obj_set_style_opa(row->button, radio_station_problem(s) ? LV_OPA_50 : LV_OPA_COVER, 0);
}

static void stations_window(void) {
	int first = first_row(station_list, station_count);
	if (list_mode == LIST_CUSTOM && heading_count > 0) {
		// The first row whose bottom is below the top of the view, and one
		// before it, as the fixed pitch would give.
		int scroll = lv_obj_get_scroll_y(station_list);
		for (first = 0; first < station_count && custom_row_y[first] + ROW_HEIGHT <= scroll;) {
			first++;
		}
		first = LV_MAX(LV_MIN(first - 1, station_count - ROW_POOL), 0);
	}
	for (int i = first; i < first + ROW_POOL; i++) {
		row_bind(&rows[i % ROW_POOL], i < station_count ? i : -1);
	}
}

// The headings of radio.txt, made again with the list. The labels belong to
// this list alone, so any other list clears them.
static int headings_layout(void) {
	for (int i = 0; i < heading_count; i++) {
		lv_obj_delete(heading_labels[i]);
	}
	heading_count = 0;
	if (list_mode != LIST_CUSTOM) {
		return station_count * ROW_PITCH;
	}
	int y = 0;
	for (int i = 0; i < station_count; i++) {
		char text[RADIO_NAME_MAX];
		if (radio_custom_heading(i, text, sizeof(text))) {
			lv_obj_t *label = lv_label_create(station_body);
			lv_label_set_text(label, text);
			lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
			lv_obj_set_size(label, row_width, lv_font_get_line_height(fonts_metro_line()));
			lv_obj_add_style(label, &theme_style_text_dim, 0);
			lv_obj_set_style_text_font(label, fonts_metro_line(), 0);
			// Close over its own rows rather than midway in the gap, so it
			// reads as their title and not as the previous group's last line.
			lv_obj_set_pos(label, 0, y + HEADING_HEIGHT - lv_font_get_line_height(fonts_metro_line()) - 6);
			heading_labels[heading_count++] = label;
			y += HEADING_HEIGHT;
		}
		custom_row_y[i] = y;
		y += ROW_PITCH;
	}
	return y;
}

// `keep_scroll` tells a page added at the end, or the same list read again,
// from another list.
static void stations_draw(bool keep_scroll, const char *message) {
	marks_read();
	for (int i = 0; i < ROW_POOL; i++) {
		rows[i].index = -2;
	}
	metrolist_set_height(station_list, station_body, headings_layout());
	if (!keep_scroll) {
		lv_obj_scroll_to_y(station_list, 0, LV_ANIM_OFF);
	}
	stations_window();
	set_message(station_message, station_count ? NULL : message);
}

// Reads one of the card's three lists.
static void stations_read_stored(bool keep_scroll) {
	static const char *const EMPTY[] = {"radio_no_favourite_stations", "radio_recent_empty", "radio_custom_empty",
										"radio_custom_no_file"};
	if (list_mode == LIST_CUSTOM && !keep_scroll) {
		// The file is read again every time, so a card edited under the player
		// shows what is on it now rather than what it held at boot.
		radio_custom_reload();
	}
	store_seen = radio_store_serial();
	int count = list_mode == LIST_CUSTOM	? radio_custom_count()
				: list_mode == LIST_RECENT ? radio_recent_count()
										   : radio_fav_count();
	station_count = 0;
	for (int i = 0; i < count && station_count < RADIO_MAX_HELD; i++) {
		radio_station_t *s = &stations[station_count];
		if (list_mode == LIST_CUSTOM   ? radio_custom_get(i, s)
			: list_mode == LIST_RECENT ? radio_recent_get(i, s)
									   : radio_fav_get(i, s)) {
			station_count++;
		}
	}
	// An empty radio.txt and a missing one are different problems and want
	// different sentences: one says the lines could not be read, the other says
	// where to put the file.
	int empty = list_mode == LIST_CUSTOM ? (radio_custom_file_present() ? 2 : 3) : list_mode == LIST_RECENT ? 1 : 0;
	stations_draw(keep_scroll, EMPTY[empty]);
}

static void stations_ask(int offset) {
	asked.what = ASKED_STATIONS;
	asked.append = offset > 0;
	asked.number = list_mode == LIST_SEARCH ? radio_request_search(page_value, offset)
											: radio_request_stations(page_browse, page_value, offset);
}

static void stations_take(void) {
	if (radio_job_state() != RADIO_JOB_OK) {
		page_more = false;
		if (!asked.append) {
			set_message(station_message, "radio_directory_unreachable");
		}
		return;
	}
	if (!asked.append) {
		station_count = 0;
		page_offset = 0;
	}
	station_count += radio_get_stations(&stations[station_count], LV_MIN(RADIO_PAGE_SIZE, RADIO_MAX_HELD - station_count));

	// Whether there is more is about what the server sent, not what survived
	// the filter: a full page with one station dropped from it comes back as
	// ninety-nine, and reading that as "the end" would stop the list there.
	int raw = radio_last_raw_count();
	page_offset += raw;
	page_more = raw >= RADIO_PAGE_SIZE && station_count < RADIO_MAX_HELD;
	stations_draw(asked.append, "radio_no_stations_found");
}

// Opens a list of the directory on its screen.
static void stations_open(list_mode_t mode, const char *value, const char *title) {
	list_mode = mode;
	snprintf(page_value, sizeof(page_value), "%s", value);
	page_more = false;
	station_count = 0;
	lv_label_set_text(list_title, title);
	metrolist_place(station_list, g_cfg, radiolist_screen, settingsrow_content_top(g_cfg));
	lv_obj_set_hidden(station_list, false);
	stations_draw(false, "loading");
	stations_ask(0);
	switch_screen(radiolist_screen);
}

static void stations_scrolled_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged()) {
		return;
	}
	stations_window();
	// Within two screenfuls of the end: the request takes a moment, and arriving
	// at the last row to find the list simply stops is what this prevents.
	if (page_more && asked.what == ASKED_NOTHING && list_mode >= LIST_STATIONS &&
		lv_obj_get_scroll_bottom(station_list) < lv_obj_get_height(station_list)) {
		stations_ask(page_offset);
	}
}

static void station_clicked_cb(lv_event_t *e) {
	const row_t *row = lv_event_get_user_data(e);
	if (metrolist_dragged() || row->index < 0 || row->index >= station_count) {
		return;
	}

	// A station that cannot be played says why, here, instead of being started
	// and failing silently.
	const radio_station_t *station = &stations[row->index];
	const char *problem = radio_station_problem(station);
	if (problem) {
		gui_notify_popup(problem);
		return;
	}

	// Otherwise start it and go to the player: connecting takes a moment, and
	// the player is where that moment is explained. The list goes with it, for
	// previous and next to walk; radio.txt has its own.
	if (list_mode != LIST_CUSTOM) {
		radio_set_list(stations, station_count);
	}
	if (radio_play(station)) {
		player_refresh_now_playing();
		player_sheet_open(true);
	} else {
		gui_notify_popup("radio_cannot_start_the_station");
	}
}

static void term_clicked_cb(lv_event_t *e) {
	const term_row_t *row = lv_event_get_user_data(e);
	if (metrolist_dragged() || row->index < 0 || row->index >= kept[browse].count) {
		return;
	}
	const radio_term_t *term = &kept[browse].terms[row->index];
	page_browse = browse;
	stations_open(LIST_STATIONS, term->name, term->label);
}

// ---------------------------------------------------------------------------
// Removing a favourite
//
// The station and not its row: the confirmation runs after the card has closed,
// and by then the list may have been read again underneath it.
// ---------------------------------------------------------------------------

static radio_station_t menu_station;

static void remove_confirmed(void *user) {
	(void)user;
	if (!radio_fav_remove(&menu_station)) {
		gui_notify_popup("radio_favourites_failed");
		return;
	}
	if (list_mode == LIST_FAVOURITES) {
		stations_read_stored(true);
	}
	player_refresh_now_playing(); // its star is about the same station
}

static void menu_remove_action(void *user) {
	(void)user;
	confirm_show("remove_from_favourites", menu_station.name, "remove", remove_confirmed, NULL);
}

static void station_menu_cb(lv_event_t *e) {
	const row_t *row = lv_event_get_user_data(e);
	if (metrolist_dragged() || row->index < 0 || row->index >= station_count) {
		return;
	}
	menu_station = stations[row->index];
	static const popover_item_t items[] = {
		{"remove_from_favourites", menu_remove_action, NULL},
	};
	popover_show(lv_event_get_current_target(e), items, 1);
}

static void build_lists(void) {
	term_list = metrolist_create(radiopage_screen, g_cfg, page_top, turn, terms_scrolled_cb, &term_body, &term_message);
	station_list =
		metrolist_create(radiopage_screen, g_cfg, page_top, turn, stations_scrolled_cb, &station_body, &station_message);
	for (int i = 0; i < ROW_POOL; i++) {
		term_row_t *term = &term_rows[i];
		term->button = metrolist_row(term_body, ROW_HEIGHT, term_clicked_cb, term);
		metrolist_row_text(term->button, &term->name, &term->line);
		term->index = -1;

		row_t *row = &rows[i];
		row->button = metrolist_row(station_body, ROW_HEIGHT, station_clicked_cb, row);
		metrolist_row_text(row->button, &row->name, &row->line);
		row->menu_btn = metrolist_row_menu(row->button, station_menu_cb, row);
		row->index = -1;
	}
	sort_btn = metrolist_button(radiopage_screen, g_cfg, 1, &icon_sort_az, sort_clicked_cb);
	term_index = azindex_create(term_list, terms_jump, NULL);

	lv_obj_add_style(radiolist_screen, &theme_style_screen, 0);
	list_title = settingsrow_title(radiolist_screen, g_cfg, "radio");
	settingsrow_title_corner_slots(list_title, g_cfg, 0);
}

// ---------------------------------------------------------------------------
// the page
// ---------------------------------------------------------------------------

static lv_obj_t *lit_body(void) {
	return !word_is_terms(lit) ? station_list : connected ? term_list : offline_body;
}

static void show_word(int word, bool slide) {
	bool again = word == lit;
	lit = word;
	connected = wifi_is_connected();
	pivothead_light(&head, WORD_TAGS, word, slide);
	bool terms = word_is_terms(word);
	metrolist_place(station_list, g_cfg, radiopage_screen, page_top);
	lv_obj_set_hidden(station_list, terms);
	lv_obj_set_hidden(term_list, !terms || !connected);
	lv_obj_set_hidden(offline_body, !terms || connected);
	lv_obj_set_hidden(sort_btn, !terms || !connected);
	lv_obj_set_hidden(search_btn, !connected);
	asked.what = ASKED_NOTHING; // whatever else was on its way

	if (!terms) {
		azindex_set_rows(term_index, NULL, 0);
		list_mode_t mode = (list_mode_t)word;
		bool same = again && list_mode == mode;
		list_mode = mode;
		stations_read_stored(same);
		return;
	}
	browse = word_browse(word);
	kept[browse].failed = false; // opened again, asked for again
	if (connected) {
		terms_draw();
	} else {
		azindex_set_rows(term_index, NULL, 0);
	}
}

static bool turn(int step, bool now) {
	int to = lit + step;
	bool there = lv_screen_active() == radiopage_screen && to >= 0 && to < WORDS;
	if (there && now) {
		show_word(to, true);
		pivothead_slide(lit_body(), (step > 0 ? 1 : -1) * lv_obj_get_width(lit_body()) / 3);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	int word = (int)(intptr_t)lv_event_get_user_data(e);
	if (!metrolist_dragged() && word != lit) {
		turn(word - lit, true);
	}
}

static void poll_cb(lv_timer_t *timer) {
	(void)timer;
	bool page = lv_screen_active() == radiopage_screen;
	if (!page && lv_screen_active() != radiolist_screen) {
		return;
	}

	// The Wi-Fi can come and go while the page is open.
	static int polls;
	if (page && ++polls % WIFI_EVERY == 0 && wifi_is_connected() != connected) {
		show_word(lit, false);
	}

	// The mark follows the station, which changes from the player and the side
	// keys as well as from here, and so do the stars and the recent ones.
	if (page && !word_is_terms(lit) && list_mode != LIST_CUSTOM && radio_store_serial() != store_seen) {
		stations_read_stored(true);
	} else if (marks_read()) {
		for (int i = 0; i < ROW_POOL; i++) {
			row_mark(&rows[i]);
		}
	}

	if (page) {
		terms_ask();
	}
	if (asked.what != ASKED_NOTHING && radio_job_done() == asked.number) {
		bool terms = asked.what == ASKED_TERMS;
		asked.what = ASKED_NOTHING;
		if (terms) {
			terms_take();
		} else {
			stations_take();
		}
	}
}

static bool just_opened; // drawn by radiopage_open(): not again once it is there

static void page_loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "radio"); // in the language of now
	if (!just_opened) {
		show_word(lit, false);
	}
	just_opened = false;
}

static void page_unloaded_cb(lv_event_t *e) {
	(void)e;
	just_opened = false;
	pivothead_slide(lit_body(), 0);
}

// The stations you starred, or the last ones played, or a country to start from.
void radiopage_open(void) {
	lit = -1; // from its top
	show_word(radio_fav_count() ? WORD_FAVOURITES : radio_recent_count() ? WORD_RECENT : WORD_COUNTRY, false);
	just_opened = true;
	switch_screen(radiopage_screen);
}

static void wifi_row_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		switch_screen(wifisettings_screen);
	}
}

static void theme_refresh(void) {
	for (int i = 0; i < ROW_POOL; i++) {
		row_mark(&rows[i]);
	}
}

static void search_cb(lv_event_t *e) {
	(void)e;
	lv_textarea_set_text(search_field, "");
	switch_screen(radiosearch_screen);
}

static void build_page(void) {
	lv_obj_set_scrollable(radiopage_screen, false); // or a page swiped right takes its heading along
	lv_obj_add_style(radiopage_screen, &theme_style_screen, 0);
	pivothead_build(&head, radiopage_screen, g_cfg, "radio", g_cfg->screen_width - g_cfg->padding - 2 * METROLIST_BUTTON);
	pivothead_set_heading(&head, "radio");
	player_sheet_attach_drag(head.heading, true);
	for (int i = 0; i < WORDS; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
	}
	search_btn = metrolist_button(radiopage_screen, g_cfg, 0, &icon_search, search_cb);

	offline_body = settingsrow_body(radiopage_screen, g_cfg, page_top);
	settingsrow_line(offline_body, tr("enable_wi_fi_first"));
	settingsrow_add(offline_body, "wi_fi_settings", NULL, wifi_row_cb, NULL);
	player_sheet_attach_drag(offline_body, true);
	pivothead_swipe(offline_body, turn);

	lv_obj_add_event_cb(radiopage_screen, page_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(radiopage_screen, page_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
	pagetimer_bind(lv_timer_create(poll_cb, POLL_MS, NULL), radiopage_screen, radiolist_screen);
	theme_register_refresh(theme_refresh);
}

// ---------------------------------------------------------------------------
// the search page
//
// A field, the keyboard, and that is all: the hits are stations, and there is
// already a page that draws a list of stations.
// ---------------------------------------------------------------------------

static void search_accept_cb(lv_event_t *e) {
	(void)e;
	const char *text = lv_textarea_get_text(search_field);
	if (text && text[0]) {
		stations_open(LIST_SEARCH, text, text);
	}
}

static void search_loaded_cb(lv_event_t *e) {
	(void)e;
	// Back from what was found: the page behind this one has its list again.
	if (lv_obj_get_parent(station_list) != radiopage_screen) {
		show_word(lit, false);
	}
	// A fresh visit opens with the keyboard up and the caret in the field.
	keyboard_reset(search_keyboard);
	keyboard_set_visible(search_keyboard, true);
	lv_obj_add_state(search_field, LV_STATE_FOCUSED);
}

static void build_search_page(gui_config_t *cfg) {
	lv_obj_add_style(radiosearch_screen, &theme_style_screen, 0);
	settingsrow_title(radiosearch_screen, cfg, "radio_search_radio");

	int top = settingsrow_content_top(cfg);

	search_field = lv_textarea_create(radiosearch_screen);
	lv_textarea_set_one_line(search_field, true);
	lv_textarea_set_placeholder_text(search_field, tr("radio_station_name"));
	lv_obj_set_size(search_field, cfg->screen_width - 2 * cfg->padding, 62);
	lv_obj_set_scrollbar_mode(search_field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(search_field, LV_ALIGN_TOP_LEFT, cfg->padding, top);
	lv_obj_add_style(search_field, &theme_style_card, 0);
	lv_obj_set_style_radius(search_field, 0, 0);
	lv_obj_set_style_border_width(search_field, 0, 0);
	lv_obj_set_style_shadow_width(search_field, 0, 0);
	lv_obj_set_style_pad_all(search_field, 14, 0);
	lv_obj_set_style_text_font(search_field, &font_ui_24, 0);
	keyboard_style_caret(search_field);

	// 316 px is the other search page's keyboard height, and the two want to be
	// the same keyboard in the same place.
	search_keyboard = keyboard_create(radiosearch_screen, cfg->screen_width, 316, search_field, &icon_search, NULL,
									  search_accept_cb, NULL);

	lv_obj_add_event_cb(radiosearch_screen, search_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	switcher_attach_back_gesture(radiosearch_screen);
}

void radiopage_init(gui_config_t *cfg) {
	g_cfg = cfg;
	page_top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;
	radio_init();
	build_page();
	build_lists();
	build_search_page(cfg);
}
