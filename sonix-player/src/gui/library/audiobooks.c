#include "audiobooks.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/library/audiobookextras.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/library/audiobookdb.h"
#include "src/system/playback/audiobook.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/sleeptimer.h"

lv_obj_t *audiobooks_screen;
lv_obj_t *audiobookscan_screen;
lv_obj_t *audiobookcontrols_screen;

static lv_obj_t *books_screen;	  // the books of one author or series
static lv_obj_t *settings_screen; // the options alone, for the control centre

// The corner's sort button on each of the two screens.
static lv_obj_t *page_sort;
static lv_obj_t *books_sort;

static void start_scan(void *user);

// ---------------------------------------------------------------------------
// Measures of the page
// ---------------------------------------------------------------------------

#define ROW_HEIGHT 100
#define ROW_GAP 8
#define ROW_PITCH (ROW_HEIGHT + ROW_GAP)
#define ROW_PAD 14
#define THUMB_SIZE 72
#define ROW_POOL COVERLOADER_AUDIOBOOKS_COUNT
#define SORT_SIZE 56

// The words of the page, and the one that is lit.
enum { WORD_CONTINUE, WORD_LIBRARY, WORD_AUTHORS, WORD_SERIES, WORD_FINISHED, WORD_BOOKMARKS, WORD_SETTINGS, WORDS };
static int lit = WORD_LIBRARY;

static gui_config_t *page_cfg;
static int page_top; // where the lists start, under the words
static int row_width;

// ---------------------------------------------------------------------------
// Which list a page shows, and the order it is read in
//
// Each list keeps its own order, under [audiobook] in the config, and offers
// only the orders that mean something for it.
// ---------------------------------------------------------------------------

typedef enum {
	LIST_LIBRARY,
	LIST_CONTINUE,
	LIST_FINISHED,
	LIST_AUTHOR_BOOKS,
	LIST_SERIES_BOOKS,
	LIST_AUTHORS,
	LIST_SERIES,
	LIST_COUNT,
} list_id_t;

typedef enum {
	SORT_AZ,
	SORT_ZA,
	SORT_NEW,
	SORT_OLD,
	SORT_PLAYED,
	SORT_SERIES,
} sort_choice_t;

typedef struct {
	const char *config_key;
	sort_choice_t fallback;
	int choice_count;
	sort_choice_t choices[6];
} list_sorts_t;

static const list_sorts_t LIST_SORTS[LIST_COUNT] = {
	[LIST_LIBRARY] = {"sort_library", SORT_AZ, 5, {SORT_AZ, SORT_ZA, SORT_NEW, SORT_OLD, SORT_PLAYED}}, [LIST_CONTINUE] = {"sort_continue", SORT_PLAYED, 3, {SORT_PLAYED, SORT_AZ, SORT_ZA}}, [LIST_FINISHED] = {"sort_finished", SORT_NEW, 4, {SORT_AZ, SORT_ZA, SORT_NEW, SORT_OLD}}, [LIST_AUTHOR_BOOKS] = {"sort_author_books", SORT_AZ, 4, {SORT_AZ, SORT_ZA, SORT_NEW, SORT_OLD}}, [LIST_SERIES_BOOKS] = {"sort_series_books", SORT_SERIES, 5, {SORT_SERIES, SORT_AZ, SORT_ZA, SORT_NEW, SORT_OLD}}, [LIST_AUTHORS] = {"sort_authors", SORT_AZ, 4, {SORT_AZ, SORT_ZA, SORT_NEW, SORT_OLD}}, [LIST_SERIES] = {"sort_series", SORT_AZ, 4, {SORT_AZ, SORT_ZA, SORT_NEW, SORT_OLD}},
};

static const char *const SORT_LABELS[] = {
	[SORT_AZ] = "medialist_sort_name_az", [SORT_ZA] = "medialist_sort_name_za", [SORT_NEW] = "medialist_sort_added_new", [SORT_OLD] = "medialist_sort_added_old", [SORT_PLAYED] = "audiobook_sort_played", [SORT_SERIES] = "audiobook_sort_series",
};

static sort_choice_t list_sort(list_id_t list) {
	const list_sorts_t *sorts = &LIST_SORTS[list];
	long value = config_get_int("audiobook", sorts->config_key, sorts->fallback);
	for (int i = 0; i < sorts->choice_count; i++) {
		if (sorts->choices[i] == value) {
			return (sort_choice_t)value;
		}
	}
	return sorts->fallback;
}

static const lv_image_dsc_t *sort_icon(sort_choice_t choice) {
	switch (choice) {
	case SORT_ZA:
		return &icon_sort_za;
	case SORT_NEW:
		return &icon_sort_date_new;
	case SORT_OLD:
		return &icon_sort_date_old;
	case SORT_PLAYED:
		return &icon_sort_played;
	case SORT_SERIES:
		return &icon_sort_series;
	default:
		return &icon_sort_az;
	}
}

static void sort_to_order(sort_choice_t choice, audiobook_order_t *order, bool *desc) {
	*desc = choice == SORT_ZA || choice == SORT_NEW || choice == SORT_PLAYED;
	*order = choice == SORT_NEW || choice == SORT_OLD ? AUDIOBOOK_ORDER_ADDED : choice == SORT_PLAYED ? AUDIOBOOK_ORDER_PLAYED : choice == SORT_SERIES ? AUDIOBOOK_ORDER_SERIES : AUDIOBOOK_ORDER_NAME;
}

// The sort button's menu. `reload` puts the page back together in the new
// order.
static list_id_t sort_menu_list;
static void (*sort_menu_reload)(void);

static void sort_picked(void *user) {
	config_set_int("audiobook", LIST_SORTS[sort_menu_list].config_key, (long)(intptr_t)user);
	config_save();
	if (sort_menu_reload) {
		sort_menu_reload();
	}
}

static void sort_menu_show(lv_obj_t *anchor, list_id_t list, void (*reload)(void)) {
	const list_sorts_t *sorts = &LIST_SORTS[list];
	sort_choice_t current = list_sort(list);
	popover_item_t items[6];
	for (int i = 0; i < sorts->choice_count; i++) {
		sort_choice_t choice = sorts->choices[i];
		items[i] = (popover_item_t){SORT_LABELS[choice], sort_picked, (void *)(intptr_t)choice, choice == current};
	}
	sort_menu_list = list;
	sort_menu_reload = reload;
	popover_show(anchor, items, sorts->choice_count);
}

static void show_sort(lv_obj_t *button, list_id_t list) {
	lv_image_set_src(lv_obj_get_child(button, 0), sort_icon(list_sort(list)));
}

static lv_obj_t *sort_button(lv_obj_t *screen, lv_event_cb_t cb) {
	lv_obj_t *button = lv_button_create(screen);
	lv_obj_remove_style_all(button);
	lv_obj_set_size(button, SORT_SIZE, SORT_SIZE);
	lv_obj_align(button, LV_ALIGN_TOP_RIGHT, -page_cfg->padding, page_cfg->padding + page_cfg->top_bar_height);
	lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *icon = lv_image_create(button);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_center(icon);
	return button;
}

// The end of a drag across the page, which is no tap.
static bool dragged(void) {
	return pivothead_swiped() || player_sheet_drag_active() || switcher_back_drag_active();
}

static bool turn(int step, bool now);
static void show_word(int word, bool slide);

// Puts a body on the page, under the words, or on a screen with a plain
// heading. The books and the options are each there once, and go where they are
// wanted.
static void place(lv_obj_t *body, lv_obj_t *screen) {
	if (lv_obj_get_parent(body) == screen) {
		return;
	}
	int top = screen == audiobooks_screen ? page_top : settingsrow_content_top(page_cfg);
	lv_obj_set_parent(body, screen);
	lv_obj_set_pos(body, 0, top);
	lv_obj_set_height(body, page_cfg->screen_height - top);
}

// The two lines of a row, a name and a grey one under it.
static void row_text(lv_obj_t *button, lv_obj_t **name_out, lv_obj_t **line_out) {
	lv_obj_t *box = lv_obj_create(button);
	lv_obj_remove_style_all(box);
	lv_obj_set_height(box, LV_SIZE_CONTENT);
	lv_obj_set_flex_grow(box, 1);
	lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scrollable(box, false);
	lv_obj_set_clickable(box, false); // the row's own press

	lv_obj_t *name = lv_label_create(box);
	lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
	lv_obj_set_width(name, lv_pct(100));

	lv_obj_t *line = lv_label_create(box);
	lv_label_set_long_mode(line, LV_LABEL_LONG_DOT);
	lv_obj_set_size(line, lv_pct(100), lv_font_get_line_height(fonts_metro(false)));
	lv_obj_add_style(line, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(line, fonts_metro(false), 0);

	*name_out = name;
	*line_out = line;
}

// A name too long for the large type goes smaller, and then has `lines` lines
// before it ends in dots.
static void row_name(lv_obj_t *label, const char *text, int width, int lines) {
	lv_point_t size;
	lv_text_get_size(&size, text, fonts_metro_row(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	bool fits = size.x <= width;
	const lv_font_t *font = fits ? fonts_metro_row() : fonts_metro_line();
	int most = fits ? 1 : lines;
	lv_obj_set_style_text_font(label, font, 0);
	// A cap and not a height is what puts the dots at the end of the last line.
	lv_obj_set_style_max_height(
		label, most * lv_font_get_line_height(font) + (most - 1) * lv_obj_get_style_text_line_space(label, LV_PART_MAIN), 0);
	lv_label_set_text(label, text);
}

static lv_obj_t *row_button(lv_obj_t *body, int height, lv_event_cb_t clicked) {
	lv_obj_t *button = lv_button_create(body);
	settingsrow_plain(button);
	lv_obj_set_height(button, height);
	lv_obj_set_style_pad_ver(button, 0, 0);
	lv_obj_set_style_pad_column(button, ROW_PAD, 0);
	lv_obj_set_flex_flow(button, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(button, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_hidden(button, true);
	lv_obj_add_event_cb(button, clicked, LV_EVENT_CLICKED, NULL);
	return button;
}

// The viewport of a windowed list: a scrollable page with a fixed-height canvas
// inside it, so twelve row widgets can stand in for however many entries.
static lv_obj_t *make_viewport(lv_obj_t **body_out, lv_obj_t **empty_out, lv_event_cb_t scroll_cb) {
	lv_obj_t *list = lv_obj_create(audiobooks_screen);
	lv_obj_set_size(list, lv_pct(100), page_cfg->screen_height - page_top);
	lv_obj_set_pos(list, 0, page_top);
	lv_obj_set_style_bg_opa(list, 0, 0);
	lv_obj_set_style_border_width(list, 0, 0);
	lv_obj_set_style_radius(list, 0, 0);
	lv_obj_set_style_pad_hor(list, SETTINGSROW_LEFT, 0);
	lv_obj_set_style_pad_ver(list, 0, 0);
	lv_obj_set_scroll_dir(list, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
	lv_obj_add_event_cb(list, scroll_cb, LV_EVENT_SCROLL, NULL);
	lv_obj_t *body = lv_obj_create(list);
	lv_obj_set_width(body, lv_pct(100));
	lv_obj_set_height(body, 1);
	lv_obj_set_pos(body, 0, 0);
	lv_obj_set_style_bg_opa(body, 0, 0);
	lv_obj_set_style_border_width(body, 0, 0);
	lv_obj_set_style_pad_all(body, 0, 0);
	lv_obj_set_scrollable(body, false);
	lv_obj_set_event_bubble(body, true);

	lv_obj_t *empty = lv_label_create(list);
	lv_obj_set_width(empty, lv_pct(100));
	lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(empty, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(empty, fonts_metro_line(), 0);
	lv_obj_set_y(empty, ROW_PAD);
	lv_obj_set_hidden(empty, true);

	switcher_attach_back_gesture(list);
	player_sheet_attach_drag(list, true);
	pivothead_swipe(list, turn);

	*body_out = body;
	*empty_out = empty;
	return list;
}

// ---------------------------------------------------------------------------
// the books page
//
// A cover, the title and under it the author, in a windowed pool of twelve
// widgets, on the page itself for the lists of every book and on a screen of
// their own for the books of one author or series.
//
// The data is windowed with the widgets: the page holds a handle -- four bytes
// a book -- and a band of forty-eight rows read back as the viewport moves.
// ---------------------------------------------------------------------------

// How many rows are read from the database at a time. Four times the pool, so
// scrolling a screenful does not go back to the database.
#define WINDOW_ROWS 48

#define THUMB_POLL_MS 150

typedef struct {
	char name[256];
	char author[128];
	char path[512];
} winrow_t;

typedef struct {
	lv_obj_t *button;
	lv_obj_t *icon;
	lv_obj_t *label;
	lv_obj_t *author;
	int index;

	bool has_thumb;
	bool thumb_requested;
	bool thumb_settled;
	cover_image_t thumb;
} row_t;

static lv_obj_t *books_title;
static lv_obj_t *book_list; // the scrollable viewport
static lv_obj_t *book_body; // the fixed-height canvas the rows are placed on
static lv_obj_t *empty_label;
static lv_timer_t *thumb_timer;

static row_t rows[ROW_POOL];

static audiobookdb_index_t *book_index;
static int entry_count;

static winrow_t *window_rows; // WINDOW_ROWS of them, allocated once
static int window_first = -1;
static int window_count;

// What the books are showing: the list, and the author or series for the
// two lists that are one of those.
static list_id_t books_list = LIST_LIBRARY;
static char books_value[256];
static char np_book[512]; // the book playing now, for the mark

static int row_slot(const row_t *row) { return COVERLOADER_AUDIOBOOKS_BASE + (int)(row - rows); }

static const winrow_t *row_at(int index);

static audiobook_list_t books_kind(void) {
	switch (books_list) {
	case LIST_FINISHED:
		return AUDIOBOOK_LIST_FINISHED;
	case LIST_CONTINUE:
		return AUDIOBOOK_LIST_CONTINUE;
	case LIST_AUTHOR_BOOKS:
		return AUDIOBOOK_LIST_AUTHOR;
	case LIST_SERIES_BOOKS:
		return AUDIOBOOK_LIST_SERIES;
	default:
		return AUDIOBOOK_LIST_ALL;
	}
}

static audiobookdb_index_t *books_index_open(void) {
	audiobook_order_t order;
	bool desc;
	sort_to_order(list_sort(books_list), &order, &desc);
	return audiobookdb_index_open(books_kind(), books_value, order, desc);
}

static void row_show_glyph(row_t *row) {
	lv_image_set_src(row->icon, &icon_book_headphones_row);
	lv_obj_add_style(row->icon, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(row->icon, LV_OPA_COVER, 0);
}

// A jacket must not be tinted, so the recolour the glyph relies on is switched
// off for as long as a picture is on the row.
static void row_show_cover(row_t *row, const lv_image_dsc_t *dsc) {
	lv_image_set_src(row->icon, dsc);
	lv_obj_set_style_image_recolor_opa(row->icon, LV_OPA_TRANSP, 0);
}

static void row_drop_thumb(row_t *row) {
	coverloader_release(row_slot(row));

	if (row->has_thumb) {
		row_show_glyph(row); // stop pointing at the pixels before they go
		cover_free(&row->thumb);
		row->has_thumb = false;
	}
	row->thumb_requested = false;
	row->thumb_settled = false;
}

// The book playing now has its title in the accent colour, as in Music.
static void row_update_playmark(row_t *row) {
	const winrow_t *book = np_book[0] ? row_at(row->index) : NULL;
	bool playing = book && strcmp(book->path, np_book) == 0;
	lv_obj_set_style_text_color(row->label, playing ? theme()->accent : theme()->text_primary, 0);
}

// The mark follows the book, so every file of a folder book lights its row.
static void refresh_playmarks(void) {
	device_state_t state;
	device_state_get(&state);
	np_book[0] = '\0';
	if (!state.live && state.current_file[0]) {
		audiobookdb_book_for_file(state.current_file, np_book, sizeof(np_book));
	}

	for (int i = 0; i < ROW_POOL; i++) {
		row_update_playmark(&rows[i]);
	}
}

static void row_bind(row_t *row, int index) {
	if (row->index == index) {
		return;
	}

	row_drop_thumb(row);
	row->index = index;

	if (index < 0 || index >= entry_count) {
		lv_obj_set_hidden(row->button, true);
		return;
	}

	const winrow_t *book = row_at(index);
	if (!book) {
		// The handle went stale under the list, or the row is gone. Hiding it
		// is what the next window_update() undoes, once the list is rebuilt.
		lv_obj_set_hidden(row->button, true);
		return;
	}

	lv_obj_set_hidden(row->button, false);
	lv_obj_set_y(row->button, index * ROW_PITCH);
	row_name(row->label, book->name, row_width - THUMB_SIZE - ROW_PAD, 2);
	lv_label_set_text(row->author, book->author);
	lv_obj_set_hidden(row->author, !book->author[0] || books_list == LIST_AUTHOR_BOOKS);
	row_show_glyph(row);
	row_update_playmark(row);
}

// Asks for the artwork of the visible rows and collects what the worker has
// finished.
static void thumbs_update(void) {
	bool anything_pending = false;

	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &rows[i];
		if (row->index < 0 || row->index >= entry_count || row->thumb_settled) {
			continue;
		}

		const winrow_t *book = row_at(row->index);
		if (!book || !book->path[0]) {
			row->thumb_settled = true;
			continue;
		}

		if (!row->thumb_requested) {
			coverloader_request(row_slot(row), book->path, THUMB_SIZE);
			row->thumb_requested = true;
		}

		bool finished = false;
		cover_image_t image;
		if (coverloader_take(row_slot(row), &image, &finished)) {
			row->thumb = image;
			row->has_thumb = true;
			row->thumb_settled = true;
			row_show_cover(row, &row->thumb.dsc);
		} else if (finished) {
			row->thumb_settled = true; // no jacket in this one; the book glyph stays
		} else {
			anything_pending = true;
		}
	}

	if (anything_pending) {
		lv_timer_resume(thumb_timer);
	}
}

static void thumb_timer_cb(lv_timer_t *timer) {
	lv_timer_pause(timer); // thumbs_update resumes it while work is pending
	if (lv_obj_is_visible(book_list)) {
		thumbs_update();
	}
}

static void show_empty(lv_obj_t *label, int count) {
	if (count == 0) {
		lv_obj_set_hidden(label, false);
	} else {
		lv_obj_set_hidden(label, true);
	}
}

// A rescan, or a card change, or a book marked finished: the rows the handle
// names have moved, so the list is rebuilt where it stands.
static void refresh_stale(void) {
	if (!book_index || !audiobookdb_index_stale(book_index)) {
		return;
	}
	audiobookdb_index_t *fresh = books_index_open();
	audiobookdb_index_close(book_index);
	book_index = fresh;
	entry_count = audiobookdb_index_count(fresh);
	window_first = -1;
	window_count = 0;

	for (int i = 0; i < ROW_POOL; i++) {
		row_drop_thumb(&rows[i]);
		rows[i].index = -2; // every row now stands for a different book
	}
	lv_obj_set_height(book_body, entry_count > 0 ? entry_count * ROW_PITCH : 1);
	show_empty(empty_label, entry_count);
}

static void window_update(void) {
	refresh_stale();
	if (entry_count == 0) {
		for (int i = 0; i < ROW_POOL; i++) {
			row_bind(&rows[i], -1);
		}
		return;
	}

	int scroll = lv_obj_get_scroll_y(book_list);
	if (scroll < 0) {
		scroll = 0;
	}

	int first = (scroll / ROW_PITCH) - 1;
	if (first + ROW_POOL > entry_count) {
		first = entry_count - ROW_POOL;
	}
	if (first < 0) {
		first = 0;
	}

	// index -> widget index % ROW_POOL, so a one-step slide of the band
	// rebinds exactly one row instead of renaming all twelve.
	for (int i = 0; i < ROW_POOL; i++) {
		int index = first + i;
		row_bind(&rows[index % ROW_POOL], index < entry_count ? index : -1);
	}

	thumbs_update();
}

static void books_scroll_cb(lv_event_t *e) {
	(void)e;
	window_update();
}

static bool window_fill_cb(const char *name, const char *author, const char *path, void *user) {
	int *filled = user;
	if (*filled >= WINDOW_ROWS) {
		return false;
	}
	winrow_t *row = &window_rows[*filled];
	snprintf(row->name, sizeof(row->name), "%s", name ? name : "");
	snprintf(row->author, sizeof(row->author), "%s", author ? author : "");
	snprintf(row->path, sizeof(row->path), "%s", path ? path : "");
	(*filled)++;
	return true;
}

// Brings `index` into the band, reading a windowful around it. The band starts
// a pool's worth before the wanted row, so scrolling back up a little does not
// send it to the database again.
static bool window_cover(int index) {
	if (!book_index || index < 0 || index >= entry_count) {
		return false;
	}
	if (!window_rows) {
		window_rows = calloc(WINDOW_ROWS, sizeof(*window_rows));
		if (!window_rows) {
			return false;
		}
	}
	if (window_first >= 0 && index >= window_first && index < window_first + window_count) {
		return true;
	}

	int first = index - ROW_POOL;
	if (first < 0) {
		first = 0;
	}
	if (first + WINDOW_ROWS > entry_count) {
		first = entry_count - WINDOW_ROWS;
	}
	if (first < 0) {
		first = 0;
	}

	int filled = 0;
	audiobookdb_index_window(book_index, first, WINDOW_ROWS, window_fill_cb, &filled);
	window_first = first;
	window_count = filled;
	return index >= first && index < first + filled;
}

// A book of the list, or NULL when the row is not there -- a stale handle, or an
// index past the end.
static const winrow_t *row_at(int index) {
	return window_cover(index) ? &window_rows[index - window_first] : NULL;
}

static const char *books_empty_text(void) {
	switch (books_list) {
	case LIST_FINISHED:
		return tr("audiobook_finished_empty");
	case LIST_CONTINUE:
		return tr("audiobook_continue_empty");
	default:
		return tr("audiobook_list_empty");
	}
}

static void reload_books(void) {
	// Unbind first, and set the index by hand afterwards: row_bind() is a no-op
	// when the index has not moved, so switching between two lists of the same
	// length would otherwise leave every row showing the old titles.
	for (int i = 0; i < ROW_POOL; i++) {
		row_bind(&rows[i], -1);
		rows[i].index = -1;
	}

	audiobookdb_index_close(book_index);
	book_index = books_index_open();
	entry_count = audiobookdb_index_count(book_index);
	window_first = -1;
	window_count = 0;

	lv_obj_set_height(book_body, entry_count > 0 ? entry_count * ROW_PITCH : 1);
	lv_obj_scroll_to_y(book_list, 0, LV_ANIM_OFF);

	lv_label_set_text(empty_label, books_empty_text());
	show_empty(empty_label, entry_count);
	show_sort(lv_obj_get_screen(book_list) == books_screen ? books_sort : page_sort, books_list);

	refresh_playmarks();
	window_update();
}

// Shows a list of books on the page or on the screen of its own. `value` is the
// author or the series.
static void books_show(lv_obj_t *screen, list_id_t list, const char *value) {
	place(book_list, screen);
	lv_obj_set_hidden(book_list, false);
	books_list = list;
	snprintf(books_value, sizeof(books_value), "%s", value);
	reload_books();
}

// Plays a book from where it was left: a book in one file from its saved
// second, a folder book as a queue of its parts from the part and second it
// was left at.
static bool collect_part(const char *path, const char *title, void *user) {
	(void)title;
	char ***list = user;
	size_t n = 0;
	while ((*list) && (*list)[n]) {
		n++;
	}
	char **grown = realloc(*list, (n + 2) * sizeof(char *));
	if (!grown) {
		return false;
	}
	*list = grown;
	grown[n] = strdup(path);
	grown[n + 1] = NULL;
	return grown[n] != NULL;
}

// Starts `book` in `file` at `seconds`: a single-file book directly, a folder
// book as a queue of its parts. A file that is no longer one of the book's
// parts starts the book from its first, from the beginning.
static void play_from(const char *book, const char *file, double seconds) {
	if (!audiobookdb_is_folder_book(book)) {
		if (seconds > 1.0) {
			device_state_play_file_at(file, seconds);
		} else {
			device_state_play_file(file);
		}
		return;
	}

	char **list = NULL;
	audiobookdb_parts_for_each(book, collect_part, &list);
	int count = 0;
	int start = -1;
	while (list && list[count]) {
		if (start < 0 && strcmp(list[count], file) == 0) {
			start = count;
		}
		count++;
	}
	if (count > 0) {
		double at = start >= 0 && seconds > 1.0 ? seconds : -1.0;
		device_state_play_list_ordered_at((const char *const *)list, count, start >= 0 ? start : 0, at);
	}
	for (int i = 0; i < count; i++) {
		free(list[i]);
	}
	free(list);
}

static void play_book(const char *book) {
	char file[512];
	double resume = 0;
	if (!audiobook_resume_point(book, file, sizeof(file), &resume)) {
		return;
	}
	play_from(book, file, resume);

	audiobookdb_touch(book); // the order by last listened moves it to the top
	player_refresh_now_playing();
	player_sheet_open(true);
}

void audiobooks_play_at(const char *book, const char *file, double seconds) {
	if (!book || !book[0] || !file || !file[0]) {
		return;
	}
	play_from(book, file, seconds);
	// Written through: this is where the book now stands, whatever comes next.
	audiobookdb_save_position(book, file, seconds);
	audiobookdb_touch(book);
	player_refresh_now_playing();
}

static void book_clicked_cb(lv_event_t *e) {
	if (dragged()) {
		return; // a swipe across the list, not a tap
	}

	lv_obj_t *button = lv_event_get_current_target(e);
	int index = -1;
	for (int i = 0; i < ROW_POOL; i++) {
		if (rows[i].button == button) {
			index = rows[i].index;
			break;
		}
	}
	const winrow_t *found = row_at(index);
	if (!found || !found->path[0]) {
		return;
	}
	char book[512];
	snprintf(book, sizeof(book), "%s", found->path);
	play_book(book);
}

static void books_sort_cb(lv_event_t *e) { sort_menu_show(lv_event_get_current_target(e), books_list, reload_books); }

// A scan, or a book reaching its end, may have happened since the list was up.
static void books_refresh(void) {
	refresh_stale();
	refresh_playmarks();
	window_update();
}

void audiobooks_refresh_visible(void) {
	if (book_list && lv_obj_is_visible(book_list)) {
		books_refresh();
	}
}

// Stops waiting for covers while the list is out of sight.
static void books_leave(void) {
	lv_timer_pause(thumb_timer);
	for (int i = 0; i < ROW_POOL; i++) {
		if (rows[i].thumb_requested && !rows[i].thumb_settled) {
			coverloader_release(row_slot(&rows[i]));
			rows[i].thumb_requested = false;
		}
	}
}

static void books_loaded_cb(lv_event_t *e) {
	(void)e;
	books_refresh();
}

static void books_unloaded_cb(lv_event_t *e) {
	(void)e;
	books_leave();
}

static void books_open(list_id_t list, const char *value, const char *title) {
	lv_label_set_text(books_title, title);
	lv_obj_send_event(books_title, LV_EVENT_REFRESH, NULL); // which fits it
	books_show(books_screen, list, value);
	switch_screen(books_screen);
}

static void build_books(void) {
	lv_obj_add_style(books_screen, &theme_style_screen, 0);
	books_title = settingsrow_title(books_screen, page_cfg, "audiobooks");
	books_sort = sort_button(books_screen, books_sort_cb);

	book_list = make_viewport(&book_body, &empty_label, books_scroll_cb);

	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &rows[i];
		row->button = row_button(book_body, ROW_HEIGHT, book_clicked_cb);
		row->icon = lv_image_create(row->button);
		lv_obj_set_size(row->icon, THUMB_SIZE, THUMB_SIZE);
		lv_image_set_inner_align(row->icon, LV_IMAGE_ALIGN_CENTER);
		row_text(row->button, &row->label, &row->author);
		row->index = -1;
	}

	thumb_timer = lv_timer_create(thumb_timer_cb, THUMB_POLL_MS, NULL);
	lv_timer_pause(thumb_timer);

	player_sheet_attach_drag(books_screen, true);
	switcher_attach_back_gesture(books_screen);
	lv_obj_add_event_cb(books_screen, books_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(books_screen, books_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

// ---------------------------------------------------------------------------
// the authors and the series
//
// The same windowed pool, with a name and a count of books on each row. The
// names are few enough to hold -- one per author or series, not per book.
// ---------------------------------------------------------------------------

#define NAME_ROW_HEIGHT 76
#define NAME_ROW_PITCH (NAME_ROW_HEIGHT + ROW_GAP)

typedef struct {
	lv_obj_t *button;
	lv_obj_t *label;
	lv_obj_t *count;
	int index;
} name_row_t;

typedef struct {
	char *name;
	int books;
} name_entry_t;

static lv_obj_t *names_list;
static lv_obj_t *names_body;
static lv_obj_t *names_empty;
static name_row_t name_rows[ROW_POOL];
static name_entry_t *names;
static int name_count;
static int name_capacity;
static list_id_t names_kind = LIST_AUTHORS;

static void names_clear(void) {
	for (int i = 0; i < name_count; i++) {
		free(names[i].name);
	}
	name_count = 0;
}

static bool names_add_cb(const char *name, int books, void *user) {
	(void)user;
	if (name_count == name_capacity) {
		int grown = name_capacity ? name_capacity * 2 : 64;
		name_entry_t *bigger = realloc(names, (size_t)grown * sizeof(*bigger));
		if (!bigger) {
			return false;
		}
		names = bigger;
		name_capacity = grown;
	}
	names[name_count].name = strdup(name);
	if (!names[name_count].name) {
		return false;
	}
	names[name_count].books = books;
	name_count++;
	return true;
}

// The name a row shows: the books with no author are one row of their own.
static const char *shown_name(const char *name) { return name[0] ? name : tr("audiobook_unknown_author"); }

static void name_row_bind(name_row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	row->index = index;
	if (index < 0 || index >= name_count) {
		lv_obj_set_hidden(row->button, true);
		return;
	}
	lv_obj_set_hidden(row->button, false);
	lv_obj_set_y(row->button, index * NAME_ROW_PITCH);
	row_name(row->label, shown_name(names[index].name), row_width, 1);
	int books = names[index].books;
	char word[128];
	metro_lower(tr(books == 1 ? "audiobook_one" : "audiobook_many"), word, sizeof(word));
	lv_label_set_text_fmt(row->count, "%d %s", books, word);
}

static void names_window_update(void) {
	int scroll = lv_obj_get_scroll_y(names_list);
	if (scroll < 0) {
		scroll = 0;
	}
	int first = (scroll / NAME_ROW_PITCH) - 1;
	if (first + ROW_POOL > name_count) {
		first = name_count - ROW_POOL;
	}
	if (first < 0) {
		first = 0;
	}
	for (int i = 0; i < ROW_POOL; i++) {
		int index = first + i;
		name_row_bind(&name_rows[index % ROW_POOL], index < name_count ? index : -1);
	}
}

static void names_scroll_cb(lv_event_t *e) {
	(void)e;
	names_window_update();
}

static void reload_names(void) {
	for (int i = 0; i < ROW_POOL; i++) {
		name_row_bind(&name_rows[i], -1);
		name_rows[i].index = -1;
	}
	names_clear();

	sort_choice_t choice = list_sort(names_kind);
	bool by_added = choice == SORT_NEW || choice == SORT_OLD;
	bool desc = choice == SORT_ZA || choice == SORT_NEW;
	audiobookdb_names_for_each(names_kind == LIST_SERIES ? AUDIOBOOK_NAMES_SERIES : AUDIOBOOK_NAMES_AUTHORS, by_added, desc, names_add_cb, NULL);

	lv_obj_set_height(names_body, name_count > 0 ? name_count * NAME_ROW_PITCH : 1);
	lv_obj_scroll_to_y(names_list, 0, LV_ANIM_OFF);
	lv_label_set_text(names_empty, tr(names_kind == LIST_SERIES ? "audiobook_series_empty" : "audiobook_list_empty"));
	show_empty(names_empty, name_count);
	show_sort(page_sort, names_kind);
	names_window_update();
}

static void name_clicked_cb(lv_event_t *e) {
	if (dragged()) {
		return;
	}
	lv_obj_t *button = lv_event_get_current_target(e);
	for (int i = 0; i < ROW_POOL; i++) {
		if (name_rows[i].button != button) {
			continue;
		}
		int index = name_rows[i].index;
		if (index < 0 || index >= name_count) {
			return;
		}
		char value[256];
		snprintf(value, sizeof(value), "%s", names[index].name);
		books_open(names_kind == LIST_SERIES ? LIST_SERIES_BOOKS : LIST_AUTHOR_BOOKS, value, shown_name(value));
		return;
	}
}

static void build_names(void) {
	names_list = make_viewport(&names_body, &names_empty, names_scroll_cb);
	for (int i = 0; i < ROW_POOL; i++) {
		name_row_t *row = &name_rows[i];
		row->button = row_button(names_body, NAME_ROW_HEIGHT, name_clicked_cb);
		row_text(row->button, &row->label, &row->count);
		lv_obj_add_style(row->label, &theme_style_text, 0);
		row->index = -1;
	}
}

// ---------------------------------------------------------------------------
// the options, under the last word
// ---------------------------------------------------------------------------

static lv_obj_t *settings_body;

static void scan_row_cb(lv_event_t *e);
// A dim line under a row, explaining what the row does not say by itself.
static void option_note(lv_obj_t *parent, const char *text) {
	lv_obj_t *note = lv_label_create(parent);
	lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(note, lv_pct(100));
	lv_obj_add_style(note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(note, fonts_metro_line(), 0);
	lv_label_set_text(note, tr(text));
}

// ---------------------------------------------------------------------------
// A toggle whose choices live on pills underneath it, and disappear with it.
//
// The same idea as automatic screen-off on the Display page -- options that
// only mean something while the switch is on should not be sitting there while
// it is off -- but with pills instead of a slider, because "end of chapter" is
// not a point on a scale of minutes.
//
// The card is LV_SIZE_CONTENT rather than two fixed heights, so hiding the row
// collapses it by exactly the right amount and five pills may wrap onto a
// second line without anything having to be measured.
// ---------------------------------------------------------------------------

typedef struct {
	lv_obj_t *card;
	lv_obj_t *toggle;
	lv_obj_t *pills;
} toggle_pills_t;

static void toggle_pills_expanded(const toggle_pills_t *tp, bool expanded) {
	if (!tp || !tp->pills) {
		return;
	}
	if (expanded) {
		lv_obj_set_hidden(tp->pills, false);
	} else {
		lv_obj_set_hidden(tp->pills, true);
	}
}

// --- the three options ---

#define REWIND_CHOICES 4

static lv_obj_t *stop_chapter_switch;
static lv_obj_t *duration_total_pill;
static lv_obj_t *duration_chapter_pill;
static settingsrow_duration_t sleep_row;
static toggle_pills_t rewind_card;
static lv_obj_t *rewind_pill[REWIND_CHOICES];
static const int REWIND_VALUES[REWIND_CHOICES] = {3, 5, 7, 10};

static void refresh_settings_page(void) {
	if (!stop_chapter_switch) {
		return;
	}

	bool per_chapter = audiobook_duration_per_chapter();
	settingsrow_pill_active(duration_total_pill, !per_chapter);
	settingsrow_pill_active(duration_chapter_pill, per_chapter);

	if (audiobook_stop_at_chapter_end()) {
		lv_obj_add_state(stop_chapter_switch, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(stop_chapter_switch, LV_STATE_CHECKED);
	}

	// The control centre switches this timer too, so the switch and the
	// wheels are read again rather than trusted from the last visit.
	settingsrow_duration_set_minutes(&sleep_row, sleeptimer_minutes(SLEEPTIMER_AUDIOBOOK));
	settingsrow_duration_expanded(&sleep_row, sleeptimer_enabled(SLEEPTIMER_AUDIOBOOK));
	settingsrow_duration_repaint(&sleep_row);

	bool rewind_on = audiobook_rewind_enabled();
	if (rewind_on) {
		lv_obj_add_state(rewind_card.toggle, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(rewind_card.toggle, LV_STATE_CHECKED);
	}
	toggle_pills_expanded(&rewind_card, rewind_on);

	int seconds = audiobook_rewind_seconds();
	for (int i = 0; i < REWIND_CHOICES; i++) {
		settingsrow_pill_active(rewind_pill[i], REWIND_VALUES[i] == seconds);
	}
}

static void duration_pick_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	audiobook_set_duration_per_chapter(lv_event_get_user_data(e) != NULL);
	config_save();
	refresh_settings_page();
}

static void stop_chapter_cb(lv_event_t *e) {
	audiobook_set_stop_at_chapter_end(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void sleep_toggle_cb(lv_event_t *e) {
	(void)e;
	sleeptimer_set_enabled(SLEEPTIMER_AUDIOBOOK, lv_obj_has_state(sleep_row.toggle, LV_STATE_CHECKED));
	refresh_settings_page();
}

static void sleep_wheel_cb(lv_event_t *e) {
	(void)e;
	sleeptimer_set_minutes(SLEEPTIMER_AUDIOBOOK, settingsrow_duration_minutes(&sleep_row));
}

static void rewind_toggle_cb(lv_event_t *e) {
	audiobook_set_rewind_enabled(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
	refresh_settings_page();
}

static void rewind_pick_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	audiobook_set_rewind_seconds((int)(intptr_t)lv_event_get_user_data(e));
	refresh_settings_page();
}

// The page is opened, or the control centre switched the timer with it under it.
static void settings_changed_cb(lv_event_t *e) {
	(void)e;
	refresh_settings_page();
}

static void build_settings(void) {
	lv_obj_t *container = settings_body = settingsrow_body(audiobooks_screen, page_cfg, page_top);
	pivothead_swipe(container, turn);
	settingsrow_add(container, "change_controls", NULL, switch_screen_cb, audiobookcontrols_screen);

	// What the progress bar on the player stands for: the whole book, or the
	// chapter being listened to. Only a book with chapter marks is affected.
	lv_obj_t *duration_pills;
	settingsrow_pills(container, "audiobook_show_duration", &duration_pills);
	duration_total_pill = settingsrow_pill(duration_pills, "audiobook_duration_total", 0, duration_pick_cb);
	duration_chapter_pill = settingsrow_pill(duration_pills, "audiobook_duration_chapter", 1, duration_pick_cb);

	settingsrow_toggle(container, "audiobook_stop_at_end_of_chapter", &stop_chapter_switch, stop_chapter_cb);

	// The same wheels as the music page. "End of chapter" is not among the
	// choices here -- it is not a length, and the row above is the switch for
	// it.
	settingsrow_toggle_duration(container, "sleep_timer", sleep_toggle_cb, sleep_wheel_cb, &sleep_row);
	settingsrow_duration_set_minutes(&sleep_row, sleeptimer_minutes(SLEEPTIMER_AUDIOBOOK));

	rewind_card.card = settingsrow_toggle_pills(container, "audiobook_rewind_after_pause", rewind_toggle_cb,
												&rewind_card.toggle, &rewind_card.pills);
	static const char *const REWIND_LABELS[REWIND_CHOICES] = {"audiobook_3_sec", "audiobook_5_sec", "audiobook_7_sec", "audiobook_10_sec"};
	for (int i = 0; i < REWIND_CHOICES; i++) {
		rewind_pill[i] = settingsrow_pill(rewind_card.pills, REWIND_LABELS[i], REWIND_VALUES[i], rewind_pick_cb);
	}

	// An action, not a page: it asks before it starts, so no chevron.
	settingsrow_action(container, "audiobook_scan_audiobooks_2", scan_row_cb, NULL);
	// Said on the row itself: a scan that finds nothing because the books are
	// somewhere else looks like a scan that is broken.
	option_note(container, "audiobook_folder_note");

	refresh_settings_page();
	theme_register_refresh(refresh_settings_page);
	lv_obj_add_event_cb(audiobooks_screen, settings_changed_cb, LV_EVENT_REFRESH, NULL);

	lv_obj_add_style(settings_screen, &theme_style_screen, 0);
	settingsrow_title(settings_screen, page_cfg, "audiobooks");
	switcher_attach_back_gesture(settings_screen);
	lv_obj_add_event_cb(settings_screen, settings_changed_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(settings_screen, settings_changed_cb, LV_EVENT_REFRESH, NULL);
}

// ---------------------------------------------------------------------------
// Change controls: how far each of the two transport buttons jumps
//
// Two settings, not one, and that is the point of the page: going back thirty
// seconds to catch a sentence again and going forward ten to step over a pause
// are different sized moves, and there is no reason the two buttons should
// have to agree. -10 with +30 is a perfectly sensible pair.
// ---------------------------------------------------------------------------

#define SKIP_CHOICES 3

static lv_obj_t *back_choice[SKIP_CHOICES];
static lv_obj_t *forward_choice[SKIP_CHOICES];
static const int SKIP_VALUES[SKIP_CHOICES] = {AUDIOBOOK_SKIP_SHORT, AUDIOBOOK_SKIP_LONG, AUDIOBOOK_SKIP_HUGE};

static void refresh_control_buttons(void) {
	int back = audiobook_skip_back();
	int forward = audiobook_skip_forward();

	for (int i = 0; i < SKIP_CHOICES; i++) {
		settingsrow_pill_active(back_choice[i], SKIP_VALUES[i] == back);
		settingsrow_pill_active(forward_choice[i], SKIP_VALUES[i] == forward);
	}
}

static void pick_back_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	audiobook_set_skip_back((int)(intptr_t)lv_event_get_user_data(e));
	refresh_control_buttons();
	player_refresh_now_playing(); // the button it names changes glyph
}

static void pick_forward_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	audiobook_set_skip_forward((int)(intptr_t)lv_event_get_user_data(e));
	refresh_control_buttons();
	player_refresh_now_playing();
}

static lv_obj_t *make_control_row(lv_obj_t *parent, const char *title) {
	lv_obj_t *choices;
	settingsrow_pills(parent, title, &choices);
	return choices;
}

static void controls_loaded_cb(lv_event_t *e) {
	(void)e;
	refresh_control_buttons();
}

static void build_controls_page(gui_config_t *cfg) {
	lv_obj_t *container = settingsrow_page(audiobookcontrols_screen, cfg, "change_controls");

	lv_obj_t *back_row = make_control_row(container, "back_button");
	back_choice[0] = settingsrow_pill(back_row, "-10", AUDIOBOOK_SKIP_SHORT, pick_back_cb);
	back_choice[1] = settingsrow_pill(back_row, "-30", AUDIOBOOK_SKIP_LONG, pick_back_cb);
	back_choice[2] = settingsrow_pill(back_row, "-60", AUDIOBOOK_SKIP_HUGE, pick_back_cb);

	lv_obj_t *forward_row = make_control_row(container, "forward_button");
	forward_choice[0] = settingsrow_pill(forward_row, "+10", AUDIOBOOK_SKIP_SHORT, pick_forward_cb);
	forward_choice[1] = settingsrow_pill(forward_row, "+30", AUDIOBOOK_SKIP_LONG, pick_forward_cb);
	forward_choice[2] = settingsrow_pill(forward_row, "+60", AUDIOBOOK_SKIP_HUGE, pick_forward_cb);

	refresh_control_buttons();
	theme_register_refresh(refresh_control_buttons);
	lv_obj_add_event_cb(audiobookcontrols_screen, controls_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
}

// ---------------------------------------------------------------------------
// the scan page: the music scan's layout with its own icon and words
// ---------------------------------------------------------------------------

#define SCAN_POLL_MS 200

static lv_obj_t *scan_count_label;
static lv_obj_t *scan_status_label;
static lv_obj_t *scan_ok_button;
static lv_obj_t *scan_cancel_button;
static lv_timer_t *scan_poll_timer;

static char scan_root[512];

static void scan_show_finished(int found) {
	lv_label_set_text_fmt(scan_count_label, "%d", found);
	lv_label_set_text(scan_status_label, found == 1 ? tr("audiobook_found") : tr("audiobook_found_count"));

	lv_obj_set_hidden(scan_cancel_button, true);
	lv_obj_set_hidden(scan_ok_button, false);
	power_hold_screen_on(false);
}

static void scan_poll_cb(lv_timer_t *timer) {
	int found = audiobookdb_scan_found();
	lv_label_set_text_fmt(scan_count_label, "%d", found);

	if (audiobookdb_scan_running()) {
		return;
	}

	lv_timer_pause(timer);
	scan_show_finished(found);
	if (lv_screen_active() == audiobooks_screen) {
		show_word(lit, false); // left while it ran: the lists were read half way
	}
}

static void scan_ok_cb(lv_event_t *e) {
	(void)e;
	audiobooks_open();
	// The way here was menu -> Audiobooks -> scan, and walking back through a
	// finished scan would only confuse. From the list, back now means the menu.
	screen_history_reset();
}

static void scan_cancel_cb(lv_event_t *e) {
	(void)e;
	audiobookdb_scan_stop(); // the timer sees when it has
	power_hold_screen_on(false);
	audiobooks_open();
	screen_history_reset();
}

static void scan_begin(void) {
	lv_label_set_text(scan_count_label, "0");
	lv_label_set_text(scan_status_label, tr("audiobook_found_count"));
	lv_obj_set_hidden(scan_ok_button, true);
	lv_obj_set_hidden(scan_cancel_button, false);

	if (!audiobookdb_scan_start(scan_root)) {
		lv_label_set_text(scan_status_label, tr("no_card_to_scan"));
		lv_obj_set_hidden(scan_cancel_button, true);
		lv_obj_set_hidden(scan_ok_button, false);
		return;
	}

	power_hold_screen_on(true);
	lv_timer_reset(scan_poll_timer);
	lv_timer_resume(scan_poll_timer);
}

// Same contract as the music scan: minutes of work, so it asks first.
static void start_scan(void *user) {
	(void)user;
	switch_screen(audiobookscan_screen);
	scan_begin();
}

static void scan_row_cb(lv_event_t *e) {
	(void)e;
	confirm_show("audiobook_scan_audiobooks",
				 "audiobook_rescan_confirm_note",
				 "scan", start_scan, NULL);
}

static lv_obj_t *scan_make_button(const char *text, lv_event_cb_t cb, gui_config_t *cfg) {
	lv_obj_t *button = dialog_button(audiobookscan_screen, text, true, cb, NULL);
	lv_obj_set_width(button, 240);
	lv_obj_align(button, LV_ALIGN_BOTTOM_MID, 0, -(cfg->padding * 2));
	return button;
}

static void build_scan_page(gui_config_t *cfg) {
	// The folder and not the whole card: see the note in audiobookdb.c. Built
	// once here so the scan and the line under the button cannot disagree about
	// where books live.
	snprintf(scan_root, sizeof(scan_root), "%s/%s", cfg->sd_root_path ? cfg->sd_root_path : "", AUDIOBOOKDB_FOLDER);

	lv_obj_add_style(audiobookscan_screen, &theme_style_screen, 0);

	lv_obj_t *title = settingsrow_title(audiobookscan_screen, cfg, "scan_2");
	lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);

	int content_top = settingsrow_content_top(cfg);

	lv_obj_t *container = lv_obj_create(audiobookscan_screen);
	lv_obj_set_size(container, lv_pct(100), cfg->screen_height - content_top);
	lv_obj_align(container, LV_ALIGN_TOP_LEFT, 0, content_top);
	lv_obj_set_style_bg_opa(container, 0, 0);
	lv_obj_set_style_border_width(container, 0, 0);
	lv_obj_set_style_radius(container, 0, 0);
	lv_obj_set_style_pad_all(container, cfg->padding, 0);
	lv_obj_set_style_pad_gap(container, 10, 0);
	lv_obj_set_scrollable(container, false);
	lv_obj_set_flex_flow(container, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(container, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	lv_obj_t *book = lv_image_create(container);
	lv_image_set_src(book, &icon_book_headphones);
	lv_obj_add_style(book, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(book, LV_OPA_COVER, 0);
	lv_obj_set_style_pad_bottom(book, 16, 0);

	scan_count_label = lv_label_create(container);
	lv_label_set_text(scan_count_label, "0");
	lv_obj_set_style_text_color(scan_count_label, theme()->accent, 0);
	lv_obj_set_style_text_font(scan_count_label, &font_ui_32, 0);

	scan_status_label = lv_label_create(container);
	lv_label_set_text(scan_status_label, tr("audiobook_found_count"));
	lv_obj_add_style(scan_status_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(scan_status_label, &font_ui_26, 0);

	scan_cancel_button = scan_make_button("cancel", scan_cancel_cb, cfg);
	lv_obj_set_style_bg_color(scan_cancel_button, lv_color_make(210, 66, 58), 0);
	scan_ok_button = scan_make_button("ok", scan_ok_cb, cfg);
	lv_obj_set_hidden(scan_ok_button, true);

	scan_poll_timer = lv_timer_create(scan_poll_cb, SCAN_POLL_MS, NULL);
	lv_timer_pause(scan_poll_timer);
}

// ---------------------------------------------------------------------------
// the page: a word for each list, for the bookmarks and for the options
// ---------------------------------------------------------------------------

static const char *const WORD_TAGS[WORDS] = {
	"audiobook_continue", "audiobook_library", "audiobook_authors", "audiobook_series",
	"audiobook_finished", "bookmarks",		   "settings",
};

// The lists of the words before the bookmarks.
static const list_id_t WORD_LISTS[] = {LIST_CONTINUE, LIST_LIBRARY, LIST_AUTHORS, LIST_SERIES, LIST_FINISHED};

static pivothead_t head;
static lv_obj_t *marks_body;
static lv_obj_t *nothing_panel; // no card, or no books indexed

static bool lit_books(void) { return lit == WORD_CONTINUE || lit == WORD_LIBRARY || lit == WORD_FINISHED; }

static lv_obj_t *lit_body(void) {
	if (!lv_obj_is_hidden(nothing_panel)) {
		return nothing_panel;
	}
	return lit == WORD_SETTINGS ? settings_body : lit == WORD_BOOKMARKS ? marks_body : lit_books() ? book_list : names_list;
}

static void card_back(void) { show_word(lit, false); }

static void show_word(int word, bool slide) {
	lit = word;
	pivothead_light(&head, WORD_TAGS, word, slide);

	// Without the card or an index only the options have something to show.
	bool card = gui_card_available();
	bool nothing = word != WORD_SETTINGS && (!card || (!audiobookdb_scan_running() && audiobookdb_count() == 0));
	bool names_word = word == WORD_AUTHORS || word == WORD_SERIES;
	if (nothing && !card) {
		gridpage_show_no_card(NULL, nothing_panel, card_back);
	} else {
		gridpage_show_empty(NULL, nothing_panel, nothing);
	}
	lv_obj_set_hidden(names_list, nothing || !names_word);
	lv_obj_set_hidden(marks_body, nothing || word != WORD_BOOKMARKS);
	if (word == WORD_SETTINGS) {
		place(settings_body, audiobooks_screen);
	}
	lv_obj_set_hidden(settings_body, word != WORD_SETTINGS);
	lv_obj_set_hidden(page_sort, nothing || word >= WORD_BOOKMARKS);

	books_leave();
	if (!nothing && lit_books()) {
		books_show(audiobooks_screen, WORD_LISTS[word], "");
	} else if (lv_obj_get_parent(book_list) == audiobooks_screen) {
		lv_obj_set_hidden(book_list, true);
	}
	if (!nothing && names_word) {
		names_kind = WORD_LISTS[word];
		reload_names();
	}
	audiobookextras_show_books(!nothing && word == WORD_BOOKMARKS);
}

static bool turn(int step, bool now) {
	int to = lit + step;
	bool there = lv_screen_active() == audiobooks_screen && to >= 0 && to < WORDS;
	if (there && now) {
		show_word(to, true);
		pivothead_slide(lit_body(), (step > 0 ? 1 : -1) * lv_obj_get_width(lit_body()) / 3);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	int word = (int)(intptr_t)lv_event_get_user_data(e);
	if (!dragged() && word != lit) {
		turn(word - lit, true);
	}
}

static void page_sort_cb(lv_event_t *e) {
	if (dragged()) {
		return;
	}
	sort_menu_show(lv_event_get_current_target(e), WORD_LISTS[lit], lit_books() ? reload_books : reload_names);
}

static void section_scan_cb(lv_event_t *e) {
	(void)e;
	if (!dragged()) {
		start_scan(NULL);
	}
}

// The books in progress, or all of them when there are none.
void audiobooks_open(void) {
	audiobookdb_index_t *begun = audiobookdb_index_open(AUDIOBOOK_LIST_CONTINUE, NULL, AUDIOBOOK_ORDER_NAME, false);
	show_word(audiobookdb_index_count(begun) > 0 ? WORD_CONTINUE : WORD_LIBRARY, false);
	audiobookdb_index_close(begun);
	switch_screen(audiobooks_screen);
}

// A screen of their own and not the page, which may be what to go back to.
lv_obj_t *audiobooks_settings_screen(void) {
	if (lv_screen_active() == audiobooks_screen && lit == WORD_SETTINGS) {
		return audiobooks_screen;
	}
	place(settings_body, settings_screen);
	lv_obj_set_hidden(settings_body, false);
	return settings_screen;
}

// An index written by an older scan has no authors, series or folder books.
// It is read again once, the first time the page is opened, through the usual
// scan page.
static bool upgrade_offered;

// Back from another page it is as it was left, but for what has changed since.
static void page_loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "audiobooks"); // in the language of now
	refresh_settings_page();
	if (lit_body() == book_list && gui_card_available()) {
		pivothead_light(&head, WORD_TAGS, lit, false);
		books_refresh();
	} else if (lit_body() != names_list || !gui_card_available()) {
		show_word(lit, false);
	}
	if (gui_card_available() && !upgrade_offered && audiobookdb_needs_rescan()) {
		upgrade_offered = true;
		// After this page's own load has finished, not inside it.
		lv_async_call(start_scan, NULL);
	}
}

static void page_unloaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_slide(lit_body(), 0);
	if (lv_obj_get_parent(book_list) == audiobooks_screen) {
		books_leave();
	}
}

static void build_page(void) {
	lv_obj_set_scrollable(audiobooks_screen, false); // or a page swiped right takes its heading along
	// Up to the button's glyph, not its edge: the word just fits its second size.
	pivothead_build(&head, audiobooks_screen, page_cfg, "audiobooks",
					page_cfg->screen_width - page_cfg->padding - SORT_SIZE + 6);
	pivothead_set_heading(&head, "audiobooks");
	player_sheet_attach_drag(head.heading, true);
	for (int i = 0; i < WORDS; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
	}
	pivothead_light(&head, WORD_TAGS, lit, false);
	page_sort = sort_button(audiobooks_screen, page_sort_cb);

	marks_body = audiobookextras_books_body(audiobooks_screen, page_cfg, page_top);
	pivothead_swipe(marks_body, turn);

	nothing_panel = gridpage_empty_panel(audiobooks_screen, page_cfg, &icon_book_headphones, "audiobook_no_database",
										 section_scan_cb);
	lv_obj_set_y(nothing_panel, page_top);
	lv_obj_set_height(nothing_panel, page_cfg->screen_height - page_top);
	switcher_attach_back_gesture(nothing_panel);
	player_sheet_attach_drag(nothing_panel, true);
	pivothead_swipe(nothing_panel, turn);

	lv_obj_add_event_cb(audiobooks_screen, page_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(audiobooks_screen, page_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

void audiobooks_init(gui_config_t *cfg) {
	page_cfg = cfg;
	page_top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;
	books_screen = lv_obj_create(NULL);
	settings_screen = lv_obj_create(NULL);
	build_page();
	build_books();
	build_names();
	build_settings();
	build_controls_page(cfg);
	build_scan_page(cfg);
}
