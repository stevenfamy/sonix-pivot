#include "ebookmarkspage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/ebook/bookmarks.h"
#include "src/gui/ebook/ebookcovers.h"
#include "src/gui/ebook/ebookreader.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"

// ---------------------------------------------------------------------------
// The bookmarks
//
// Which books have any is worked out by asking bookmarks.c about each one in
// the folder, rather than by keeping a list. Nothing then has to store a path,
// a book deleted from the card stops appearing on its own, and the list can
// never name a book that is not there.
//
// A title is inside the book, so the titles come in behind, from the worker
// that reads the shelf's covers.
// ---------------------------------------------------------------------------

// The lowest row is a mark without text, 46 px; these fill the taller screen
// with some to spare.
#define ROW_POOL 16
#define ROW_GAP 16
#define GROUP_GAP 6	  // more, above a book's name that is not the first
#define NAME_LINES 2  // of a book, before the dots
#define TEXT_LINES 3  // of a mark: all that BOOKMARK_TEXT_MAX letters come to

typedef struct {
	int book; // in the caller's books
	int mark; // which of its bookmarks, -1 for the line with its name
	int y, height;
} item_t;

typedef struct {
	lv_obj_t *button;
	lv_obj_t *name;
	lv_obj_t *line;
	int index;
} row_t;

static lv_obj_t *list, *body, *empty_note;
static row_t rows[ROW_POOL];
static int row_width;

static const char *books_dir;
static ebook_entry_t *books;
static int book_count;

static item_t *items;
static int item_count;

static int *marked; // the books that have any, by the worker's numbering
static int marked_count;
static uint32_t titles_token;

static void book_path(int book, char *out, size_t size) { snprintf(out, size, "%s/%s", books_dir, books[book].file); }

static int text_height(const char *text, const lv_font_t *font, int lines) {
	int space = lv_obj_get_style_text_line_space(rows[0].name, 0);
	lv_point_t size;
	lv_text_get_size(&size, text, font, 0, space, row_width, LV_TEXT_FLAG_NONE);
	return LV_MIN(size.y, lines * lv_font_get_line_height(font) + (lines - 1) * space);
}

static void item_measure(item_t *item) {
	if (item->mark < 0) {
		item->height = text_height(books[item->book].name, fonts_metro_row(), NAME_LINES);
		return;
	}
	char path[800];
	bookmark_t bm;
	book_path(item->book, path, sizeof(path));
	item->height = lv_font_get_line_height(fonts_metro(false));
	if (bookmark_get(path, item->mark, &bm) && bm.text[0]) {
		item->height += text_height(bm.text, fonts_metro_line(), TEXT_LINES);
	}
}

static void row_bind(row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	row->index = index;
	bool there = index >= 0 && index < item_count;
	lv_obj_set_hidden(row->button, !there);
	if (!there) {
		return;
	}

	const item_t *item = &items[index];
	bool heading = item->mark < 0;
	const lv_font_t *font = heading ? fonts_metro_row() : fonts_metro_line();
	char path[800];
	bookmark_t bm = {0};
	book_path(item->book, path, sizeof(path));
	if (!heading) {
		bookmark_get(path, item->mark, &bm);
		char chapter[64], lower[64];
		snprintf(chapter, sizeof(chapter), tr("chapter_n"), (int)bm.spine + 1);
		metro_lower(chapter, lower, sizeof(lower));
		lv_label_set_text(row->line, lower);
	}
	lv_obj_set_y(row->button, item->y);
	lv_obj_set_height(row->button, item->height);
	lv_obj_set_clickable(row->button, !heading);
	lv_obj_set_hidden(row->line, heading);
	lv_obj_set_hidden(row->name, !heading && !bm.text[0]);
	lv_obj_remove_style(row->name, &theme_style_accent_text, 0);
	if (heading) {
		lv_obj_add_style(row->name, &theme_style_accent_text, 0);
	}
	lv_obj_set_style_text_font(row->name, font, 0);
	// A cap and not a height is what puts the dots at the end of the last line.
	lv_obj_set_style_max_height(row->name, item->height, 0);
	lv_label_set_text(row->name, heading ? books[item->book].name : bm.text);
}

static void window_update(void) {
	int scroll = lv_obj_get_scroll_y(list);
	int first = 0;
	while (first < item_count && items[first].y + items[first].height <= scroll) {
		first++;
	}
	first = LV_MAX(LV_MIN(first - 1, item_count - ROW_POOL), 0);
	for (int i = first; i < first + ROW_POOL; i++) {
		row_bind(&rows[i % ROW_POOL], i < item_count ? i : -1);
	}
}

static void scrolled_cb(lv_event_t *e) {
	(void)e;
	window_update();
}

// Puts the rows below each other again, their heights being known.
static void place(void) {
	int y = 0;
	for (int i = 0; i < item_count; i++) {
		if (items[i].mark < 0 && i > 0) {
			y += GROUP_GAP;
		}
		items[i].y = y;
		y += items[i].height + ROW_GAP;
	}
	for (int i = 0; i < ROW_POOL; i++) {
		rows[i].index = -2; // what an entry says may have changed
	}
	metrolist_set_height(list, body, y);
	window_update();
	lv_obj_set_hidden(empty_note, item_count > 0);
}

static void fill(void) {
	free(items);
	free(marked);
	items = NULL;
	marked = NULL;
	item_count = marked_count = 0;

	int most = 0;
	char path[800];
	for (int i = 0; i < book_count; i++) {
		book_path(i, path, sizeof(path));
		int count = bookmark_count(path);
		most += count ? count + 1 : 0;
	}
	if (most) {
		items = malloc((size_t)most * sizeof(*items));
		marked = malloc((size_t)most * sizeof(*marked));
	}
	for (int i = 0; items && marked && i < book_count; i++) {
		book_path(i, path, sizeof(path));
		int count = bookmark_count(path);
		if (!count) {
			continue; // a book nobody has marked is not in this list
		}
		marked[marked_count++] = i;
		for (int mark = -1; mark < count; mark++) {
			items[item_count] = (item_t){.book = i, .mark = mark};
			item_measure(&items[item_count++]);
		}
	}
	place();
}

// The covers are the shelf's: only the title is wanted here.
static bool title_ready(int index, const char *title, const cover_image_t *cover) {
	(void)cover;
	if (index < 0 || index >= marked_count || !title[0] || strcmp(books[marked[index]].name, title) == 0) {
		return false;
	}
	int book = marked[index];
	snprintf(books[book].name, sizeof(books[book].name), "%s", title);
	for (int i = 0; i < item_count; i++) {
		if (items[i].book == book && items[i].mark < 0) {
			item_measure(&items[i]);
		}
	}
	place();
	return false;
}

static void titles_begin(void) {
	char(*files)[256] = marked_count ? calloc((size_t)marked_count, sizeof(files[0])) : NULL;
	if (!files) {
		return;
	}
	for (int i = 0; i < marked_count; i++) {
		memcpy(files[i], books[marked[i]].file, sizeof(files[0]));
	}
	titles_token = ebookcovers_start(books_dir, (const char(*)[256])files, marked_count, title_ready);
	free(files);
	ebookcovers_want(titles_token, 0, marked_count - 1);
}

void ebookmarkspage_show(const char *dir, ebook_entry_t *from, int count) {
	ebookcovers_stop(titles_token);
	books_dir = dir;
	books = from;
	book_count = from ? count : 0;
	if (from) {
		fill();
		titles_begin();
		return;
	}
	// The height stays, and with it how far the list was scrolled: coming back
	// from a mark it is as it was left.
	free(items);
	free(marked);
	items = NULL;
	marked = NULL;
	item_count = marked_count = 0;
	window_update();
}

// ---------------------------------------------------------------------------
// what a row does
// ---------------------------------------------------------------------------

// True from a long press until the release it belongs to has gone by. LVGL
// sends LV_EVENT_CLICKED on release whether or not a long press was sent first,
// so without this a hold would open the menu and then the book behind it.
static bool swallow_next_click;

static void row_pressed_cb(lv_event_t *e) {
	(void)e;
	swallow_next_click = false; // a fresh press, whatever the last one left
}

// The mark a row stands for: its book's path and its number there.
static bool row_mark(const row_t *row, char *path, size_t size, int *mark) {
	if (row->index < 0 || row->index >= item_count || items[row->index].mark < 0) {
		return false;
	}
	book_path(items[row->index].book, path, size);
	*mark = items[row->index].mark;
	return true;
}

static void row_clicked_cb(lv_event_t *e) {
	char path[800];
	int mark;
	bookmark_t bm;
	if (swallow_next_click || metrolist_dragged() ||
		!row_mark(lv_event_get_user_data(e), path, sizeof(path), &mark)) {
		return;
	}
	if (bookmark_get(path, mark, &bm)) {
		ebookreader_open_at(path, bm.spine, bm.block, bm.offset);
	}
}

// Which one the menu is about: the rows may stand for others by the time it is
// answered.
static char menu_path[800];
static int menu_mark;

static void delete_mark_action(void *user) {
	(void)user;
	if (bookmark_remove(menu_path, menu_mark)) {
		toast_plain("ebookmarks_bookmark_deleted");
		ebookmarkspage_show(books_dir, books, book_count);
	}
}

static void row_held_cb(lv_event_t *e) {
	if (metrolist_dragged() || !row_mark(lv_event_get_user_data(e), menu_path, sizeof(menu_path), &menu_mark)) {
		return;
	}
	swallow_next_click = true;
	static const popover_item_t menu[] = {{"ebookmarks_delete_bookmark", delete_mark_action, NULL, false}};
	popover_show(lv_event_get_current_target(e), menu, 1);
}

lv_obj_t *ebookmarkspage_body(lv_obj_t *screen, gui_config_t *cfg, int top, pivothead_turn_t turn) {
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;
	list = metrolist_create(screen, cfg, top, turn, scrolled_cb, &body, &empty_note);
	lv_label_set_text(empty_note, tr("ebookmarks_empty_note"));
	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &rows[i];
		row->button = metrolist_row(body, 1, row_clicked_cb, row);
		lv_obj_set_ext_click_area(row->button, ROW_GAP / 2); // a mark without text is one low line
		lv_obj_add_event_cb(row->button, row_pressed_cb, LV_EVENT_PRESSED, NULL);
		lv_obj_add_event_cb(row->button, row_held_cb, LV_EVENT_LONG_PRESSED, row);
		metrolist_row_text(row->button, &row->name, &row->line);
		row->index = -1;
	}
	return list;
}
