#include "gearboypage.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lvgl/lvgl.h"

#include "src/gui/gearboy/gearboyplay.h"
#include "src/gui/gearboy/gearboysettings.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/gearboy/gbdb.h"

lv_obj_t *gearboypage_screen;

// Room for a name on two lines and the grey line under it. A small set of rows
// rides the scroll position, however many games there are.
#define ROW_HEIGHT 88
#define ROW_PITCH (ROW_HEIGHT + 8)
#define ROW_POOL 10

// ROMs live in two folders for two different machines, so they are two lists
// rather than one needing a subtitle on every entry.
enum { WORD_GB, WORD_GBC, WORD_SETTINGS, WORDS };
static const char *const WORD_TAGS[WORDS] = {"gearboy_gb", "gearboy_gbc", "settings"};
static int lit = WORD_GB;
static int games_word = WORD_GB; // the list that was open last
static bool word_chosen;		 // by hand, and then it stays

static gui_config_t *g_cfg;
static int page_top;

static pivothead_t head;
static lv_obj_t *list, *list_body, *list_message;
static lv_obj_t *no_card_panel;

typedef struct {
	lv_obj_t *button, *name, *line;
	int index; // the place in the list, -1 for none
} row_t;
static row_t rows[ROW_POOL];

static gbrom_t *roms; // of both machines
static int rom_count;
static int *shown; // which of them the list has, in its order
static int shown_count;
static bool last_on_top; // the first of them is the one played last

static bool turn(int step, bool now);
static void show_word(int word, bool slide);

// ---------------------------------------------------------------------------
// the list
// ---------------------------------------------------------------------------

static int games_of(int word) {
	int count = 0;
	for (int i = 0; i < rom_count; i++) {
		count += roms[i].color == (word == WORD_GBC);
	}
	return count;
}

// The one played last, known by its contents: a file that was moved or renamed
// is still that game.
static bool played_last(const gbrom_t *rom) {
	char crc[16];
	snprintf(crc, sizeof(crc), "%08X", (unsigned)rom->crc);
	return rom->crc && strcmp(crc, config_get("gearboy", "last", "")) == 0;
}

// It stands in front of the others, which stay in order.
static void pick_shown(void) {
	shown_count = 0;
	last_on_top = false;
	for (int i = 0; i < rom_count; i++) {
		if (roms[i].color != (games_word == WORD_GBC)) {
			continue;
		}
		if (!last_on_top && played_last(&roms[i])) {
			memmove(shown + 1, shown, (size_t)shown_count * sizeof(*shown));
			shown[0] = i;
			last_on_top = true;
		} else {
			shown[shown_count] = i;
		}
		shown_count++;
	}
}

static void row_bind(row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	row->index = index;
	lv_obj_set_hidden(row->button, index < 0);
	if (index < 0) {
		return;
	}
	const gbrom_t *rom = &roms[shown[index]];
	char title[GBROM_NAME_MAX], region[GBROM_NAME_MAX];
	gbdb_split_name(rom, title, region);
	lv_obj_set_y(row->button, index * ROW_PITCH);
	metrolist_name(row->name, title, g_cfg->screen_width - 2 * SETTINGSROW_LEFT, 2);
	lv_label_set_text(row->line, region);
	lv_obj_remove_style(row->name, &theme_style_accent_text, 0);
	if (index == 0 && last_on_top) {
		lv_obj_add_style(row->name, &theme_style_accent_text, 0);
	}
}

static void rows_window(void) {
	int first = lv_obj_get_scroll_y(list) / ROW_PITCH - 1; // one above what is in view
	first = LV_MAX(LV_MIN(first, shown_count - ROW_POOL), 0);
	for (int i = first; i < first + ROW_POOL; i++) {
		row_bind(&rows[i % ROW_POOL], i < shown_count ? i : -1);
	}
}

static void scrolled_cb(lv_event_t *e) {
	(void)e;
	rows_window();
}

static void row_clicked_cb(lv_event_t *e) {
	const row_t *row = lv_event_get_user_data(e);
	if (metrolist_dragged() || row->index < 0 || row->index >= shown_count) {
		return;
	}
	const gbrom_t *rom = &roms[shown[row->index]];
	if (rom->crc && !played_last(rom)) {
		char crc[16];
		snprintf(crc, sizeof(crc), "%08X", (unsigned)rom->crc);
		config_set("gearboy", "last", crc);
		config_save();
	}
	char title[GBROM_NAME_MAX], region[GBROM_NAME_MAX];
	gbdb_split_name(rom, title, region);
	gearboyplay_open(rom->path, title);
}

// What the list says without a game in it. The other machine's games are
// counted there, so that one empty folder does not read as two.
static void say_empty(const char *tag) {
	int other = games_word == WORD_GB ? WORD_GBC : WORD_GB;
	int count = games_of(other);
	if (count) {
		lv_label_set_text_fmt(list_message, "%s\n\n%s: %d", tr(tag), tr(WORD_TAGS[other]), count);
	} else {
		lv_label_set_text(list_message, tr(tag));
	}
}

static void list_draw(void) {
	pick_shown();
	for (int i = 0; i < ROW_POOL; i++) {
		rows[i].index = -2;
	}
	metrolist_set_height(list, list_body, shown_count * ROW_PITCH);
	rows_window();
	lv_obj_set_hidden(list_message, shown_count > 0);
}

// ---------------------------------------------------------------------------
// the scan
//
// On its own thread because the first pass reads every ROM end to end to
// compute its CRC32: eight megabytes of cartridge takes well over a second on
// this card, and doing it on the UI thread freezes the page. Later passes are
// answered from the cache and read nothing, but they take the same path.
// ---------------------------------------------------------------------------

static enum { SCAN_IDLE, SCAN_RUNNING, SCAN_AGAIN } scan; // again: asked for while one was running
static bool scan_failed;
static bool card_away; // seen gone since the last scan: what is on it is not known
static gbrom_t *found; // the thread's, until scan_done_cb() has it
static int found_count;

static void start_scan(void);

static void scan_done_cb(void *unused) {
	(void)unused;
	bool again = scan == SCAN_AGAIN;
	scan = SCAN_IDLE;
	found_count = LV_MAX(found_count, 0);
	int *places = again ? NULL : malloc((size_t)LV_MAX(found_count, 1) * sizeof(*places));
	if (!places) {
		free(found);
		if (again) {
			start_scan(); // the card may have been another one by then
		}
		return;
	}
	free(roms);
	free(shown);
	roms = found;
	rom_count = found_count;
	shown = places;

	// Opened on the machine that was played last, or on the one with games.
	if (!word_chosen) {
		int word = games_of(WORD_GB) || !games_of(WORD_GBC) ? WORD_GB : WORD_GBC;
		for (int i = 0; i < rom_count; i++) {
			if (played_last(&roms[i])) {
				word = roms[i].color ? WORD_GBC : WORD_GB;
			}
		}
		games_word = word;
	}
	// At once and wherever the page is, for what the rows and `shown` point at is gone.
	list_draw();
	// Off the screen it waits for loaded_cb(): the settings may be the game's now.
	if (lv_screen_active() == gearboypage_screen) {
		show_word(lit == WORD_SETTINGS ? lit : games_word, false);
	}
}

static void *scan_thread(void *unused) {
	(void)unused;
	found = NULL;
	found_count = gbdb_scan(&found, NULL, NULL); // -1 without a card
	while (!gui_post(scan_done_cb, NULL)) {
		usleep(50 * 1000); // the queue is full; without an answer there is no other scan
	}
	return NULL;
}

static void start_scan(void) {
	card_away = false;
	if (scan != SCAN_IDLE) {
		scan = SCAN_AGAIN;
		return;
	}
	pthread_t thread;
	scan_failed = pthread_create(&thread, NULL, scan_thread, NULL) != 0;
	if (!scan_failed) {
		pthread_detach(thread);
		scan = SCAN_RUNNING;
	}
}

// ---------------------------------------------------------------------------
// the page
// ---------------------------------------------------------------------------

static lv_obj_t *lit_body(void) {
	return lit == WORD_SETTINGS ? gearboysettings_body : gui_card_available() ? list : no_card_panel;
}

static void card_back(void) {
	start_scan();
	show_word(lit, false);
}

static void show_word(int word, bool slide) {
	lit = word;
	pivothead_light(&head, WORD_TAGS, word, slide);

	lv_obj_t *body = lit_body();
	if (!gui_card_available()) {
		card_away = true;
	} else if (body == list && card_away) {
		start_scan(); // it came back while the settings were up
	}
	if (body == no_card_panel) {
		gridpage_show_no_card(NULL, no_card_panel, card_back);
	} else {
		gridpage_show_empty(NULL, no_card_panel, false);
	}
	lv_obj_set_hidden(list, body != list);
	if (word == WORD_SETTINGS) {
		metrolist_place(gearboysettings_body, g_cfg, gearboypage_screen, page_top);
	}
	if (lv_obj_get_parent(gearboysettings_body) == gearboypage_screen) {
		lv_obj_set_hidden(gearboysettings_body, word != WORD_SETTINGS);
	}
	if (word == WORD_SETTINGS) {
		return;
	}

	if (word != games_word) {
		lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
	}
	games_word = word;
	say_empty(scan != SCAN_IDLE		? "gearboy_looking_for_games"
			  : scan_failed			? "gearboy_search_failed"
			  : word == WORD_GBC	? "gearboy_empty_note"
									: "gearboy_empty_gb_note");
	list_draw();
}

static bool turn(int step, bool now) {
	int to = lit + step;
	bool there = lv_screen_active() == gearboypage_screen && to >= 0 && to < WORDS;
	if (there && now) {
		word_chosen = true;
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

void gearboypage_open(void) {
	lv_obj_scroll_to_y(gearboysettings_body, 0, LV_ANIM_OFF);
	show_word(games_word, false);
	switch_screen(gearboypage_screen);
}

// On every arrival: the card may have been removed, reinserted or filled
// elsewhere. With a warm cache it costs one directory read. Back from a game,
// that game is now the first.
static void loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "gearboy"); // in the language of now
	lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
	start_scan();
	show_word(lit, false);
}

static void unloaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_slide(lit_body(), 0);
}

void gearboypage_init(gui_config_t *cfg) {
	g_cfg = cfg;
	page_top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;

	lv_obj_add_style(gearboypage_screen, &theme_style_screen, 0);
	lv_obj_set_scrollable(gearboypage_screen, false); // or a page swiped right takes its heading along
	// Up to the edge of the glass: the name just fits in the largest type.
	pivothead_build(&head, gearboypage_screen, cfg, "gearboy", cfg->screen_width);
	pivothead_set_heading(&head, "gearboy");
	player_sheet_attach_drag(head.heading, true);
	for (int i = 0; i < WORDS; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
	}
	pivothead_light(&head, WORD_TAGS, lit, false);

	list = metrolist_create(gearboypage_screen, cfg, page_top, turn, scrolled_cb, &list_body, &list_message);
	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &rows[i];
		row->button = metrolist_row(list_body, ROW_HEIGHT, row_clicked_cb, row);
		metrolist_row_text(row->button, &row->name, &row->line);
		row->index = -1;
	}
	pivothead_swipe(gearboysettings_body, turn);

	no_card_panel = gridpage_empty_panel(gearboypage_screen, cfg, &icon_sd_card, "sd_card_missing", NULL);
	lv_obj_set_y(no_card_panel, page_top);
	lv_obj_set_height(no_card_panel, cfg->screen_height - page_top);
	switcher_attach_back_gesture(no_card_panel);
	player_sheet_attach_drag(no_card_panel, true);
	pivothead_swipe(no_card_panel, turn);

	lv_obj_add_event_cb(gearboypage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(gearboypage_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}
