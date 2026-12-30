#include "search.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/homepanel.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/library/medialist.h"
#include "src/gui/library/playlistpage.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"
#include "src/system/library/library.h"
#include "src/system/library/playlists.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"

lv_obj_t *search_screen;

// ---------------------------------------------------------------------------
// The search page
//
// The query is typed in full and run by the keyboard's search key. Its hits
// come back as three lists -- tracks, albums, artists -- each one whole, under
// the words of the page, which stay when there is nothing in theirs.
//
// A list holds row ids, not rows (library_index_t): a query that matches most
// of the card costs four bytes a hit. What is drawn is a pool of rows that
// follows the scroll, bound to the hits under it, the way the library lists
// work.
// ---------------------------------------------------------------------------

#define SEARCH_THUMB 72
#define SEARCH_ROW_H 96
#define SEARCH_PITCH 108
#define SEARCH_THUMB_POLL_MS 200
#define SEARCH_FIELD_TOP 150 // under the heading
#define SEARCH_FIELD_H 56
#define SEARCH_WORDS_DOWN 58 // from where the words of other pages are
#define SEARCH_KEYBOARD_H 316 // tall enough for honest fingertip-sized keys

// Rows on screen at once on the tallest panel, plus one beyond each edge. One
// coverloader slot each, out of the page's COVERLOADER_SEARCH_COUNT.
#define SEARCH_POOL 12

typedef enum {
	CAT_TRACKS = 0,
	CAT_ALBUMS,
	CAT_ARTISTS,
	CAT_COUNT,
} category_t;

static const library_list_t CAT_KIND[CAT_COUNT] = {LIBRARY_LIST_TRACKS, LIBRARY_LIST_ALBUMS, LIBRARY_LIST_ARTISTS};
static const char *const CAT_LABEL[CAT_COUNT] = {"search_tracks_2", "albums", "artists"};

static lv_obj_t *field;		// the textarea the keyboard types into
static lv_obj_t *clear_btn; // the x that empties it
static keyboard_t *keyboard;
static pivothead_t head;
static lv_obj_t *results;	  // the scrolling list
static lv_obj_t *body;		  // inside it, as tall as every hit of the category
static lv_obj_t *count_label; // on the body, over the first row
static lv_obj_t *empty_label; // "no results"
static void search_keyboard_show(bool visible);
static int results_height; // without the keyboard
static int row_width;

// The query the results answer, and the hits of each category. NULL handles
// while no search stands.
static char searched[256];
static library_index_t *cat_ix[CAT_COUNT];
static int cat_count[CAT_COUNT];
static int cat_scroll[CAT_COUNT];
static category_t current_cat = CAT_TRACKS;

typedef struct {
	lv_obj_t *button;
	lv_obj_t *icon;
	lv_obj_t *title;
	lv_obj_t *subtitle;
	int index; // the hit bound, -1 for none
	char name[256]; // a track's title, an album's value, an artist
	char path[512]; // a track's file, an album's first track
	// The artwork, through slot COVERLOADER_SEARCH_BASE + the row's place in
	// the pool.
	const lv_image_dsc_t *glyph; // what the row shows without a picture
	bool requested;
	bool settled; // nothing more to wait for (arrived, or there is none)
	bool has_image;
	cover_image_t image;
} row_t;

static row_t rows[SEARCH_POOL];
static lv_timer_t *thumb_timer;

// ---------------------------------------------------------------------------
// Artwork
// ---------------------------------------------------------------------------

static int row_slot(const row_t *row) { return COVERLOADER_SEARCH_BASE + (int)(row - rows); }

// Lets go of the row's picture and of any decode still pending for it, and
// puts its glyph back.
static void row_drop_art(row_t *row) {
	coverloader_release(row_slot(row));
	if (row->has_image) {
		if (row->icon) {
			lv_image_set_src(row->icon, row->glyph ? row->glyph : &icon_music2);
			lv_obj_set_style_image_recolor_opa(row->icon, LV_OPA_COVER, 0);
		}
		cover_free(&row->image);
	}
	row->has_image = false;
	row->requested = false;
	row->settled = false;
}

static void art_drop_pictures(void) {
	for (int i = 0; i < SEARCH_POOL; i++) {
		row_drop_art(&rows[i]);
	}
	if (thumb_timer) {
		lv_timer_pause(thumb_timer);
	}
}

// Same wait as the streaming pages, and for the same reason: tapping a hit goes
// to the player, and coming straight back must not cost a dozen decodes off the
// card.
#define ART_DROP_DELAY_MS 20000

static lv_timer_t *art_drop_timer;

static void art_drop_cb(lv_timer_t *timer) {
	lv_timer_pause(timer);
	art_drop_pictures();

	// And back to the kernel, not merely back to the arena. A thumbnail is
	// 7200 bytes, well under the 96 kB mmap threshold main.c sets, so the
	// thumbnails come out of the heap rather than out of their own mappings
	// and freeing them alone leaves the arena holding the space.
	malloc_trim(0);
}

// Hands each bound row's artwork request to the loader and collects the
// results as they arrive.
static void thumbs_update(void) {
	bool pending = false;

	for (int i = 0; i < SEARCH_POOL; i++) {
		row_t *row = &rows[i];
		if (row->index < 0 || row->settled || !row->path[0] || current_cat == CAT_ARTISTS) {
			continue;
		}

		int slot = row_slot(row);
		if (!row->requested) {
			coverloader_request(slot, row->path, SEARCH_THUMB);
			row->requested = true;
		}

		bool finished = false;
		cover_image_t image;
		if (coverloader_take(slot, &image, &finished)) {
			row->image = image;
			row->has_image = true;
			row->settled = true;
			// Album art must not be tinted the way the glyphs are.
			lv_image_set_src(row->icon, &row->image.dsc);
			lv_obj_set_style_image_recolor_opa(row->icon, LV_OPA_TRANSP, 0);
		} else if (finished) {
			row->settled = true; // this file carries no artwork
		} else {
			pending = true;
		}
	}

	if (pending) {
		lv_timer_resume(thumb_timer);
	}
}

static void thumb_timer_cb(lv_timer_t *timer) {
	lv_timer_pause(timer); // thumbs_update turns it back on while work remains
	if (lv_screen_active() == search_screen) {
		thumbs_update();
	}
}

// ---------------------------------------------------------------------------
// The menu a track hit opens on a long press
// ---------------------------------------------------------------------------

// The popover holds at most six rows.
#define MENU_PLAYLISTS_MAX 6

static char menu_path[512];
static char menu_name[256];
static lv_obj_t *menu_anchor;
// The playlists that hold the track, gathered when the menu opens.
static char menu_playlists[MENU_PLAYLISTS_MAX][128];
static int menu_playlist_count;

static void menu_fav_action(void *user) {
	(void)user;
	if (menu_path[0]) {
		library_fav_toggle(menu_path, menu_name, "");
	}
}

// Where "add to queue" puts it, the same as the library lists' menu. The
// queue on disk is written now so a power-off does not lose the addition.
static void menu_mix_action(void *user) {
	(void)user;
	player_start_mix(LIBRARY_FILTER_NONE, menu_path, menu_name);
}

static void menu_queue_action(void *user) {
	(void)user;
	if (menu_path[0] && playlist_enqueue(menu_path)) {
		device_state_queue_changed();
		toast_success("added_to_the_queue");
	}
}

static void menu_playlist_action(void *user) {
	(void)user;
	if (menu_path[0]) {
		playlistpage_add_track(menu_path);
	}
}

static void menu_remove_from(const char *playlist) {
	if (playlists_remove_track(playlist, menu_path)) {
		toast_success("medialist_track_removed");
	} else {
		gui_notify_popup("medialist_remove_failed");
	}
}

static void menu_remove_one_action(void *user) {
	int i = (int)(intptr_t)user;
	if (i >= 0 && i < menu_playlist_count && menu_path[0]) {
		menu_remove_from(menu_playlists[i]);
	}
}

static void remove_menu_show_async(void *user) {
	(void)user;
	if (menu_playlist_count < 1 || !gui_obj_alive(menu_anchor)) {
		return;
	}
	popover_item_t items[MENU_PLAYLISTS_MAX];
	for (int i = 0; i < menu_playlist_count; i++) {
		items[i] = (popover_item_t){menu_playlists[i], menu_remove_one_action, (void *)(intptr_t)i, false};
	}
	popover_show(menu_anchor, items, menu_playlist_count);
}

// One playlist holds the track: it leaves that one. Several: a second menu
// names them, and the track leaves the one picked. That menu is built on the
// next pass of the loop, because this runs inside the click of a row the
// popover is about to delete.
static void menu_remove_action(void *user) {
	(void)user;
	if (menu_playlist_count == 1) {
		menu_remove_from(menu_playlists[0]);
	} else if (menu_playlist_count > 1) {
		lv_async_call(remove_menu_show_async, NULL);
	}
}

static bool collect_playlist_cb(const char *name, void *user) {
	(void)user;
	if (playlists_has_track(name, menu_path)) {
		snprintf(menu_playlists[menu_playlist_count], sizeof(menu_playlists[0]), "%s", name);
		menu_playlist_count++;
	}
	return menu_playlist_count < MENU_PLAYLISTS_MAX;
}

static void track_long_pressed_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	row_t *row = lv_event_get_user_data(e);
	if (!row || current_cat != CAT_TRACKS || row->index < 0 || !row->path[0]) {
		return;
	}

	// The lift that ends this press would otherwise arrive as a click and
	// start the track.
	lv_indev_t *indev = lv_indev_active();
	if (indev) {
		lv_indev_wait_release(indev);
	}

	snprintf(menu_path, sizeof(menu_path), "%s", row->path);
	snprintf(menu_name, sizeof(menu_name), "%s", row->name);
	menu_anchor = row->button;

	menu_playlist_count = 0;
	playlists_for_each(collect_playlist_cb, NULL);

	popover_item_t items[6];
	int n = 0;
	items[n++] = (popover_item_t){
		library_fav_contains(menu_path) ? "remove_from_favourites" : "medialist_add_to_favourites", menu_fav_action, NULL,
		false};
	items[n++] = (popover_item_t){"add_to_queue", menu_queue_action, NULL, false};
	items[n++] = (popover_item_t){"add_to_playlist", menu_playlist_action, NULL, false};
	if (menu_playlist_count > 0) {
		items[n++] = (popover_item_t){"medialist_remove_from_playlist", menu_remove_action, NULL, false};
	}
	items[n++] = (popover_item_t){"start_a_mix", menu_mix_action, NULL, false};
	items[n++] = homepanel_pin_item(LIBRARY_PIN_SONG, menu_path, menu_name);
	popover_show(menu_anchor, items, n);
}

// ---------------------------------------------------------------------------
// The list
// ---------------------------------------------------------------------------

static void run_search(const char *query, bool keep_place);

// The line with the number of hits, over the rows.
static int count_height(void) { return lv_font_get_line_height(fonts_metro(false)) + 12; }

// One hit, read out of a window of the index.
typedef struct {
	char name[256];
	char path[512];
	char artist[256];
} hit_t;

typedef struct {
	hit_t *hits;
	int count;
} window_ctx_t;

static bool window_cb(const char *name, const char *path, const char *artist, void *user) {
	window_ctx_t *ctx = user;
	hit_t *hit = &ctx->hits[ctx->count++];
	snprintf(hit->name, sizeof(hit->name), "%s", name ? name : "");
	snprintf(hit->path, sizeof(hit->path), "%s", path ? path : "");
	snprintf(hit->artist, sizeof(hit->artist), "%s", artist ? artist : "");
	return true;
}

static void row_bind(row_t *row, int index, const hit_t *hit) {
	row_drop_art(row);
	row->index = index;
	snprintf(row->name, sizeof(row->name), "%s", hit->name);
	snprintf(row->path, sizeof(row->path), "%s", hit->path);

	// An artist is a name alone.
	if (current_cat == CAT_ARTISTS) {
		row->path[0] = '\0';
	}
	row->glyph = current_cat == CAT_ALBUMS ? &icon_album : &icon_music2;
	lv_image_set_src(row->icon, row->glyph);
	lv_obj_set_style_image_recolor_opa(row->icon, LV_OPA_COVER, 0);
	lv_obj_set_hidden(row->icon, current_cat == CAT_ARTISTS);

	// An album comes named by its value (name and key, see library.h).
	char shown[256];
	library_album_title(hit->name, shown, sizeof(shown));
	metrolist_name(row->title, shown, row_width - (current_cat == CAT_ARTISTS ? 0 : SEARCH_THUMB + METROLIST_GAP), 2);

	// Who it is by, under the title: a track's artist, an album's artist.
	if (current_cat != CAT_ARTISTS && hit->artist[0]) {
		lv_label_set_text(row->subtitle, hit->artist);
		lv_obj_set_hidden(row->subtitle, false);
	} else {
		lv_obj_set_hidden(row->subtitle, true);
	}

	lv_obj_set_y(row->button, count_height() + index * SEARCH_PITCH);
	lv_obj_set_hidden(row->button, false);
}

static void row_unbind(row_t *row) {
	row_drop_art(row);
	row->index = -1;
	row->name[0] = '\0';
	row->path[0] = '\0';
	lv_obj_set_hidden(row->button, true);
}

// Binds the pool to the hits under the scroll position. A row keeps the hit
// it shows for as long as that hit stays in the window, so scrolling by one
// row rebinds one row and not the pool.
static void window_update(void) {
	library_index_t *ix = cat_ix[current_cat];
	int count = cat_count[current_cat];
	if (!ix || count <= 0) {
		for (int i = 0; i < SEARCH_POOL; i++) {
			row_unbind(&rows[i]);
		}
		return;
	}

	int first = ((int)lv_obj_get_scroll_y(results) - count_height()) / SEARCH_PITCH - 1;
	if (first > count - SEARCH_POOL) {
		first = count - SEARCH_POOL;
	}
	if (first < 0) {
		first = 0;
	}
	int last = first + SEARCH_POOL; // exclusive
	if (last > count) {
		last = count;
	}

	bool wanted = false;
	for (int index = first; index < last; index++) {
		if (rows[index % SEARCH_POOL].index != index) {
			wanted = true;
		}
	}
	if (wanted) {
		static hit_t hits[SEARCH_POOL];
		window_ctx_t ctx = {hits, 0};
		library_index_window(ix, first, last - first, window_cb, &ctx);
		if (ctx.count < last - first) {
			// The handle is from before a rescan or a card change: the hits
			// are asked for again, and this list comes back where it was.
			if (library_index_stale(ix)) {
				run_search(searched, true);
			}
			return;
		}
		for (int index = first; index < last; index++) {
			row_t *row = &rows[index % SEARCH_POOL];
			if (row->index != index) {
				row_bind(row, index, &hits[index - first]);
			}
		}
	}
	for (int i = 0; i < SEARCH_POOL; i++) {
		if (rows[i].index >= 0 && (rows[i].index < first || rows[i].index >= last)) {
			row_unbind(&rows[i]);
		}
	}
	if (thumb_timer) {
		lv_timer_resume(thumb_timer);
	}
}

static void scroll_cb(lv_event_t *e) {
	(void)e;
	window_update();
}

static void row_clicked_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	row_t *row = lv_event_get_user_data(e);
	if (!row || row->index < 0) {
		return;
	}

	switch (current_cat) {
	case CAT_TRACKS: {
		// The queue is the whole list of hits, so next and previous walk the
		// search the way they walk any library list.
		library_index_t *ix = cat_ix[CAT_TRACKS];
		if (ix && library_index_stale(ix)) {
			run_search(searched, true);
			return;
		}
		if (ix && device_state_play_index(library_index_clone(ix), row->index)) {
			player_refresh_now_playing();
		} else if (row->path[0]) {
			player_play_file(row->path);
		}
		switch_screen(player_screen);
		break;
	}
	case CAT_ALBUMS:
		if (row->name[0]) {
			medialist_open_album(row->name, row->name, row->has_image ? &row->image : NULL);
		}
		break;
	default:
		medialist_open_artist(row->name);
		break;
	}
}

static void row_create(row_t *row) {
	row->index = -1;
	row->button = metrolist_row(body, SEARCH_ROW_H, row_clicked_cb, row);
	lv_obj_set_ext_click_area(row->button, (SEARCH_PITCH - SEARCH_ROW_H) / 2);
	lv_obj_add_event_cb(row->button, track_long_pressed_cb, LV_EVENT_LONG_PRESSED, row);

	row->icon = lv_image_create(row->button);
	lv_obj_add_style(row->icon, &theme_style_icon, 0);
	lv_obj_set_size(row->icon, SEARCH_THUMB, SEARCH_THUMB);
	lv_image_set_inner_align(row->icon, LV_IMAGE_ALIGN_CENTER);
	metrolist_row_text(row->button, &row->title, &row->subtitle);
}

// ---------------------------------------------------------------------------
// The categories
// ---------------------------------------------------------------------------

// The number of hits, or that there are none.
static void count_show(void) {
	static const char *const ONE[CAT_COUNT] = {"playlist_track_2", "%d album", "%d artist"};
	static const char *const MANY[CAT_COUNT] = {"playlist_tracks", "%d albums", "%d artists"};
	int count = cat_count[current_cat];
	lv_label_set_text_fmt(count_label, tr((count == 1 ? ONE : MANY)[current_cat]), count);
	lv_obj_set_hidden(count_label, count == 0);
	lv_label_set_text(empty_label, tr("no_results"));
	lv_obj_set_hidden(empty_label, count > 0);
}

// Over the keyboard there is room for two rows, once the line with their number
// has gone up; it comes back with the room.
static void settle_count(void) {
	if (lv_obj_get_scroll_y(results) <= count_height()) {
		lv_obj_scroll_to_y(results, keyboard_is_visible(keyboard) ? count_height() : 0, LV_ANIM_OFF);
	}
}

// Puts one category's hits on screen, at the place that list was left.
static void show_category(category_t cat, bool slide) {
	current_cat = cat;
	pivothead_light(&head, CAT_LABEL, cat, slide);
	for (int i = 0; i < SEARCH_POOL; i++) {
		row_unbind(&rows[i]);
	}
	count_show();
	int count = cat_count[cat];
	metrolist_set_height(results, body, count > 0 ? count_height() + count * SEARCH_PITCH : 0);
	lv_obj_scroll_to_y(results, cat_scroll[cat], LV_ANIM_OFF);
	settle_count();
	window_update();
}

static bool turn(int step, bool now) {
	int to = (int)current_cat + step;
	bool there = lv_screen_active() == search_screen && searched[0] && to >= 0 && to < CAT_COUNT;
	if (there && now) {
		cat_scroll[current_cat] = (int)lv_obj_get_scroll_y(results);
		show_category((category_t)to, true);
		pivothead_slide(results, (step > 0 ? 1 : -1) * lv_obj_get_width(results) / 3);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	int cat = (int)(intptr_t)lv_event_get_user_data(e);
	if (!metrolist_dragged() && cat != (int)current_cat) {
		turn(cat - (int)current_cat, true);
	}
}

// The words and the list, which are there once something has been searched for.
static void results_set_hidden(bool hidden) {
	lv_obj_set_hidden(head.strip, hidden);
	lv_obj_set_hidden(results, hidden);
}

// ---------------------------------------------------------------------------
// Running the query
// ---------------------------------------------------------------------------

// Puts the hits away: no words, no rows, no handles.
static void results_clear(void) {
	for (int i = 0; i < SEARCH_POOL; i++) {
		row_unbind(&rows[i]);
	}
	for (int i = 0; i < CAT_COUNT; i++) {
		library_index_close(cat_ix[i]);
		cat_ix[i] = NULL;
		cat_count[i] = 0;
		cat_scroll[i] = 0;
	}
	searched[0] = '\0';
	metrolist_set_height(results, body, 0); // or "searching" is up where the old rows were
	results_set_hidden(true);
}

// Asks the library for all three lists. `keep_place` is for the same query
// asked again because the library changed under it: the category and the
// scroll positions stay where they were.
static void run_search(const char *query, bool keep_place) {
	char wanted[sizeof(searched)];
	snprintf(wanted, sizeof(wanted), "%s", query ? query : "");
	int scroll[CAT_COUNT];
	memcpy(scroll, cat_scroll, sizeof(scroll));

	results_clear();
	if (!wanted[0]) {
		return;
	}
	if (!library_is_open()) {
		gui_notify_no_card();
		return;
	}

	snprintf(searched, sizeof(searched), "%s", wanted);
	for (int i = 0; i < CAT_COUNT; i++) {
		cat_ix[i] = library_index_open(CAT_KIND[i], LIBRARY_FILTER_SEARCH, wanted, LIBRARY_ORDER_DEFAULT, false);
		cat_count[i] = library_index_count(cat_ix[i]);
		if (keep_place) {
			cat_scroll[i] = scroll[i];
		}
	}

	// The category last looked at, while it has hits; else the first that has.
	category_t cat = current_cat;
	for (int i = 0; i < CAT_COUNT && !keep_place && cat_count[cat] == 0; i++) {
		if (cat_count[i] > 0) {
			cat = (category_t)i;
		}
	}
	results_set_hidden(false);
	show_category(cat, false);
}

// Shows the clear button only when there is something to clear.
static void refresh_clear_button(void) {
	if (!clear_btn) {
		return;
	}
	const char *text = lv_textarea_get_text(field);
	if (text && text[0]) {
		lv_obj_set_hidden(clear_btn, false);
	} else {
		lv_obj_set_hidden(clear_btn, true);
	}
}

static void clear_clicked_cb(lv_event_t *e) {
	(void)e;
	lv_textarea_set_text(field, "");
	results_clear();
	refresh_clear_button();
	search_keyboard_show(true); // ready for the next query
}

// The results answer the query they were run with: once the text says
// something else, they go, and the next press of the search key brings the new
// ones.
static void field_changed_cb(lv_event_t *e) {
	(void)e;
	refresh_clear_button();
	const char *text = lv_textarea_get_text(field);
	if (searched[0] && strcmp(text ? text : "", searched) != 0) {
		results_clear();
	}
}

// The accent key on the keyboard: run the query and hand the page to the
// results. The library is asked right here, which can take a moment on a large
// one, so the page says what it is doing first.
static void kb_search_cb(lv_event_t *e) {
	(void)e;
	const char *text = lv_textarea_get_text(field);
	results_clear();
	search_keyboard_show(false); // the results get the whole page
	if (text[0] && library_is_open()) {
		pivothead_light(&head, CAT_LABEL, current_cat, false);
		lv_obj_set_hidden(count_label, true);
		lv_label_set_text(empty_label, tr("searching"));
		lv_obj_set_hidden(empty_label, false);
		results_set_hidden(false);
		lv_refr_now(NULL);
	}
	run_search(text, false);
}

// The results area stops exactly where the keyboard starts, and grows into the
// freed space when the keyboard goes away. Full height with a keyboard's worth
// of bottom padding instead would let the list scroll far past its last row and
// slide the hits under the keys.
static void search_keyboard_show(bool visible) {
	keyboard_set_visible(keyboard, visible);
	lv_obj_set_height(results, results_height - (visible ? SEARCH_KEYBOARD_H : 0));
	lv_obj_update_layout(results);
	settle_count();
	window_update();
}

static void field_clicked_cb(lv_event_t *e) {
	(void)e;
	search_keyboard_show(true);
}

static void screen_loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "search_2"); // in the language of now
	if (art_drop_timer) {
		lv_timer_pause(art_drop_timer); // back before the wait ran out
	}

	// Back from a hit the results are still there to pick another; a page with
	// nothing on it is a page to type in.
	if (!searched[0]) {
		search_keyboard_show(true);
		return;
	}
	for (int i = 0; i < CAT_COUNT; i++) {
		if (cat_ix[i] && library_index_stale(cat_ix[i])) {
			cat_scroll[current_cat] = (int)lv_obj_get_scroll_y(results);
			run_search(searched, true);
			return;
		}
	}
	pivothead_light(&head, CAT_LABEL, current_cat, false);
	count_show();
	window_update();
	thumbs_update(); // whatever was dropped is asked for again
}

static void screen_unloaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_slide(results, 0);
	if (art_drop_timer) {
		lv_timer_reset(art_drop_timer);
		lv_timer_resume(art_drop_timer);
	}
}

// ---------------------------------------------------------------------------

void search_open(void) { switch_screen(search_screen); }

void search_init(gui_config_t *cfg) {
	search_screen = lv_obj_create(NULL);
	lv_obj_set_scrollable(search_screen, false); // or a page swiped right takes its heading along
	lv_obj_add_style(search_screen, &theme_style_screen, 0);
	pivothead_build(&head, search_screen, cfg, NULL, cfg->screen_width - cfg->padding);
	pivothead_set_heading(&head, "search_2");
	player_sheet_attach_drag(head.heading, true);
	lv_obj_set_style_translate_y(head.strip, SEARCH_WORDS_DOWN, 0); // the field stands between them
	for (int i = 0; i < CAT_COUNT; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
	}

	int results_top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT + SEARCH_WORDS_DOWN;
	results_height = cfg->screen_height - results_top;
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;

	field = lv_textarea_create(search_screen);
	lv_textarea_set_one_line(field, true);
	lv_textarea_set_placeholder_text(field, tr("search"));
	lv_obj_set_size(field, row_width, SEARCH_FIELD_H);
	lv_obj_set_scrollbar_mode(field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_pos(field, SETTINGSROW_LEFT, SEARCH_FIELD_TOP);
	lv_obj_set_style_radius(field, 0, 0);
	keyboard_style_caret(field);
	lv_obj_set_style_pad_ver(field, 8, 0); // lower than the other fields, for the same line of text
	lv_obj_set_style_pad_right(field, 56, 0); // so a long query never runs underneath the x
	lv_obj_add_event_cb(field, field_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
	lv_obj_add_event_cb(field, field_clicked_cb, LV_EVENT_CLICKED, NULL);

	// The clear button, over the field's right edge: wipes the query and the
	// results in one tap. Hidden while the field is empty.
	clear_btn = lv_btn_create(search_screen);
	lv_obj_remove_style_all(clear_btn);
	lv_obj_set_size(clear_btn, SEARCH_FIELD_H, SEARCH_FIELD_H);
	lv_obj_set_pos(clear_btn, SETTINGSROW_LEFT + row_width - SEARCH_FIELD_H, SEARCH_FIELD_TOP);
	lv_obj_set_hidden(clear_btn, true);
	lv_obj_add_event_cb(clear_btn, clear_clicked_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *clear_icon = lv_image_create(clear_btn);
	lv_image_set_src(clear_icon, &icon_clear);
	lv_obj_set_style_image_recolor(clear_icon, lv_color_black(), 0);
	lv_obj_set_style_image_recolor_opa(clear_icon, LV_OPA_COVER, 0);
	lv_obj_center(clear_icon);

	// The rows are placed by hand on a body as tall as the whole list: the scroll
	// bar and the fling then cover every hit while only the pool exists.
	results = metrolist_create(search_screen, cfg, results_top, turn, scroll_cb, &body, &empty_label);
	for (int i = 0; i < SEARCH_POOL; i++) {
		row_create(&rows[i]);
	}
	count_label = lv_label_create(body);
	lv_obj_add_style(count_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(count_label, fonts_metro(false), 0);
	lv_obj_set_y(count_label, 2);
	results_set_hidden(true);

	keyboard = keyboard_create(search_screen, cfg->screen_width, SEARCH_KEYBOARD_H, field, &icon_search, NULL, kb_search_cb,
							   NULL);
	search_keyboard_show(true);

	thumb_timer = lv_timer_create(thumb_timer_cb, SEARCH_THUMB_POLL_MS, NULL);
	lv_timer_pause(thumb_timer);
	art_drop_timer = lv_timer_create(art_drop_cb, ART_DROP_DELAY_MS, NULL);
	lv_timer_pause(art_drop_timer);

	lv_obj_add_event_cb(search_screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(search_screen, screen_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
	switcher_attach_back_gesture(search_screen);
	player_sheet_attach_drag(search_screen, true);
}
