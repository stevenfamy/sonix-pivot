#include "ebookpage.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "src/system/ebook/bookmarks.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/ebook/ebookcovers.h"
#include "src/gui/ebook/ebookmarkspage.h"
#include "src/gui/ebook/ebookreader.h"
#include "src/gui/ebook/ebooksettings.h"
#include "src/gui/fonts/fonts.h"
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
#include "src/system/library/library.h"

lv_obj_t *ebookpage_screen;

// ---------------------------------------------------------------------------
// The books
//
// Every .epub in the Ebook folder at the root of the card, under two words: the
// shelf, drawn as covers, and the bookmarks (ebookmarkspage.c).
//
// A cover is inside the book, which means opening the book to see it, so a
// worker brings the covers in behind the page (ebookcovers.c). The shelf is a
// small set of tiles that follows the scrolling, and a cover goes with the book
// it belongs to: what the shelf holds is a screenful and a row on either side,
// however many books are on it.
// ---------------------------------------------------------------------------

#define BOOKS_MAX 300
#define TILE_COLUMNS 3
#define TILE_ROWS 6 // four can show at once on the taller screen
#define TILE_POOL (TILE_COLUMNS * TILE_ROWS)
#define TILE_GAP 14
#define LABEL_GAP 6
#define LABEL_LINES 2

enum { WORD_LIBRARY, WORD_BOOKMARKS, WORDS };
static const char *const WORD_TAGS[WORDS] = {"audiobook_library", "bookmarks"};
static int lit = WORD_LIBRARY;

typedef struct {
	lv_obj_t *button;
	lv_obj_t *image;
	lv_obj_t *label;
	int index;
	cover_image_t cover;
	bool has_cover;
} tile_t;

static pivothead_t head;
static lv_obj_t *shelf, *shelf_body, *shelf_empty;
static lv_obj_t *marks_body;
static lv_obj_t *no_card_panel;
static tile_t tiles[TILE_POOL];
static int tile_pitch;

static gui_config_t *g_cfg;
static char books_dir[512];
static ebook_entry_t *books;
static int book_count;
static int last_read = -1; // which of them was read last, -1 when none was
static uint32_t covers_token;

static bool turn(int step, bool now);

// The book at a place on the shelf. The one read last stands in front of the
// others, which stay in order; the bookmarks keep the order of the folder.
static int book_at(int place) {
	return place == 0 && last_read >= 0 ? last_read : place <= last_read ? place - 1 : place;
}

static void book_path(int index, char *out, size_t size) {
	snprintf(out, size, "%s/%s", books_dir, books[index].file);
}

// ---------------------------------------------------------------------------
// the shelf
// ---------------------------------------------------------------------------

// What is there before the cover arrives, and what stays when the book has
// none. A blank hole would read as a shelf that failed to load.
static void tile_show_glyph(tile_t *tile) {
	lv_image_set_src(tile->image, &icon_ebook_cover_small);
	lv_obj_set_style_image_recolor_opa(tile->image, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(tile->image, 1, 0);
}

static void tile_drop_cover(tile_t *tile) {
	if (tile->has_cover) {
		tile_show_glyph(tile); // stop pointing at the pixels before they go
		cover_free(&tile->cover);
		tile->has_cover = false;
	}
}

static void tile_bind(tile_t *tile, int index) {
	if (tile->index == index) {
		return;
	}
	tile_drop_cover(tile);
	tile->index = index;
	lv_obj_set_hidden(tile->button, index < 0);
	if (index < 0) {
		return;
	}
	lv_obj_set_pos(tile->button, index % TILE_COLUMNS * (EBOOKCOVERS_WIDTH + TILE_GAP), index / TILE_COLUMNS * tile_pitch);
	lv_label_set_text(tile->label, books[book_at(index)].name);
	lv_obj_remove_style(tile->label, &theme_style_accent_text, 0);
	if (index == 0 && last_read >= 0) {
		lv_obj_add_style(tile->label, &theme_style_accent_text, 0);
	}
}

static void shelf_update(void) {
	int row_count = (book_count + TILE_COLUMNS - 1) / TILE_COLUMNS;
	int first = lv_obj_get_scroll_y(shelf) / tile_pitch - 1;
	first = LV_MAX(LV_MIN(first, row_count - TILE_ROWS), 0) * TILE_COLUMNS;
	for (int i = first; i < first + TILE_POOL; i++) {
		tile_bind(&tiles[i % TILE_POOL], i < book_count ? i : -1);
	}
	// The books that have a tile and no others, or a cover would be read for
	// nobody and not again for the tile that comes later.
	ebookcovers_want(covers_token, first, LV_MIN(first + TILE_POOL, book_count) - 1);
}

static void scrolled_cb(lv_event_t *e) {
	(void)e;
	shelf_update();
}

static bool cover_ready(int index, const char *title, const cover_image_t *cover) {
	if (index < 0 || index >= book_count) {
		return false;
	}
	tile_t *tile = &tiles[index % TILE_POOL];
	bool shown = tile->index == index;
	char *name = books[book_at(index)].name;
	if (title[0]) {
		snprintf(name, sizeof(books[0].name), "%s", title);
	}
	if (shown) {
		lv_label_set_text(tile->label, name); // which the bookmarks may have found first
	}
	if (!shown || !cover || tile->has_cover) {
		return false;
	}
	tile->cover = *cover;
	tile->has_cover = true;
	lv_image_set_src(tile->image, &tile->cover.dsc);
	lv_obj_set_style_image_recolor_opa(tile->image, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(tile->image, 0, 0);
	return true;
}

static void covers_begin(void) {
	// One contiguous array of names is what ebookcovers wants.
	char(*files)[256] = book_count ? calloc((size_t)book_count, sizeof(files[0])) : NULL;
	if (!files) {
		return;
	}
	for (int i = 0; i < book_count; i++) {
		memcpy(files[i], books[book_at(i)].file, sizeof(files[0]));
	}
	covers_token = ebookcovers_start(books_dir, (const char(*)[256])files, book_count, cover_ready);
	free(files);
}

static void tile_clicked_cb(lv_event_t *e) {
	const tile_t *tile = lv_event_get_user_data(e);
	if (metrolist_dragged() || tile->index < 0 || tile->index >= book_count) {
		return;
	}
	char path[800];
	book_path(book_at(tile->index), path, sizeof(path));
	ebookreader_open(path);
}

static void build_shelf(int top) {
	shelf = metrolist_create(ebookpage_screen, g_cfg, top, turn, scrolled_cb, &shelf_body, &shelf_empty);
	lv_label_set_text(shelf_empty, tr("ebook_empty_note"));

	int label_height = LABEL_LINES * lv_font_get_line_height(fonts_metro(false));
	int height = EBOOKCOVERS_HEIGHT + LABEL_GAP + label_height;
	tile_pitch = height + TILE_GAP;
	for (int i = 0; i < TILE_POOL; i++) {
		tile_t *tile = &tiles[i];
		tile->index = -1;
		tile->button = lv_button_create(shelf_body);
		settingsrow_plain(tile->button);
		lv_obj_set_size(tile->button, EBOOKCOVERS_WIDTH, height);
		lv_obj_set_style_pad_ver(tile->button, 0, 0);
		lv_obj_set_hidden(tile->button, true);
		lv_obj_add_event_cb(tile->button, tile_clicked_cb, LV_EVENT_CLICKED, tile);

		tile->image = lv_image_create(tile->button);
		lv_obj_set_size(tile->image, EBOOKCOVERS_WIDTH, EBOOKCOVERS_HEIGHT);
		lv_image_set_inner_align(tile->image, LV_IMAGE_ALIGN_CENTER);
		lv_obj_set_style_image_recolor(tile->image, PIVOTHEAD_QUIET, 0);
		lv_obj_set_style_border_color(tile->image, PIVOTHEAD_QUIET, 0);
		tile_show_glyph(tile);

		tile->label = lv_label_create(tile->button);
		lv_label_set_long_mode(tile->label, LV_LABEL_LONG_DOT);
		lv_obj_set_width(tile->label, EBOOKCOVERS_WIDTH);
		lv_obj_set_style_max_height(tile->label, label_height, 0);
		lv_obj_set_y(tile->label, EBOOKCOVERS_HEIGHT + LABEL_GAP);
		lv_obj_set_style_text_font(tile->label, fonts_metro(false), 0);
	}
}

// ---------------------------------------------------------------------------
// the folder
// ---------------------------------------------------------------------------

static void books_free(void) {
	// Told, not waited for: the worker stops within one book of here, in its
	// own time. Joining it would hold the page being left on screen and
	// unresponsive.
	ebookcovers_stop(covers_token);
	ebookmarkspage_show(books_dir, NULL, 0);
	for (int i = 0; i < TILE_POOL; i++) {
		tile_bind(&tiles[i], -1);
	}
	free(books);
	books = NULL;
	book_count = 0;
	last_read = -1;
}

// In the order the music lists have: "The" skipped, accents folded away.
static int compare_books(const void *a, const void *b) {
	const ebook_entry_t *x = a, *y = b;
	int order = library_collate_listorder(NULL, (int)strlen(x->name), x->name, (int)strlen(y->name), y->name);
	return order ? order : strcmp(x->file, y->file);
}

static void find_last_read(void) {
	static char at_top[24];
	const char *last = config_store_get(config_ebook_store(), "ebook", "last", "");
	last_read = -1;
	for (int i = 0; i < book_count && last_read < 0; i++) {
		char path[800], key[24];
		book_path(i, path, sizeof(path));
		bookmark_key(path, key, sizeof(key));
		if (strcmp(key, last) == 0) {
			last_read = i;
		}
	}
	// Coming back from another book than before, that is what to see.
	if (last_read >= 0 && strcmp(at_top, last) != 0) {
		snprintf(at_top, sizeof(at_top), "%s", last);
		lv_obj_scroll_to_y(shelf, 0, LV_ANIM_OFF);
	}
}

static void scan_folder(void) {
	snprintf(books_dir, sizeof(books_dir), "%s/Ebook", g_cfg->sd_root_path ? g_cfg->sd_root_path : "");
	books = calloc(BOOKS_MAX, sizeof(*books));
	DIR *d = books ? opendir(books_dir) : NULL;
	if (!d) {
		return;
	}
	struct dirent *de;
	while ((de = readdir(d)) != NULL && book_count < BOOKS_MAX) {
		size_t len = strlen(de->d_name);
		if (len < 6 || len >= sizeof(books[0].file) || strcasecmp(de->d_name + len - 5, ".epub") != 0) {
			continue;
		}
		ebook_entry_t *book = &books[book_count++];
		memcpy(book->file, de->d_name, len + 1);
		snprintf(book->name, sizeof(book->name), "%.*s", (int)(len - 5), de->d_name);
		// By its title once the shelf has shown it. Before that only its file name
		// is known, and it stands by that until the page is opened again: opening
		// every book to ask would hold the page up.
		char path[800], title[sizeof(book->name)];
		book_path(book_count - 1, path, sizeof(path));
		if (cover_book_title(path, EBOOKCOVERS_WIDTH, EBOOKCOVERS_HEIGHT, title, sizeof(title)) &&
			strcmp(title, book->file) != 0) { // what a book without a title is kept under
			memcpy(book->name, title, sizeof(title));
		}
	}
	closedir(d);
	if (book_count) {
		qsort(books, (size_t)book_count, sizeof(*books), compare_books);
		find_last_read();
	}
}

// ---------------------------------------------------------------------------
// the page
// ---------------------------------------------------------------------------

static lv_obj_t *lit_body(void) {
	return !lv_obj_is_hidden(no_card_panel) ? no_card_panel : lit == WORD_LIBRARY ? shelf : marks_body;
}

static void show_word(int word, bool slide) {
	lit = word;
	pivothead_light(&head, WORD_TAGS, word, slide);

	bool card = lv_obj_is_hidden(no_card_panel);
	lv_obj_set_hidden(shelf, !card || word != WORD_LIBRARY);
	lv_obj_set_hidden(marks_body, !card || word != WORD_BOOKMARKS);
	if (word == WORD_BOOKMARKS) {
		ebookmarkspage_show(books_dir, books, book_count);
		return;
	}
	ebookmarkspage_show(books_dir, NULL, 0);
	lv_obj_set_hidden(shelf_empty, book_count > 0);
	covers_begin();
	shelf_update();
}

static void books_load(void) {
	books_free();
	if (gui_card_available()) {
		gridpage_show_empty(NULL, no_card_panel, false);
		scan_folder();
	} else {
		gridpage_show_no_card(NULL, no_card_panel, books_load);
	}
	metrolist_set_height(shelf, shelf_body, (book_count + TILE_COLUMNS - 1) / TILE_COLUMNS * tile_pitch);
	show_word(lit, false);
}

static bool turn(int step, bool now) {
	int to = lit + step;
	bool there = lv_screen_active() == ebookpage_screen && to >= 0 && to < WORDS;
	if (there && now) {
		show_word(to, true);
		pivothead_slide(lit_body(), step * lv_obj_get_width(lit_body()) / 3);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	int word = (int)(intptr_t)lv_event_get_user_data(e);
	if (!metrolist_dragged() && word != lit) {
		turn(word - lit, true);
	}
}

static void settings_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		switch_screen(ebooksettings_screen);
	}
}

void ebookpage_open(void) {
	lit = WORD_LIBRARY;
	lv_obj_scroll_to_y(shelf, 0, LV_ANIM_OFF);
	lv_obj_scroll_to_y(marks_body, 0, LV_ANIM_OFF);
	switch_screen(ebookpage_screen);
}

// The folder is read on arrival and not in ebookpage_open(), because arriving
// is not only what the word on More does: closing a book comes back here
// through the history, with another book read last and perhaps a mark more.
static void loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "books"); // in the language of now
	books_load();
}

static void unloaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_slide(lit_body(), 0);
	books_free();
}

void ebookpage_init(gui_config_t *cfg) {
	g_cfg = cfg;
	int top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;

	ebookpage_screen = lv_obj_create(NULL);
	lv_obj_add_style(ebookpage_screen, &theme_style_screen, 0);
	lv_obj_set_scrollable(ebookpage_screen, false); // or a page swiped right takes its heading along

	pivothead_build(&head, ebookpage_screen, cfg, "books", cfg->screen_width - cfg->padding - METROLIST_BUTTON);
	pivothead_set_heading(&head, "books");
	player_sheet_attach_drag(head.heading, true);
	for (int i = 0; i < WORDS; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
	}
	pivothead_light(&head, WORD_TAGS, lit, false);
	metrolist_button(ebookpage_screen, cfg, 0, &icon_music_settings, settings_cb);

	build_shelf(top);
	marks_body = ebookmarkspage_body(ebookpage_screen, cfg, top, turn);

	no_card_panel = gridpage_empty_panel(ebookpage_screen, cfg, &icon_sd_card, "sd_card_missing", NULL);
	lv_obj_set_y(no_card_panel, top);
	lv_obj_set_height(no_card_panel, cfg->screen_height - top);
	switcher_attach_back_gesture(no_card_panel);
	player_sheet_attach_drag(no_card_panel, true);
	pivothead_swipe(no_card_panel, turn);

	lv_obj_add_event_cb(ebookpage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(ebookpage_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}
