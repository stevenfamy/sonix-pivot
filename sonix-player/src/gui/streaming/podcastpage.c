#include "podcastpage.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <malloc.h>
#include <unistd.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/dialog.h"
#include "src/system/playback/sleeptimer.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/pagetimer.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/toast.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/streaming/podcastcard.h"
#include "src/gui/streaming/podcastopml.h"
#include "src/gui/streaming/streamart.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/spinner.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/decode/growfile.h"
#include "src/system/playback/device_state.h"
#include "src/system/core/lang.h"
#include "src/system/playback/playlist.h"
#include "src/system/streaming/podcast.h"
#include "src/system/streaming/podcastcache.h"
#include "src/system/streaming/podcastdl.h"
#include "src/system/streaming/podcaststate.h"
#include "src/system/streaming/podcastsubs.h"
#include "src/system/streaming/streamturn.h"
#include "src/system/device/power.h"
#include "src/system/device/system.h"
#include "src/system/core/utils.h"
#include "src/system/net/wifi.h"
#include "src/system/net/wifitransfer.h"

// ---------------------------------------------------------------------------
// Podcasts, up front.
//
// The ground rule: everything that talks to the network BLOCKS, so it cannot
// run on the GUI thread: one worker, one slot for the job to do, and results handed back
// with gui_post().
//
// Three things shape this page, and every odd choice follows from them:
//
//   * there is no sign-in. Podcast Index is an open catalogue: search and read,
//     that is all. No login page, no token to renew, and "my podcasts" is a
//     list kept on the card (podcastsubs.h) rather than something living on the
//     service;
//   * nothing is fetched ahead. An episode is sixty megabytes and runs an
//     hour: fetching ahead would fill the card with material
//     that may never be heard. What is needed is fetched when it is needed;
//   * episodes come in reverse order. The catalogue lists newest first, which
//     is the order to see them in but not the order to hear them in, so the
//     queue built from a tap holds the chosen episode and the ones AFTER it in
//     the list, that is, going back in time.
// ---------------------------------------------------------------------------

#define PODCAST_LIMIT PODCAST_PAGE_LIMIT
// How many entries are held at most. The catalogue has no offset, so "another
// page" here means asking for the same list with a higher limit.
//
// A podcast's episodes go up to the catalogue's own maximum per request, 1000.
// Search results and the chart stop at four pages, like the radio stations.
// The arrays are static; their pages only take memory once entries are written
// into them.
#define PODCAST_MAX_HELD PODCASTPAGE_FEED_MAX
#define PODCAST_FEEDS_MAX (4 * PODCAST_LIMIT)

// Episodes are asked for in steps of this many: the first step when a podcast
// is opened, another each time the scroll nears the bottom. Each step repeats
// the whole request with the higher limit.
#define PODCAST_EPISODES_STEP PODCASTPAGE_FEED_STEP

// The longest queue a tapped episode builds: it and the ones after it in the
// list. Each queued episode that is not on the card yet gets its sidecar
// written at the tap.
#define PODCAST_QUEUE_MAX (4 * PODCAST_LIMIT)

lv_obj_t *podcast_screen;
static lv_obj_t *search_screen;
static lv_obj_t *found_screen;	  // what a search found
static lv_obj_t *settings_screen; // the settings alone, for the control centre

static lv_obj_t *busy_layer;

// The words of the page.
enum { WORD_CONTINUE, WORD_FOLLOWED, WORD_CARD, WORD_TRENDING, WORD_SETTINGS, WORDS };
static const char *const WORD_TAGS[WORDS] = {"podcast_continue", "podcast_pill_followed", "podcast_pill_card",
											 "podcast_pill_trending", "settings"};
static int lit = WORD_FOLLOWED;

static gui_config_t *g_cfg;
static int page_top; // where the lists start, under the words
static int row_width;

static bool online; // when the page last looked
static bool network_up(void);

static bool turn(int step, bool now);
static void show_word(int word, bool slide);

// ---------------------------------------------------------------------------
// the worker
// ---------------------------------------------------------------------------

typedef enum {
	JOB_NONE = 0,
	JOB_SEARCH,	  // search podcasts by name
	JOB_TRENDING, // the current chart
	JOB_FEED,	  // one podcast's episodes, for its page (podcastcard.c)
	JOB_PLAY,	  // download an episode and start it
	JOB_RESUME,	  // an episode of the catalogue left halfway: its podcast's list, then play it
} job_kind_t;

typedef struct {
	job_kind_t kind;
	char text[160];	 // the query
	long long id;	 // the podcast's or the episode's id (64 bit: see podcast.h)
	int index;		 // for JOB_PLAY: which row was tapped; otherwise the request's number
	long long feed;	 // for JOB_RESUME: the episode's podcast; for JOB_FEED: whether to ask its record too
	int want;		 // how many entries in all
} job_t;

static pthread_mutex_t job_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t job_ready = PTHREAD_COND_INITIALIZER;
static pthread_cond_t result_taken = PTHREAD_COND_INITIALIZER;
static job_t pending;
static bool have_pending;
static bool worker_started;

// The answer to the last search or chart, written by the worker, which the GUI
// copies into the list it is for.
static podcast_feed_t answer_feeds[PODCAST_FEEDS_MAX];
static int answer_count; // -1 on failure
static int answer_want;	 // how many entries were asked for
static int answer_raw;	 // how many the catalogue SENT, before the discards: this
						 // is what says whether the answer was full
static unsigned answer_number;
static char answer_error[256];

static char play_error[256]; // of the last attempt to play

// The open podcast's episodes, for its page.
static podcast_episode_t result_episodes[PODCAST_MAX_HELD];

// The worker waits for the GUI to have taken the result before picking up the
// next job: without that, a second job could rewrite the arrays while the first
// was still being drawn.
static bool result_pending;

static void *worker_main(void *arg);
static void prefetch_urgent(const char *wanted_path);
static void backfill_start(void);

// The podcasts of the catalogue: the chart, which is kept once it has come, and
// what the last search found. One request at a time, whose number says whether
// an answer is still the one wanted: words change faster than the network
// answers.
typedef struct {
	podcast_feed_t feeds[PODCAST_FEEDS_MAX];
	int count;
	int want; // the limit the list was asked with
	bool loaded;
	bool more; // the answer was full: there may be more
	char error[256];
} catalogue_t;

static catalogue_t trending;
static catalogue_t found;
static char found_text[160];
static catalogue_t *asked_for; // NULL when nothing is on its way
static unsigned asked_number;

static void submit(const job_t *job) {
	pthread_mutex_lock(&job_lock);
	// One job waits at a time: a podcast's page whose list is pushed out by
	// another job is told, so that it asks again rather than wait for nothing.
	bool dropped = have_pending && pending.kind == JOB_FEED && job->kind != JOB_FEED;
	unsigned dropped_ticket = (unsigned)pending.index;
	bool list_dropped = have_pending && (pending.kind == JOB_SEARCH || pending.kind == JOB_TRENDING);
	pending = *job;
	have_pending = true;
	pthread_cond_signal(&job_ready);
	pthread_mutex_unlock(&job_lock);
	if (list_dropped) {
		asked_for = NULL; // the page asks again
	}
	if (dropped) {
		podcastcard_feed_loaded(dropped_ticket, -1, NULL, NULL);
	}
}

static void job_result_taken(void) {
	pthread_mutex_lock(&job_lock);
	result_pending = false;
	pthread_cond_broadcast(&result_taken);
	pthread_mutex_unlock(&job_lock);
}

// ---------------------------------------------------------------------------
// the waiting veil
// ---------------------------------------------------------------------------

// Over the wait before an episode starts, until playback has really begun.
static void busy_show(void) {
	if (busy_layer) {
		lv_obj_set_hidden(busy_layer, false);
		lv_obj_move_foreground(busy_layer);
	}
}

static void busy_hide(void) {
	if (busy_layer) {
		lv_obj_set_hidden(busy_layer, true);
	}
}

static void build_busy_layer(void) {
	busy_layer = lv_obj_create(lv_layer_sys());
	lv_obj_set_size(busy_layer, lv_pct(100), lv_pct(100));
	lv_obj_set_pos(busy_layer, 0, 0);
	lv_obj_set_style_bg_color(busy_layer, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(busy_layer, LV_OPA_50, 0);
	lv_obj_set_style_border_width(busy_layer, 0, 0);
	lv_obj_set_style_radius(busy_layer, 0, 0);
	lv_obj_set_scrollable(busy_layer, false);
	lv_obj_set_hidden(busy_layer, true);
	lv_obj_set_flex_flow(busy_layer, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(busy_layer, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	lv_obj_t *spin = spinner_create(busy_layer, &icon_loader_big);
	lv_obj_set_style_image_recolor(spin, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(spin, LV_OPA_COVER, 0);

	// Under the spinner, because a spinner alone over a list that is still
	// there reads as "the page is stuck" rather than "your episode is coming".
	lv_obj_t *busy_label = lv_label_create(busy_layer);
	lv_label_set_text(busy_label, tr("loading"));
	lv_obj_set_style_text_color(busy_label, lv_color_white(), 0);
	lv_obj_set_style_text_font(busy_label, &font_ui_22, 0);
	lv_obj_set_style_margin_top(busy_label, 16, 0);
}

// ---------------------------------------------------------------------------
// the row covers
//
// The loader has twelve slots and there can be sixty rows: they go to the rows
// that are VISIBLE and change hands as the list scrolls (see streamart.h).
// ---------------------------------------------------------------------------

#define ROW_THUMB 72

// Which podcasts the rows are drawn from.
typedef enum { LIST_FOLLOWED, LIST_CARD, LIST_TRENDING, LIST_SEARCH } list_t;

static lv_obj_t *podcast_list; // on the page, or on found_screen
static lv_obj_t *list_message;
static list_t list_kind;
static const podcast_feed_t *feeds; // the podcasts drawn; NULL for the card's
static int list_count;

// The rows, of which there are twelve however long the list is.
//
// Scrolling a container costs time proportional to how many children it has,
// whether or not they are on screen, so a widget tree per entry -- up to two
// hundred and forty of them, some fifteen hundred LVGL objects -- makes the
// list crawl.
//
// So the widgets are a pool that slides over the data, exactly as the file
// browser and the track list do. Twelve for the six that fit, and the arithmetic
// that makes it work is uniform pitch: row `n` sits at `n * ROW_PITCH`, the
// first one to bind is `scroll / ROW_PITCH`, and the scrollable height is
// `count * ROW_PITCH` on an otherwise empty body object.
//
// Everything ABOUT an entry -- its cover, whether that cover failed, which row
// lent it -- stays indexed by the entry, not by the widget. The widget is only
// what draws it this second.
#define ROW_HEIGHT 100
#define ROW_GAP 8
#define ROW_PITCH (ROW_HEIGHT + ROW_GAP)
#define ROW_POOL 12

typedef struct {
	lv_obj_t *button;
	lv_obj_t *thumb;
	lv_obj_t *title;
	lv_obj_t *detail;
	lv_obj_t *menu_btn;
	// The entry drawn on it: -1 for a row with nothing to show, and -2 for one
	// that must be redrawn even though its number has not changed -- the list
	// reloaded underneath it to the same length.
	int index;
} row_t;

static row_t rows[ROW_POOL];

// The podcasts on the card, when that is the list on screen.
static podcastcard_show_t card_shows[PODCASTCARD_MAX_SHOWS];

static podcast_feed_t followed[PODCASTSUBS_MAX];

// How many episodes the card holds for each followed podcast, for the line
// under its name.
static int followed_on_card[PODCASTSUBS_MAX];

// The object the rows are positioned inside. It holds no layout of its own: its
// only job is to be as tall as the whole list so the container has something to
// scroll.
static lv_obj_t *list_body;

// Where each entry's cover comes from: its address, or on the card the file it
// is read from.
static char row_cover_url[PODCAST_FEEDS_MAX][STREAMART_URL_MAX];
static cover_image_t row_images[PODCAST_FEEDS_MAX];
static bool row_has_image[PODCAST_FEEDS_MAX];

// Which row the picture on this one belongs to, or -1 for a row showing the
// microphone. A row that owns its picture points at itself.
//
// Every episode of a podcast carries the same artwork and the catalogue repeats
// that one address on all of them, so asked row by row it would be hundreds of
// downloads and JPEG decodes of identical pictures on a single core. The first
// row to get a picture lends it to every other row asking for the same address.
//
// The rule is the address, not the kind of list: a show that does give its
// episodes their own artwork still gets it, and a search result listing the same
// podcast twice fetches its cover once.
static int row_image_source[PODCAST_FEEDS_MAX];

// This row has already asked for its cover and did not get one: dead address,
// image that will not decode, host that never answers. Without this memory the
// reload pass -- which restarts at every slot that frees up -- would ask again,
// and again, forever: one broken row would keep the loader busy and the good
// covers would never arrive.
static bool row_art_failed[PODCAST_FEEDS_MAX];

// The token that says "these slots are mine": only its address counts, never
// its value.
static const char podcast_art_owner;

// The last of the loader's slots is the cover at the head of a podcast's page
// (podcastcard.c); the rows share the others.
#define ROW_ART_SLOTS (STREAMART_SLOTS - 1)
#define HERO_ART_SLOT (STREAMART_SLOTS - 1)

static int slot_owner[ROW_ART_SLOTS];
static lv_timer_t *art_timer;

// The podcasts on the card bring their covers from the card, through the
// cover loader: pooled row i asks with slot PODCASTCARD_SLOT_ROWS + i, and this
// is the entry it asked for, or -1.
static int card_slot_entry[ROW_POOL];

static bool listen_art_pending(void);

static bool art_any_pending(void) {
	for (int i = 0; i < ROW_ART_SLOTS; i++) {
		if (slot_owner[i] >= 0) {
			return true;
		}
	}
	for (int i = 0; i < ROW_POOL; i++) {
		if (card_slot_entry[i] >= 0) {
			return true;
		}
	}
	return listen_art_pending();
}

static void card_art_release(int pool) {
	if (card_slot_entry[pool] >= 0) {
		coverloader_release(PODCASTCARD_SLOT_ROWS + pool);
		card_slot_entry[pool] = -1;
	}
}

static void art_wake(void) {
	if (art_timer) {
		lv_timer_resume(art_timer);
	}
}

static void art_release_slot(int slot) {
	if (slot < 0 || slot >= ROW_ART_SLOTS) {
		return;
	}
	streamart_release(&podcast_art_owner, slot);
	slot_owner[slot] = -1;
}

static void art_request_visible(void);
static void listen_art_poll(void);

// The pooled widget drawing this entry right now, or NULL when the entry is off
// screen. Twelve comparisons, which is cheaper than keeping a map up to date.
static lv_obj_t *thumb_showing(int index) {
	for (int i = 0; i < ROW_POOL; i++) {
		if (rows[i].index == index) {
			return rows[i].thumb;
		}
	}
	return NULL;
}

// Puts the picture, or the microphone when there is none, on one pooled widget.
static void paint_thumb(lv_obj_t *thumb, int index) {
	if (!thumb) {
		return;
	}
	if (index >= 0 && row_has_image[index]) {
		lv_obj_remove_style(thumb, &theme_style_icon, 0);
		lv_obj_set_style_image_recolor_opa(thumb, LV_OPA_TRANSP, 0);
		lv_image_set_src(thumb, &row_images[row_image_source[index]].dsc);
		return;
	}
	// The microphone, not the musical note: a podcast row without a cover is
	// not a track. The icon is the one supplied by the user (podcast-list.svg).
	lv_image_set_src(thumb, &icon_podcast_list);
	lv_obj_add_style(thumb, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(thumb, LV_OPA_COVER, 0);
}

// Records that the picture belonging to `owner` is the one for `row`, and draws
// it if that row is on screen. The two are the same row when it has just come
// out of the decoder.
static void show_cover(int row, int owner) {
	if (row != owner) {
		// It may already have asked for a copy of its own; that copy is now
		// pointless and the slot is worth more to a row that has nothing.
		for (int slot = 0; slot < ROW_ART_SLOTS; slot++) {
			if (slot_owner[slot] == row) {
				art_release_slot(slot);
			}
		}
	}
	row_has_image[row] = true;
	row_image_source[row] = owner;
	paint_thumb(thumb_showing(row), row);
}

// The row that owns a picture, or -1 when nobody has this address yet.
static int cover_owner_for(const char *url) {
	if (!url[0]) {
		return -1;
	}
	for (int row = 0; row < PODCAST_FEEDS_MAX; row++) {
		if (row_has_image[row] && row_image_source[row] == row && strcmp(row_cover_url[row], url) == 0) {
			return row;
		}
	}
	return -1;
}

// A picture has just arrived: every row waiting for the same address gets it
// now, including the ones off screen, because the cost of handing over a
// pointer is nothing and it stops them from ever asking.
static void lend_cover(int owner) {
	for (int row = 0; row < PODCAST_FEEDS_MAX; row++) {
		if (row == owner || row >= list_count || row_has_image[row]) {
			continue;
		}
		if (strcmp(row_cover_url[row], row_cover_url[owner]) == 0) {
			show_cover(row, owner);
		}
	}
}

// And the same for a failure: an address that would not download will not
// download for the other rows either, and without this the one broken cover of
// a podcast is retried once per episode.
static void fail_cover(int owner) {
	row_art_failed[owner] = true;
	for (int row = 0; row < PODCAST_FEEDS_MAX; row++) {
		if (row != owner && !row_has_image[row] && row_cover_url[row][0] &&
			strcmp(row_cover_url[row], row_cover_url[owner]) == 0) {
			row_art_failed[row] = true;
		}
	}
}

static void art_poll_cb(lv_timer_t *timer) {
	bool freed = false;
	if (!art_any_pending()) {
		lv_timer_pause(timer); // nothing in flight: art_wake() starts it again
		return;
	}

	for (int slot = 0; slot < ROW_ART_SLOTS; slot++) {
		int row = slot_owner[slot];
		if (row < 0 || row >= PODCAST_FEEDS_MAX) {
			continue;
		}
		cover_image_t image;
		bool finished = false;
		if (!streamart_take(&podcast_art_owner, slot, &image, &finished)) {
			if (finished) {
				// Failed: this address is never requested again.
				fail_cover(row);
				freed = true;
				slot_owner[slot] = -1;
			}
			continue;
		}

		cover_free(&row_images[row]);
		row_images[row] = image;
		show_cover(row, row);
		lend_cover(row);

		slot_owner[slot] = -1;
		freed = true;
	}

	// The covers of the podcasts on the card.
	for (int i = 0; i < ROW_POOL; i++) {
		int row = card_slot_entry[i];
		if (row < 0) {
			continue;
		}
		cover_image_t image;
		bool finished = false;
		bool got = coverloader_take(PODCASTCARD_SLOT_ROWS + i, &image, &finished);
		if (!got && !finished) {
			continue;
		}
		card_slot_entry[i] = -1;
		freed = true;
		if (!got) {
			if (row < PODCAST_FEEDS_MAX) {
				row_art_failed[row] = true;
			}
			continue;
		}
		if (list_kind != LIST_CARD || row >= list_count || row_has_image[row]) {
			cover_free(&image);
			continue;
		}
		cover_free(&row_images[row]);
		row_images[row] = image;
		row_has_image[row] = true;
		row_image_source[row] = row;
		paint_thumb(thumb_showing(row), row);
	}

	listen_art_poll();

	// A slot that frees up goes straight back out to someone.
	//
	// There are more rows than slots, so art_request_visible() hands out what
	// it can and returns; without this pass the rest would only be asked for
	// again on the next scroll, and never at all if the last scroll happened
	// while every slot was busy.
	if (freed) {
		art_request_visible();
	}

}

// The covers wanted right now, which is the same set as the rows that exist:
// the pool IS the visible band, so there is nothing left to test for
// visibility.
static void card_art_request_visible(void) {
	for (int i = 0; i < ROW_POOL; i++) {
		int row = rows[i].index;
		if (row < 0 || row >= list_count || row_has_image[row] || row_art_failed[row] || card_slot_entry[i] == row) {
			continue;
		}
		card_art_release(i);
		const char *first = card_shows[row].first;
		if (!first[0]) {
			row_art_failed[row] = true;
			continue;
		}
		// A thumbnail made before costs a small read; only a podcast seen for
		// the first time waits for the decoder.
		cover_image_t image;
		if (cover_thumb_cached(first, ROW_THUMB, &image)) {
			cover_free(&row_images[row]);
			row_images[row] = image;
			row_has_image[row] = true;
			row_image_source[row] = row;
			paint_thumb(rows[i].thumb, row);
			continue;
		}
		coverloader_request(PODCASTCARD_SLOT_ROWS + i, first, ROW_THUMB);
		card_slot_entry[i] = row;
		art_wake();
	}
}

static void art_request_visible(void) {
	if (list_kind == LIST_CARD) {
		card_art_request_visible();
		return;
	}
	for (int i = 0; i < ROW_POOL; i++) {
		int row = rows[i].index;
		if (row < 0 || row >= list_count || row_has_image[row] || row_art_failed[row] || !row_cover_url[row][0]) {
			continue;
		}

		// Already downloaded for another row of the same podcast: hand it over
		// rather than spend a slot, a download and a decode on a copy of it.
		int owner = cover_owner_for(row_cover_url[row]);
		if (owner >= 0) {
			show_cover(row, owner);
			continue;
		}

		bool queued = false;
		for (int slot = 0; slot < ROW_ART_SLOTS && !queued; slot++) {
			queued = slot_owner[slot] == row;
		}
		if (queued) {
			continue;
		}

		int free_slot = -1;
		for (int slot = 0; slot < ROW_ART_SLOTS && free_slot < 0; slot++) {
			if (slot_owner[slot] < 0) {
				free_slot = slot;
			}
		}
		if (free_slot < 0) {
			return;
		}

		slot_owner[free_slot] = row;
		art_wake();
		streamart_request(&podcast_art_owner, free_slot, row_cover_url[row], ROW_THUMB);
	}
}

static void maybe_load_more(void);
static void row_detail(int index, char *out, size_t size);

// Puts entry `index` on one pooled widget, or hides it when there is no entry.
// Nothing is created here: the widgets were built once and only ever change
// what they say and where they sit.
static void row_bind(row_t *row, int index) {
	if (row->index == index) {
		return;
	}

	// The slot this widget's old entry was waiting on. Letting it run would
	// fill a cover nobody is looking at while a visible row waits for a slot --
	// and if it is an address some other row also wants, that row asks for it
	// itself.
	int leaving = row->index;
	if (leaving >= 0 && !row_has_image[leaving]) {
		for (int slot = 0; slot < ROW_ART_SLOTS; slot++) {
			if (slot_owner[slot] == leaving) {
				art_release_slot(slot);
			}
		}
	}
	int pool = (int)(row - rows);
	if (card_slot_entry[pool] >= 0 && card_slot_entry[pool] != index) {
		card_art_release(pool);
	}

	row->index = index;

	if (index < 0 || index >= list_count) {
		lv_obj_set_hidden(row->button, true);
		return;
	}

	lv_obj_set_hidden(row->button, false);
	lv_obj_set_y(row->button, index * ROW_PITCH);

	// The three dots are where a podcast of the catalogue is followed, or no
	// longer; the ones on the card have none.
	bool menu = list_kind != LIST_CARD;
	metrolist_name(row->title, menu ? feeds[index].title : podcastcard_show_name(&card_shows[index]),
				   row_width - ROW_THUMB - METROLIST_GAP - (menu ? 52 + METROLIST_GAP : 0), 2);
	lv_obj_set_hidden(row->menu_btn, !menu);

	char detail[200];
	row_detail(index, detail, sizeof(detail));
	lv_label_set_text(row->detail, detail);
	lv_obj_set_hidden(row->detail, !detail[0]);

	paint_thumb(row->thumb, index);
}

// Slides the pool to wherever the list has been scrolled to.
static void window_update(void) {
	int scroll = lv_obj_get_scroll_y(podcast_list);

	// One row of overdraw above, so a row arriving from the top is already
	// drawn rather than appearing as the gap reaches it.
	int first = (scroll / ROW_PITCH) - 1;
	if (first + ROW_POOL > list_count) {
		first = list_count - ROW_POOL;
	}
	if (first < 0) {
		first = 0;
	}

	// The widget for entry n is always rows[n % ROW_POOL], which is what makes
	// a one-row slide rebind one widget instead of all twelve.
	for (int i = 0; i < ROW_POOL; i++) {
		int index = first + i;
		row_bind(&rows[index % ROW_POOL], index < list_count ? index : -1);
	}

	art_request_visible();
}

static void list_scrolled_cb(lv_event_t *e) {
	(void)e;
	window_update();
	maybe_load_more();
}

static void art_forget_rows(void) {
	for (int slot = 0; slot < ROW_ART_SLOTS; slot++) {
		art_release_slot(slot);
	}
	for (int i = 0; i < ROW_POOL; i++) {
		card_art_release(i);
	}
	// Nothing may still be pointing at the pixels about to go: the widgets stay
	// alive across a list change, so they are put back on the microphone first
	// and freed afterwards.
	for (int i = 0; i < ROW_POOL; i++) {
		if (rows[i].button) {
			lv_obj_set_hidden(rows[i].button, true);
			paint_thumb(rows[i].thumb, -1);
		}
		rows[i].index = -1;
	}
	for (int row = 0; row < PODCAST_FEEDS_MAX; row++) {
		row_cover_url[row][0] = '\0';
		row_has_image[row] = false;
		row_art_failed[row] = false;
		row_image_source[row] = -1;
		// Only an owner has pixels of its own; a row that borrowed one holds a
		// zeroed image, and freeing that is nothing.
		cover_free(&row_images[row]);
	}
}

// Gives the decoded thumbnails back without taking the list apart: the entries
// stay, so coming back to the page finds the list where it was left and only
// the pictures have to be fetched again.
//
// row_art_failed is deliberately NOT cleared: a cover that would not download
// still will not, and forgetting that would send the same failing requests
// again at every visit.
static void art_drop_pictures(void) {
	for (int slot = 0; slot < ROW_ART_SLOTS; slot++) {
		art_release_slot(slot);
	}
	for (int i = 0; i < ROW_POOL; i++) {
		card_art_release(i);
	}
	for (int row = 0; row < PODCAST_FEEDS_MAX; row++) {
		row_has_image[row] = false;
		row_image_source[row] = -1;
		cover_free(&row_images[row]);
	}
	// Back to the microphone, after the state says there is no picture and
	// before anything can draw the freed pixels.
	for (int i = 0; i < ROW_POOL; i++) {
		paint_thumb(rows[i].thumb, rows[i].index);
	}
}

// Two hundred and forty rows of 72x72 is 2.4 MB, held until the list is
// rebuilt, so the pictures are given back a while after the page is left. Not
// the moment it is left: tapping an episode goes to the player and coming
// straight back is the ordinary way to use this page, and freeing on the way out
// would re-read and re-decode a dozen pictures every time something is played.
#define ART_DROP_DELAY_MS 20000

static lv_timer_t *art_drop_timer;

static void art_drop_cb(lv_timer_t *timer) {
	lv_timer_pause(timer);
	if (lv_screen_active() == podcast_screen || lv_screen_active() == found_screen) {
		return;
	}
	art_drop_pictures();

	// And back to the kernel, not merely back to the arena. A thumbnail is
	// 10 kB, well under the 96 kB mmap threshold main.c sets, so the
	// thumbnails come out of the heap rather than out of their own mappings
	// and freeing them alone leaves the arena holding the space.
	malloc_trim(0);
}

static void list_loaded_cb(lv_event_t *e) {
	(void)e;
	trending.error[0] = found.error[0] = '\0'; // opened again, asked for again
	if (art_drop_timer) {
		lv_timer_pause(art_drop_timer); // back before the wait ran out
	}
	// Whatever was given back while the page was away is asked for again. Free
	// when nothing was dropped: every row still holding its picture is skipped.
	art_wake();
	window_update();
}

static void list_unloaded_cb(lv_event_t *e) {
	(void)e;
	if (art_drop_timer) {
		lv_timer_reset(art_drop_timer);
		lv_timer_resume(art_drop_timer);
	}
}

// ---------------------------------------------------------------------------
// the rows
// ---------------------------------------------------------------------------

static void row_clicked_cb(lv_event_t *e);
static void row_menu_cb(lv_event_t *e);

static lv_obj_t *row_thumb(lv_obj_t *button) {
	lv_obj_t *thumb = lv_image_create(button);
	lv_obj_set_size(thumb, ROW_THUMB, ROW_THUMB);
	lv_image_set_inner_align(thumb, LV_IMAGE_ALIGN_CENTER);
	return thumb;
}

// The twelve rows, built once.
static void build_list(void) {
	podcast_list = metrolist_create(podcast_screen, g_cfg, page_top, turn, list_scrolled_cb, &list_body, &list_message);
	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &rows[i];
		row->button = metrolist_row(list_body, ROW_HEIGHT, row_clicked_cb, row);
		row->thumb = row_thumb(row->button);
		paint_thumb(row->thumb, -1);
		metrolist_row_text(row->button, &row->title, &row->detail);
		row->menu_btn = metrolist_row_menu(row->button, row_menu_cb, row);
		row->index = -1;
	}
}

// "1 h 12 min", "43 min", "" when the catalogue does not say.
static void format_duration(int seconds, char *out, size_t size) {
	if (seconds <= 0) {
		out[0] = '\0';
		return;
	}
	int minutes = (seconds + 30) / 60;
	if (minutes < 1) {
		minutes = 1;
	}
	if (minutes < 60) {
		snprintf(out, size, "%d min", minutes);
	} else {
		snprintf(out, size, "%d h %02d min", minutes / 60, minutes % 60);
	}
}

// The line under an entry's name: the author and episode count of a podcast, or
// what a podcast on the card holds. Built at bind time rather than kept for every
// entry -- it is twelve short strings on screen, not two hundred and forty in
// memory.
static void row_detail(int index, char *out, size_t size) {
	out[0] = '\0';
	if (index < 0 || index >= list_count) {
		return;
	}
	if (list_kind == LIST_CARD) {
		const podcastcard_show_t *show = &card_shows[index];
		char total[48];
		if (show->episodes == 1) {
			snprintf(total, sizeof(total), "%s", tr("podcast_one_episode"));
		} else {
			snprintf(total, sizeof(total), tr("podcast_episodes_2"), show->episodes);
		}
		if (show->unheard == 0) {
			snprintf(out, size, "%s \xC2\xB7 %s", tr("podcast_all_heard_short"), total);
		} else {
			char waiting[48];
			snprintf(waiting, sizeof(waiting), tr("podcast_to_hear_count"), show->unheard);
			snprintf(out, size, "%s%s \xC2\xB7 %s", show->fresh ? "\xE2\x80\xA2 " : "", waiting, total);
		}
		return;
	}
	const podcast_feed_t *f = &feeds[index];
	// How many are on the card, or else how many there are.
	int on_card = list_kind == LIST_FOLLOWED ? followed_on_card[index] : 0;
	char count[64] = "";
	if (on_card > 0) {
		snprintf(count, sizeof(count), tr("podcast_on_card_count"), on_card);
	} else if (f->episode_count == 1) {
		snprintf(count, sizeof(count), "%s", tr("podcast_one_episode"));
	} else if (f->episode_count > 0) {
		snprintf(count, sizeof(count), tr("podcast_episodes_2"), f->episode_count);
	}
	snprintf(out, size, "%s%s%s", f->author, f->author[0] && count[0] ? " \xC2\xB7 " : "", count);
}

// What an entry's cover is told by.
static void cover_key(int index, char *out, size_t size) {
	snprintf(out, size, "%s", list_kind == LIST_CARD ? card_shows[index].first : feeds[index].image);
}

// Draws `count` podcasts, the ones of `of` or the card's. The same ones as
// before, or more of them at the end, keep their pictures. `message` is what an
// empty list says.
static void list_draw(list_t kind, const podcast_feed_t *of, int count, bool to_top, const char *message) {
	bool keep = kind == list_kind && count >= list_count;
	list_kind = kind;
	feeds = of;
	char key[STREAMART_URL_MAX];
	for (int i = 0; keep && i < list_count; i++) {
		cover_key(i, key, sizeof(key));
		keep = strcmp(key, row_cover_url[i]) == 0;
	}
	if (!keep) {
		art_forget_rows();
	}
	list_count = count;
	for (int i = 0; i < count; i++) {
		cover_key(i, row_cover_url[i], sizeof(row_cover_url[i]));
	}

	for (int i = 0; i < ROW_POOL; i++) {
		rows[i].index = -2; // what an entry says may have changed
	}
	if (!count) {
		lv_label_set_text(list_message, message);
	}
	lv_obj_set_hidden(list_message, count > 0);
	metrolist_set_height(podcast_list, list_body, count * ROW_PITCH);
	if (to_top) {
		lv_obj_scroll_to_y(podcast_list, 0, LV_ANIM_OFF);
	}
	window_update();
}

// Reads a list again and draws it.
static void list_show(list_t kind, bool to_top) {
	if (kind == LIST_FOLLOWED) {
		int n = podcastsubs_list(followed, PODCASTSUBS_MAX);
		for (int i = 0; i < n; i++) {
			followed_on_card[i] = podcastcard_count_for_title(followed[i].title);
		}
		list_draw(kind, followed, n, to_top, tr("podcast_none_followed"));
	} else if (kind == LIST_CARD) {
		// How to fill the folder, and what a filled one looks like.
		char empty[768];
		snprintf(empty, sizeof(empty), "%s\n\n%s\n\n%s/\n   %s/\n      cover.jpg\n      2026-10-05 %s.mp3",
				 tr("podcast_card_empty_title"), tr("podcast_card_empty_text"), PODCASTDL_FOLDER, tr("podcast_tree_show"),
				 tr("podcast_tree_episode"));
		list_draw(kind, NULL, podcastcard_shows(card_shows, PODCASTCARD_MAX_SHOWS), to_top, empty);
	} else {
		const catalogue_t *c = kind == LIST_SEARCH ? &found : &trending;
		list_draw(kind, c->feeds, c->count, to_top,
				  c->error[0] ? c->error : tr(c->loaded ? "nothing_to_show" : "loading"));
	}
}

// ---------------------------------------------------------------------------
// asking the catalogue
// ---------------------------------------------------------------------------

static void start_worker(void) {
	if (worker_started) {
		return;
	}
	pthread_t thread;
	if (pthread_create(&thread, NULL, worker_main, NULL) == 0) {
		pthread_detach(thread);
		worker_started = true;
	}
}

// Asks for the list, or for more of it: the catalogue has no offset, so that is
// the same request with a higher limit. Does nothing while the list is on its
// way or another job is waiting; the page's timer comes back to it.
static void catalogue_ask(catalogue_t *c, bool more) {
	pthread_mutex_lock(&job_lock);
	bool waiting = have_pending && pending.kind != JOB_SEARCH && pending.kind != JOB_TRENDING;
	pthread_mutex_unlock(&job_lock);
	if (waiting || asked_for == c || c->error[0] || (more ? !c->more : c->loaded)) {
		return;
	}
	job_t job = {0};
	job.kind = c == &found ? JOB_SEARCH : JOB_TRENDING;
	if (c == &found) {
		snprintf(job.text, sizeof(job.text), "%s", found_text);
	}
	job.want = LV_MIN((more ? c->want : 0) + PODCAST_LIMIT, PODCAST_FEEDS_MAX);
	job.index = (int)++asked_number;
	start_worker();
	submit(&job);
	asked_for = c;
}

static void catalogue_forget(catalogue_t *c) {
	c->count = 0;
	c->loaded = false;
	c->more = false;
	c->error[0] = '\0';
	if (asked_for == c) {
		asked_for = NULL;
		asked_number++; // an answer on its way is no longer wanted
	}
}

// The answer, on the GUI thread.
static void list_done_cb(void *user) {
	(void)user;
	catalogue_t *c = answer_number == asked_number ? asked_for : NULL;
	if (c) {
		asked_for = NULL;
		if (answer_count >= 0) {
			memcpy(c->feeds, answer_feeds, sizeof(c->feeds[0]) * (size_t)answer_count);
			c->count = answer_count;
			c->want = answer_want;
			c->loaded = true;
			c->more = answer_raw >= answer_want && answer_want < PODCAST_FEEDS_MAX;
		} else {
			// Not asked again until the list is next opened.
			snprintf(c->error, sizeof(c->error), "%s", answer_error);
			if (c->loaded) {
				toast_error(answer_error); // what is there stays
			}
		}
	}
	job_result_taken();
	list_t kind = c == &found ? LIST_SEARCH : LIST_TRENDING;
	if (c && list_kind == kind) {
		list_show(kind, false);
	}
}

// Within one screen of the bottom is enough: the request takes a moment.
static void maybe_load_more(void) {
	// A sideways drag (back, or pulling the player in) moves this list too:
	// that is not a request for more rows.
	if (metrolist_dragged() || lv_obj_get_scroll_bottom(podcast_list) > lv_obj_get_height(podcast_list)) {
		return;
	}
	if (list_kind == LIST_TRENDING || list_kind == LIST_SEARCH) {
		catalogue_ask(list_kind == LIST_SEARCH ? &found : &trending, true);
	}
}

// Starts playing, through the worker.
static void run_play(const job_t *job) {
	start_worker();
	busy_show();
	submit(job);
}

// ---------------------------------------------------------------------------
// waiting for an episode to come down
//
// Simple, for the reason given at the top of the file: nothing is fetched
// ahead. There is one request at a time, and it is
// always "the episode needed NOW".
// ---------------------------------------------------------------------------

static pthread_mutex_t fetch_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t fetch_ready = PTHREAD_COND_INITIALIZER;
static long long fetch_want_id;
static long long fetch_want_feed; // its podcast, from the sidecar: what a feed read directly needs
static bool fetch_started;
static bool waiting_for_episode;

// The episodes that are known: they are what the address of the one the queue
// asks for is found from. Filled when a podcast's list arrives, and from the
// list a tap was made on.
static podcast_episode_t queued_episodes[PODCAST_MAX_HELD];
// Whether that array is the whole feed rather than a page of it. Asking its
// length is not the same question: a podcast with twenty episodes has twenty
// and no more, and testing the length against the cap would send the player
// back to the catalogue for the two hundred that do not exist -- once per tap,
// in front of the sound.
static bool queued_complete;
static int queued_count;

static void downloading_note_async(void *user) {
	(void)user;
	gui_notify_popup("downloading");
}

static bool episode_is_playable(const char *path) {
	long long id = podcastcache_episode_id(path);
	if (podcastcache_find(id, NULL, 0)) {
		return true;
	}
	// Or it is coming down right NOW: the decoder can read a growing file. Two
	// questions and not one, for the same reason as the other two services: the
	// comparison by path and the one by id can disagree, and the id cannot be
	// wrong.
	return growfile_is_growing(path) || (id != 0 && podcastcache_downloading_id() == id);
}

static void resume_if_waiting_async(void *user) {
	(void)user;
	if (!waiting_for_episode) {
		return;
	}
	// The Wi-Fi transfer is a file server running as root on the card this
	// episode was just written to. Nothing starts playing under it.
	if (wifitransfer_get_enabled()) {
		return;
	}
	int index = playlist_current_index();
	char path[512];
	if (index < 0 || !playlist_path_at(index, path, sizeof(path))) {
		return;
	}
	if (podcastcache_owns(path) && !episode_is_playable(path)) {
		fprintf(stderr, "podcast: something arrived but the queue is waiting for '%s', which is not ready\n", path);
		return;
	}
	waiting_for_episode = false;
	fprintf(stderr, "podcast: restarting the queue from slot %d\n", index);
	device_state_play_queue_index(index);
	player_refresh_now_playing();
}

// Called by device_state an instant before a file is started.
static bool podcastpage_prepare_track(const char *path) {
	if (!podcastcache_owns(path)) {
		waiting_for_episode = false;
		return true; // not a podcast episode
	}
	if (episode_is_playable(path)) {
		waiting_for_episode = false;
		return true;
	}

	fprintf(stderr, "podcast: '%s' not ready (id=%lld): stopping and requesting it\n", path, podcastcache_episode_id(path));

	// Stop what was playing FIRST: the previous file is still coming down and is
	// exactly what prefetch_urgent is about to abandon. Pulling it out from
	// under the audio thread makes it report "track finished", and the queue
	// advances by itself onto another missing episode.
	podcastcache_set_network_wanted(true);
	device_state_stop();
	prefetch_urgent(path);
	waiting_for_episode = true; // after the request: queue_watch_cb() ends a wait without one
	gui_post(downloading_note_async, NULL);
	return false;
}

static void prefetch_urgent(const char *wanted_path) {
	long long wanted = podcastcache_episode_id(wanted_path ? wanted_path : "");
	if (wanted == 0) {
		return;
	}

	// Is this one already coming down? Asked both ways, and if the answer is yes
	// it is NOT abandoned: throwing away a wait already under way means starting
	// from zero and never reaching the end.
	char stem[512];
	snprintf(stem, sizeof(stem), "%s", wanted_path ? wanted_path : "");
	char *dot = strrchr(stem, '.');
	if (dot) {
		*(dot + 1) = '\0';
	}
	bool already_ours = (stem[0] && growfile_prefix_is_growing(stem)) || podcastcache_downloading_id() == wanted;
	if (!already_ours) {
		streamturn_abandon_all();
	}

	podcastcache_set_network_wanted(true);

	long long feed = 0;
	if (wanted_path) {
		podcastcache_feed_id(wanted_path, &feed);
	}

	pthread_mutex_lock(&fetch_lock);
	fetch_want_id = wanted;
	fetch_want_feed = feed;
	pthread_cond_broadcast(&fetch_ready);
	pthread_mutex_unlock(&fetch_lock);
}

// The author of the podcast being browsed. It does not arrive with the episodes
// -- the catalogue's /episodes/byfeedid answer carries the podcast's TITLE and
// not its author -- but the sidecar files need it, because that is where the
// player's star takes what it needs to follow the podcast without asking the
// network. Given by the podcast's page, which has the whole record
// (podcastpage_set_browsing).
static char browsing_author[PODCAST_AUTHOR_MAX];
static char browsing_image[PODCAST_URL_MAX];

// Downloads an episode and writes the sidecars, with the local path in `out`.
static bool fetch_episode(const podcast_episode_t *e, char *out, size_t size) {
	if (!podcastcache_start(e->id, e->enclosure, e->mime, e->duration_secs, out, size)) {
		return false;
	}
	podcastcache_write_sidecars(e->id, e->mime, e->title, e->feed_title[0] ? e->feed_title : NULL, e->feed_id,
								browsing_author, browsing_image[0] ? browsing_image : e->image, e->image, true);
	return true;
}

static void *fetch_main(void *arg) {
	(void)arg;
	thread_be_background("podcast fetch");

	for (;;) {
		pthread_mutex_lock(&fetch_lock);
		while (fetch_want_id == 0) {
			pthread_cond_wait(&fetch_ready, &fetch_lock);
		}
		long long id = fetch_want_id;
		long long feed = fetch_want_feed;
		pthread_mutex_unlock(&fetch_lock);

		podcast_episode_t episode;
		bool known = false;
		for (int i = 0; i < queued_count && !known; i++) {
			if (queued_episodes[i].id == id) {
				episode = queued_episodes[i];
				known = true;
			}
		}

		// Not known does not mean lost: ask the catalogue.
		//
		// `queued_episodes` is the last episode list that was looked at, and the
		// queue outlives it: opening another podcast, or returning to a queue
		// resumed after a shutdown, is enough for the episode coming up not to be
		// in that array any more, and stopping here would leave playback stuck
		// on the next episode. One catalogue request by id settles it.
		if (!known) {
			fprintf(stderr, "podcast: %lld is not in the list we know, asking the catalogue\n", id);
			if (!podcast_episode_in_feed(feed, id, &episode)) {
				fprintf(stderr, "podcast: %lld not found there either: %s\n", id, podcast_last_error());
				pthread_mutex_lock(&fetch_lock);
				if (fetch_want_id == id) {
					fetch_want_id = 0;
				}
				pthread_mutex_unlock(&fetch_lock);
				continue;
			}
		}

		podcastcache_wait_idle();

		// The request may have changed while waiting for a turn.
		pthread_mutex_lock(&fetch_lock);
		bool moved_on = fetch_want_id != id;
		pthread_mutex_unlock(&fetch_lock);
		if (moved_on) {
			continue;
		}

		char path[512];
		bool ok = fetch_episode(&episode, path, sizeof(path));
		if (!ok) {
			fprintf(stderr, "podcast: %lld does not download: %s\n", id, podcastcache_last_error());
		}

		pthread_mutex_lock(&fetch_lock);
		if (fetch_want_id == id) {
			fetch_want_id = 0;
		}
		bool superseded = fetch_want_id != 0 && fetch_want_id != id;
		pthread_mutex_unlock(&fetch_lock);

		if (ok && !superseded) {
			gui_post(resume_if_waiting_async, NULL);
		}
	}
	return NULL;
}

static void fetch_start_thread(void) {
	pthread_mutex_lock(&fetch_lock);
	if (!fetch_started) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, fetch_main, NULL) == 0) {
			pthread_detach(thread);
			fetch_started = true;
		}
	}
	pthread_mutex_unlock(&fetch_lock);
}

// ---------------------------------------------------------------------------
// results coming back, on the GUI thread
// ---------------------------------------------------------------------------

// Hands a result to the GUI thread. Its queue can be full while the interface
// is busy; a result that is dropped would leave the page waiting for ever.
static void post_result(void (*cb)(void *)) {
	while (!gui_post(cb, NULL)) {
		usleep(50000);
	}
}

static void play_started_async(void *user) {
	(void)user;
	player_refresh_now_playing();
	switch_screen(player_screen);
}

static void play_done_cb(void *user) {
	(void)user;
	busy_hide();
	if (play_error[0]) {
		gui_notify_popup(play_error);
	}
	job_result_taken();
}

// ---------------------------------------------------------------------------
// a podcast's list, for its page
//
// The worker writes the answer into the downloader's array, and the GUI copies
// it into the page's one when it is taken: the page reads its array while it
// scrolls, and never while it is being written.
// ---------------------------------------------------------------------------

// The answer, written by the worker and read once it has been posted.
static unsigned feed_answer_ticket;
static int feed_answer_count; // -1 on failure
static int feed_answer_want;
static bool feed_answer_full; // as many came back as were asked for
static char feed_answer_error[256];
static podcast_feed_t feed_answer_info;
static bool feed_answer_has_info;

// The list the page draws: result_episodes, this long. GUI thread.
static int feed_count;
static int feed_want;
static bool feed_more_flag;
static unsigned feed_last_ticket;

static void feed_done_cb(void *user) {
	(void)user;
	unsigned ticket = feed_answer_ticket;
	int n = feed_answer_count;
	// Only the latest request's: an older one is about a podcast no longer
	// open, or an earlier step of the same list.
	bool latest = ticket == feed_last_ticket;
	if (latest && n >= 0) {
		memcpy(result_episodes, queued_episodes, sizeof(result_episodes[0]) * (size_t)n);
		feed_count = n;
		feed_want = feed_answer_want;
		feed_more_flag = feed_answer_full && n < PODCAST_MAX_HELD;
	}
	static char error[256];
	static podcast_feed_t info;
	snprintf(error, sizeof(error), "%s", feed_answer_error);
	bool has_info = feed_answer_has_info;
	if (has_info) {
		info = feed_answer_info;
	}
	job_result_taken();
	if (latest) {
		podcastcard_feed_loaded(ticket, n, n < 0 ? error : NULL, has_info ? &info : NULL);
	}
}

// On the worker.
static void run_feed_job(const job_t *job) {
	int want = job->want > 0 ? job->want : PODCAST_EPISODES_STEP;
	if (want > PODCAST_MAX_HELD) {
		want = PODCAST_MAX_HELD;
	}
	feed_answer_error[0] = '\0';
	feed_answer_has_info = job->feed != 0 && podcast_feed(job->id, &feed_answer_info);
	int n = podcast_episodes(job->id, queued_episodes, want);
	if (n < 0) {
		snprintf(feed_answer_error, sizeof(feed_answer_error), "%s", podcast_last_error());
		// The array may hold part of an answer: nothing in it is to be trusted.
		queued_count = 0;
		feed_answer_full = false;
	} else {
		int raw = podcast_last_raw_count();
		queued_count = n;
		queued_complete = want >= PODCAST_MAX_HELD || raw < want;
		feed_answer_full = raw >= want;
	}
	feed_answer_ticket = (unsigned)job->index;
	feed_answer_count = n;
	feed_answer_want = want;
	pthread_mutex_lock(&job_lock);
	result_pending = true;
	pthread_mutex_unlock(&job_lock);
	post_result(feed_done_cb);
}

unsigned podcastpage_feed_load(long long feed_id, int want, bool with_info) {
	job_t job = {0};
	job.kind = JOB_FEED;
	job.id = feed_id;
	job.want = want;
	job.feed = with_info ? 1 : 0;
	feed_last_ticket++;
	if (feed_last_ticket == 0) {
		feed_last_ticket = 1;
	}
	job.index = (int)feed_last_ticket;
	start_worker();
	submit(&job);
	return feed_last_ticket;
}

int podcastpage_feed_count(void) { return feed_count; }

const podcast_episode_t *podcastpage_feed_episode(int index) {
	return index >= 0 && index < feed_count ? &result_episodes[index] : NULL;
}

int podcastpage_feed_want(void) { return feed_want; }

bool podcastpage_feed_more(void) { return feed_more_flag; }

// ---------------------------------------------------------------------------
// the thread
// ---------------------------------------------------------------------------

// Waits, on the worker, until the point an episode was left at has come down:
// a seek past what has arrived is refused rather than waited for, so starting a
// growing file in the middle needs the bytes there first. Gives up -- and the
// episode starts from the top -- after two minutes, when the server did not
// say how long the file is, or when another job has been asked for.
static double wait_for_resume_point(const char *path, double resume, double duration) {
	if (resume <= 0 || !growfile_is_growing(path)) {
		return resume;
	}
	growfile_t *g = growfile_open(path);
	if (!g) {
		return 0;
	}
	double reached = 0;
	for (int tick = 0; tick < 600; tick++) {
		long done = 0, total = 0;
		if (!growfile_span(g, &done, &total)) {
			// Finished meanwhile, or no length announced.
			reached = growfile_is_growing(path) ? 0 : resume;
			break;
		}
		if (duration <= 0) {
			break;
		}
		double needed = (double)total * (resume / duration) * 1.02 + 65536.0;
		if ((double)done >= needed) {
			reached = resume;
			break;
		}
		pthread_mutex_lock(&job_lock);
		bool superseded = have_pending;
		pthread_mutex_unlock(&job_lock);
		if (superseded) {
			break;
		}
		usleep(200000);
	}
	growfile_close(g);
	if (reached <= 0) {
		fprintf(stderr, "podcast: '%s' did not come down as far as %.0f s, starting it from the top\n", path, resume);
	}
	return reached;
}

// Downloads queued_episodes[index], queues it and the ones after it, and
// starts it -- from where it was left, if it was. False, with play_error
// set, when the download cannot start.
static bool play_queued_from(int index) {
	// Drop whatever was coming down: this is the user's order, not a fetch
	// ahead.
	streamturn_abandon_all();
	podcastcache_set_network_wanted(true);

	char path[512];
	if (!fetch_episode(&queued_episodes[index], path, sizeof(path))) {
		snprintf(play_error, sizeof(play_error), "%s", podcastcache_last_error());
		return false;
	}

	// Where it was left, by its id: the same whether it was streamed or kept.
	double resume = 0;
	podcaststate_t state;
	if (podcaststate_get_episode(queued_episodes[index].id, &state) && !state.played && state.position > 5.0) {
		double duration = state.duration > 0 ? state.duration : queued_episodes[index].duration_secs;
		resume = wait_for_resume_point(path, state.position - 3.0, duration);
	}

	// The queue: this episode and the ones AFTER it in the list, that is,
	// going back in time. The others are not downloaded now -- they come
	// down when their turn arrives (see podcastpage_prepare_track).
	static char paths[PODCAST_QUEUE_MAX][512];
	static const char *path_ptr[PODCAST_QUEUE_MAX];
	int count = 0;
	for (int i = index; i < queued_count && count < PODCAST_QUEUE_MAX; i++) {
		if (i == index) {
			snprintf(paths[count], sizeof(paths[0]), "%s", path);
		} else if (!podcastcache_find(queued_episodes[i].id, paths[count], sizeof(paths[0]))) {
			podcastcache_path(queued_episodes[i].id, queued_episodes[i].mime, paths[count],
							  sizeof(paths[0]));

			// The tags for the whole queue at once: they are text files of a few dozen
			// bytes and cost nothing, and without them the Queue page
			// would show the file name, which is the id, for every
			// episode not yet downloaded. Not the cover: that is an
			// image to download, and it is fetched when the episode's
			// turn comes.
			const podcast_episode_t *q = &queued_episodes[i];
			podcastcache_write_sidecars(q->id, q->mime, q->title,
										q->feed_title[0] ? q->feed_title : NULL, q->feed_id,
										browsing_author, browsing_image, q->image, false);
		}
		path_ptr[count] = paths[count];
		count++;
	}

	// _ordered: a podcast queue already has its order, newest first
	// going back. Plain device_state_play_list would shuffle the
	// episodes whenever the play mode is random.
	device_state_play_list_ordered_at(path_ptr, count, 0, resume > 0 ? resume : -1.0);
	post_result(play_started_async);
	return true;
}

static void *worker_main(void *arg) {
	(void)arg;
	thread_be_background("podcast worker");

	for (;;) {
		pthread_mutex_lock(&job_lock);
		while (!have_pending) {
			pthread_cond_wait(&job_ready, &job_lock);
		}
		// The previous result must have been taken, or it would be rewritten
		// under whoever is drawing it. With a cap: if the GUI has fallen behind
		// through a fault of its own, an overwritten list beats a worker stuck
		// forever.
		struct timespec deadline;
		clock_gettime(CLOCK_REALTIME, &deadline);
		deadline.tv_sec += 2;
		while (result_pending) {
			if (pthread_cond_timedwait(&result_taken, &job_lock, &deadline) != 0) {
				break;
			}
		}

		job_t job = pending;
		have_pending = false;
		pthread_mutex_unlock(&job_lock);

		// A podcast's page: its own answer, which leaves the list on this page
		// as it is.
		if (job.kind == JOB_FEED) {
			run_feed_job(&job);
			continue;
		}

		play_error[0] = '\0';

		switch (job.kind) {
		case JOB_SEARCH:
		case JOB_TRENDING:
			answer_number = (unsigned)job.index;
			answer_want = job.want;
			answer_count = job.kind == JOB_SEARCH ? podcast_search(job.text, answer_feeds, job.want)
												  : podcast_trending(answer_feeds, job.want);
			answer_raw = podcast_last_raw_count();
			if (answer_count < 0) {
				snprintf(answer_error, sizeof(answer_error), "%s", podcast_last_error());
			}
			break;

		case JOB_PLAY: {
			// The list the tap was made on is the podcast page's: the episode
			// tapped and the ones after it are taken from there. The id says it
			// is still the same list.
			int index = job.index;
			if (index < 0 || index >= feed_count || result_episodes[index].id != job.id) {
				snprintf(play_error, sizeof(play_error), "%s", tr("podcast_that_episode_is_gone"));
				break;
			}
			memcpy(queued_episodes, result_episodes, sizeof(result_episodes[0]) * (size_t)feed_count);
			queued_count = feed_count;
			queued_complete = !feed_more_flag;
			play_queued_from(index);
			break;
		}

		case JOB_RESUME: {
			// The podcast's list first, so the episodes after this one follow it
			// as they would from a tap; the one episode alone when it is older
			// than the first step of the list, or the podcast is not known.
			int n = job.feed > 0 ? podcast_episodes(job.feed, queued_episodes, PODCAST_EPISODES_STEP) : -1;
			int index = -1;
			if (n > 0) {
				queued_count = n;
				queued_complete = podcast_last_raw_count() < PODCAST_EPISODES_STEP;
				for (int i = 0; i < n && index < 0; i++) {
					if (queued_episodes[i].id == job.id) {
						index = i;
					}
				}
			}
			if (index < 0) {
				podcast_episode_t one;
				if (!podcast_episode_in_feed(job.feed, job.id, &one)) {
					snprintf(play_error, sizeof(play_error), "%s", podcast_last_error());
					break;
				}
				queued_episodes[0] = one;
				queued_count = 1;
				queued_complete = true;
				index = 0;
			}
			play_queued_from(index);
			break;
		}

		case JOB_NONE:
		default:
			break;
		}

		pthread_mutex_lock(&job_lock);
		result_pending = true;
		pthread_mutex_unlock(&job_lock);
		post_result(job.kind == JOB_SEARCH || job.kind == JOB_TRENDING ? list_done_cb : play_done_cb);
	}
	return NULL;
}

// ---------------------------------------------------------------------------
// tapping a row
// ---------------------------------------------------------------------------

static void row_clicked_cb(lv_event_t *e) {
	const row_t *row = lv_event_get_user_data(e);
	if (metrolist_dragged() || row->index < 0 || row->index >= list_count) {
		return;
	}
	if (list_kind == LIST_CARD) {
		podcastcard_open(&card_shows[row->index]);
	} else if (!online) {
		gui_notify_popup("enable_wi_fi_first");
	} else {
		podcastcard_open_feed(&feeds[row->index]); // its page, with its record as the list has it
	}
}

// ---------------------------------------------------------------------------
// the three-dot menu: follow, or stop
// ---------------------------------------------------------------------------

static podcast_feed_t menu_feed;

static void follow_cb(void *user) {
	(void)user;
	podcastsubs_follow(&menu_feed);
	gui_notify_popup(tr("podcast_now_following"));
}

static void unfollow_cb(void *user) {
	(void)user;
	podcastsubs_unfollow(menu_feed.id);
	gui_notify_popup(tr("podcast_no_longer_following"));
	if (list_kind == LIST_FOLLOWED) {
		list_show(LIST_FOLLOWED, false);
	}
}

static void row_menu_cb(lv_event_t *e) {
	const row_t *row = lv_event_get_user_data(e);
	if (metrolist_dragged() || row->index < 0 || row->index >= list_count || !feeds) {
		return;
	}
	menu_feed = feeds[row->index];

	// Two one-entry tables instead of one label picked with a ternary: the tool
	// that collects the strings to translate reads popover_item_t INITIALISERS,
	// not assignments.
	static const popover_item_t FOLLOW[] = {{"podcast_follow", follow_cb, NULL}};
	static const popover_item_t UNFOLLOW[] = {{"podcast_unfollow", unfollow_cb, NULL}};

	popover_show(lv_event_get_current_target(e), podcastsubs_is_followed(menu_feed.id) ? UNFOLLOW : FOLLOW, 1);
}

// ---------------------------------------------------------------------------
// keeping an episode: the card that follows the download
// ---------------------------------------------------------------------------

#define DL_POLL_MS 250

static lv_obj_t *dl_veil;
static lv_obj_t *dl_name;
static lv_obj_t *dl_bar;
static lv_obj_t *dl_amount;
static lv_obj_t *dl_title;
static lv_timer_t *dl_timer;

// The episodes waiting their turn: podcastdl.h keeps one at a time, so the
// ones chosen together go down one after the other behind the same card.
static podcast_episode_t *dl_queue;
static int dl_queue_count;
static int dl_queue_next;
static int dl_queue_done;
static int dl_queue_failed;
static bool dl_queue_cancelled;
static char dl_feed_title[PODCAST_TITLE_MAX];

static void dl_close(void) {
	lv_timer_pause(dl_timer);
	lv_obj_set_hidden(dl_veil, true);
	power_hold_screen_on(false);
}

// "12.4 / 58.0 MB", or the bytes alone when the server gave no length.
static void dl_paint(long long done, long long total) {
	double done_mb = (double)done / (1024.0 * 1024.0);
	if (total > 0) {
		int permille = (int)(done * 1000 / total);
		lv_bar_set_value(dl_bar, permille, LV_ANIM_OFF);
		lv_label_set_text_fmt(dl_amount, "%.1f / %.1f MB \xC2\xB7 %d%%", done_mb, (double)total / (1024.0 * 1024.0),
							  permille / 10);
	} else {
		lv_bar_set_value(dl_bar, 0, LV_ANIM_OFF);
		lv_label_set_text_fmt(dl_amount, "%.1f MB", done_mb);
	}
}

static void dl_queue_free(void) {
	free(dl_queue);
	dl_queue = NULL;
	dl_queue_count = 0;
	dl_queue_next = 0;
}

// The next episode of the queue that is not on the card yet. False when none
// is left to start.
static bool dl_start_next(void) {
	while (!dl_queue_cancelled && dl_queue_next < dl_queue_count) {
		const podcast_episode_t *episode = &dl_queue[dl_queue_next++];
		if (podcastdl_exists(episode, dl_feed_title)) {
			continue;
		}
		if (!podcastdl_start(episode, dl_feed_title, browsing_author, browsing_image)) {
			dl_queue_failed++;
			continue;
		}
		lv_label_set_text(dl_name, episode->title);
		if (dl_queue_count > 1) {
			char count[48];
			snprintf(count, sizeof(count), tr("podcast_download_count"), dl_queue_next, dl_queue_count);
			lv_label_set_text_fmt(dl_title, "%s \xC2\xB7 %s", tr("podcast_downloading"), count);
		} else {
			settingsrow_set_name(dl_title, "podcast_downloading");
		}
		dl_paint(0, 0);
		return true;
	}
	return false;
}

// What the queue came to, once it is over.
static void dl_report(void) {
	if (dl_queue_cancelled) {
		return;
	}
	if (dl_queue_done == 0 && dl_queue_failed > 0) {
		toast_error(tr("podcast_download_failed"));
	} else if (dl_queue_done == 1 && dl_queue_failed == 0) {
		toast_success(tr("podcast_download_done"));
	} else if (dl_queue_done > 0) {
		char text[96];
		snprintf(text, sizeof(text), tr("podcast_downloads_done"), dl_queue_done);
		if (dl_queue_failed > 0) {
			toast_error(text);
		} else {
			toast_success(text);
		}
	}
}

static void dl_poll_cb(lv_timer_t *timer) {
	(void)timer;
	long long done = 0, total = 0;
	podcastdl_state_t state = podcastdl_state(&done, &total);
	dl_paint(done, total);
	if (state == PODCASTDL_RUNNING) {
		return;
	}
	podcastdl_acknowledge();
	if (state == PODCASTDL_DONE) {
		dl_queue_done++;
	} else if (state == PODCASTDL_FAILED) {
		dl_queue_failed++;
	} else if (state == PODCASTDL_CANCELLED) {
		dl_queue_cancelled = true;
	}
	if (dl_start_next()) {
		return;
	}
	dl_close();
	dl_report();
	dl_queue_free();
}

static void dl_cancel_cb(lv_event_t *e) {
	(void)e;
	dl_queue_cancelled = true;
	podcastdl_cancel();
	lv_label_set_text(dl_amount, tr("podcast_download_cancelling"));
}

static void dl_build(gui_config_t *cfg) {
	dl_veil = lv_obj_create(lv_layer_top());
	dialog_veil(dl_veil);

	lv_obj_t *card = lv_obj_create(dl_veil);
	dialog_band(card);
	dl_title = dialog_title(card, "podcast_downloading");
	dl_name = dialog_text(card, "");
	lv_label_set_long_mode(dl_name, LV_LABEL_LONG_DOT);
	lv_obj_set_style_max_height(dl_name, 2 * lv_font_get_line_height(fonts_metro_line()), 0);

	dl_bar = lv_bar_create(card);
	dialog_bar(dl_bar);
	lv_bar_set_range(dl_bar, 0, 1000);

	dl_amount = dialog_text(card, "");
	dialog_button(dialog_buttons(card), "cancel", false, dl_cancel_cb, NULL);

	dl_timer = lv_timer_create(dl_poll_cb, DL_POLL_MS, NULL);
	lv_timer_pause(dl_timer);
}

void podcastpage_feed_download_many(const int *indices, int count, const char *feed_title) {
	if (!indices || count <= 0) {
		return;
	}
	// One queue at a time: while it runs, its card covers the page.
	if (dl_queue || podcastdl_busy()) {
		toast_error(tr("podcast_download_failed"));
		return;
	}
	dl_queue = calloc((size_t)count, sizeof(*dl_queue));
	if (!dl_queue) {
		toast_error(tr("podcast_download_failed"));
		return;
	}
	dl_queue_count = 0;
	bool all_there = true;
	for (int i = 0; i < count; i++) {
		if (indices[i] < 0 || indices[i] >= feed_count) {
			continue;
		}
		dl_queue[dl_queue_count] = result_episodes[indices[i]];
		all_there = all_there && podcastdl_exists(&dl_queue[dl_queue_count], feed_title);
		dl_queue_count++;
	}
	snprintf(dl_feed_title, sizeof(dl_feed_title), "%s", feed_title ? feed_title : "");
	dl_queue_next = 0;
	dl_queue_done = 0;
	dl_queue_failed = 0;
	dl_queue_cancelled = false;
	if (dl_queue_count > 0 && all_there) {
		toast_plain(tr(dl_queue_count == 1 ? "podcast_already_downloaded" : "podcast_all_already_downloaded"));
		dl_queue_free();
		return;
	}
	if (!dl_start_next()) {
		toast_error(tr("podcast_download_failed"));
		dl_queue_free();
		return;
	}

	// Theme colours are read at every opening: the card is built once.
	lv_obj_set_style_bg_color(dl_bar, theme()->accent, LV_PART_INDICATOR);
	lv_obj_set_hidden(dl_veil, false);
	lv_obj_move_foreground(dl_veil);
	power_hold_screen_on(true);
	lv_timer_reset(dl_timer);
	lv_timer_resume(dl_timer);
}

void podcastpage_feed_download(int index, const char *feed_title) {
	podcastpage_feed_download_many(&index, 1, feed_title);
}

// ---------------------------------------------------------------------------
// the rest of what a podcast's page asks for
// ---------------------------------------------------------------------------

void podcastpage_set_browsing(const podcast_feed_t *feed) {
	if (!feed) {
		return;
	}
	snprintf(browsing_author, sizeof(browsing_author), "%s", feed->author);
	snprintf(browsing_image, sizeof(browsing_image), "%s", feed->image);
}

void podcastpage_feed_play(int index) {
	if (index < 0 || index >= feed_count) {
		return;
	}
	job_t job = {0};
	job.kind = JOB_PLAY;
	job.index = index;
	job.id = result_episodes[index].id;
	run_play(&job);
}

bool podcastpage_feed_play_next(int index) {
	if (index < 0 || index >= feed_count) {
		return false;
	}
	const podcast_episode_t *e = &result_episodes[index];
	char path[512];
	// Kept on the card, or already in the cache: that file. Otherwise the
	// cache's name for it, with the tags written now, and the episode comes
	// down when its turn arrives (podcastpage_prepare_track).
	if (!podcastdl_path(e, e->feed_title, path, sizeof(path)) || access(path, F_OK) != 0) {
		if (!podcastcache_find(e->id, path, sizeof(path))) {
			podcastcache_path(e->id, e->mime, path, sizeof(path));
			podcastcache_write_sidecars(e->id, e->mime, e->title, e->feed_title[0] ? e->feed_title : NULL,
										e->feed_id, browsing_author, browsing_image, e->image, false);
		}
	}
	if (!path[0]) {
		return false;
	}
	return playlist_insert_next(path);
}

void podcastpage_resume(const podcaststate_t *state) {
	if (!state || state->episode_id <= 0) {
		return;
	}
	online = network_up(); // a podcast's page is reached without this one
	if (!online) {
		toast_error(tr("enable_wi_fi_first"));
		return;
	}
	job_t job = {0};
	job.kind = JOB_RESUME;
	job.id = state->episode_id;
	job.feed = state->feed_id;
	run_play(&job);
}

void podcastpage_hero_request(const char *url, int size) {
	if (!url || !url[0]) {
		return;
	}
	streamart_request(&podcast_art_owner, HERO_ART_SLOT, url, size);
}

bool podcastpage_hero_take(cover_image_t *out, bool *finished) {
	return streamart_take(&podcast_art_owner, HERO_ART_SLOT, out, finished);
}

void podcastpage_hero_release(void) { streamart_release(&podcast_art_owner, HERO_ART_SLOT); }

// ---------------------------------------------------------------------------
// the episodes to continue: the one in the player, then the ones left halfway,
// most recent first
// ---------------------------------------------------------------------------

#define LISTEN_ROWS COVERLOADER_LISTENING_COUNT // as many as anyone goes back to

typedef struct {
	lv_obj_t *button;
	lv_obj_t *thumb;
	lv_obj_t *title;
	lv_obj_t *detail;
	lv_obj_t *bar;
	cover_image_t image;
	char cover_path[512]; // the file the picture is of; "" for none
	bool cover_waiting;
	podcaststate_t state;
} listen_row_t;

static lv_obj_t *continue_list;
static lv_obj_t *continue_body;
static lv_obj_t *continue_message;
static listen_row_t listen[LISTEN_ROWS];

// The episode in the player, which has the first row: "" for none.
static char listen_now_path[512];

static bool listen_art_pending(void) {
	for (int i = 0; i < LISTEN_ROWS; i++) {
		if (listen[i].cover_waiting) {
			return true;
		}
	}
	return false;
}

static void listen_thumb(listen_row_t *row, bool pictured) {
	if (pictured) {
		lv_obj_remove_style(row->thumb, &theme_style_icon, 0);
		lv_obj_set_style_image_recolor_opa(row->thumb, LV_OPA_TRANSP, 0);
		lv_image_set_src(row->thumb, &row->image.dsc);
	} else {
		paint_thumb(row->thumb, -1);
	}
}

// The picture of row `k`: the cover of the file at `path`, or the microphone
// when there is no file to take it from.
static void listen_cover(int k, const char *path) {
	listen_row_t *row = &listen[k];
	char want[512] = "";
	if (path && path[0] && access(path, F_OK) == 0 && !growfile_is_growing(path)) {
		snprintf(want, sizeof(want), "%s", path);
	}
	if (strcmp(want, row->cover_path) == 0) {
		return;
	}
	coverloader_release(COVERLOADER_LISTENING_BASE + k);
	row->cover_waiting = false;
	listen_thumb(row, false);
	cover_free(&row->image);
	snprintf(row->cover_path, sizeof(row->cover_path), "%s", want);
	if (!want[0]) {
		return;
	}
	cover_image_t image;
	if (cover_thumb_cached(want, ROW_THUMB, &image)) {
		row->image = image;
		listen_thumb(row, true);
		return;
	}
	coverloader_request(COVERLOADER_LISTENING_BASE + k, want, ROW_THUMB);
	row->cover_waiting = true;
	art_wake();
}

static void listen_art_poll(void) {
	for (int k = 0; k < LISTEN_ROWS; k++) {
		listen_row_t *row = &listen[k];
		if (!row->cover_waiting) {
			continue;
		}
		cover_image_t image;
		bool finished = false;
		if (coverloader_take(COVERLOADER_LISTENING_BASE + k, &image, &finished)) {
			row->image = image;
			listen_thumb(row, true);
			row->cover_waiting = false;
		} else if (finished) {
			row->cover_waiting = false;
		}
	}
}

// The podcast and how much is left, and the bar under them.
static void listen_progress(listen_row_t *row, double position, double duration) {
	const char *show = row->state.show;
	char left[32] = "";
	if (duration > position) {
		format_duration((int)(duration - position), left, sizeof(left));
	}
	char detail[256];
	if (left[0]) {
		char rest[64];
		snprintf(rest, sizeof(rest), tr("podcast_minutes_left"), left);
		snprintf(detail, sizeof(detail), "%.*s%s%s", 160, show, show[0] ? " \xC2\xB7 " : "", rest);
	} else {
		snprintf(detail, sizeof(detail), "%s", show);
	}
	if (strcmp(lv_label_get_text(row->detail), detail) != 0) {
		lv_label_set_text(row->detail, detail);
	}
	metrolist_bar_set(row->bar, position, duration);
}

static void listen_fill(int k, bool playing, double position, double duration) {
	listen_row_t *row = &listen[k];
	lv_obj_set_hidden(row->button, false);
	metrolist_name(row->title, row->state.title, row_width - ROW_THUMB - METROLIST_GAP, 2);
	lv_obj_set_style_text_color(row->title, playing ? theme()->accent : theme()->text_primary, 0);
	listen_progress(row, position, duration);
}

// The episode in the player, when it is a podcast's.
static bool listen_now(device_state_t *now) {
	device_state_get(now);
	return !now->live && now->status != AUDIO_STATUS_STOPPED && podcastcache_is_episode(now->current_file);
}

// Reads them again. Returns how many there are.
static int refresh_listening(void) {
	int shown = 0;
	static device_state_t now;
	bool playing_one = listen_now(&now);
	static char now_id_path[512];
	static long long now_id;
	listen_now_path[0] = '\0';
	if (playing_one) {
		if (strcmp(now_id_path, now.current_file) != 0) {
			snprintf(now_id_path, sizeof(now_id_path), "%s", now.current_file);
			now_id = podcastcache_episode_id(now.current_file);
		}
		podcaststate_t *state = &listen[0].state;
		podcaststate_t known;
		bool described = podcaststate_get(now.current_file, &known) && known.title[0];
		memset(state, 0, sizeof(*state));
		snprintf(state->title, sizeof(state->title), "%.*s", (int)sizeof(state->title) - 1,
				 described ? known.title : now.metadata.title);
		snprintf(state->show, sizeof(state->show), "%.*s", (int)sizeof(state->show) - 1,
				 described ? known.show : now.metadata.album);
		snprintf(listen_now_path, sizeof(listen_now_path), "%s", now.current_file);
		listen_fill(0, true, now.progress_current_secs, now.progress_total_secs);
		listen_cover(0, now.current_file);
		shown = 1;
	}

	static podcaststate_t halfway[LISTEN_ROWS * 2];
	int n = podcaststate_in_progress(halfway, LISTEN_ROWS * 2);
	for (int i = 0; i < n && shown < LISTEN_ROWS; i++) {
		const podcaststate_t *st = &halfway[i];
		if (playing_one &&
			((st->path[0] && strcmp(st->path, now.current_file) == 0) || (now_id > 0 && st->episode_id == now_id))) {
			continue; // the row above
		}
		bool on_card = st->path[0] && access(st->path, F_OK) == 0 && !growfile_is_growing(st->path);
		if (!on_card && !(st->episode_id > 0 && online)) {
			continue; // nowhere to play it from
		}
		listen[shown].state = *st;
		listen_fill(shown, false, st->position, st->duration);
		listen_cover(shown, on_card ? st->path : NULL);
		shown++;
	}
	for (int k = shown; k < LISTEN_ROWS; k++) {
		lv_obj_set_hidden(listen[k].button, true);
		listen_cover(k, NULL);
	}
	lv_label_set_text(continue_message, tr("podcast_continue_empty"));
	lv_obj_set_hidden(continue_message, shown > 0);
	metrolist_set_height(continue_list, continue_body, shown * ROW_PITCH);
	return shown;
}

// Once a second: how far the episode in the player has got. Another episode, or
// none, draws the list again.
static void listen_tick(void) {
	static device_state_t now;
	bool playing_one = listen_now(&now);
	if (strcmp(playing_one ? now.current_file : "", listen_now_path) != 0) {
		refresh_listening();
	} else if (playing_one) {
		listen_progress(&listen[0], now.progress_current_secs, now.progress_total_secs);
	}
}

static void continue_play(const podcaststate_t *st) {
	// An episode of the catalogue goes back through its podcast's list when
	// the network allows, so the episodes after it follow it; a file on the
	// card, or anything without the network, plays from where it is.
	bool kept = st->path[0] && podcastdl_owns(st->path);
	if (st->episode_id > 0 && online && !kept) {
		browsing_author[0] = '\0';
		snprintf(browsing_image, sizeof(browsing_image), "%.*s", (int)sizeof(browsing_image) - 1, st->image);
		podcastpage_resume(st);
		return;
	}
	if (!podcastcard_play(st)) {
		toast_error(tr("podcast_that_episode_is_gone"));
	}
}

static void listen_row_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	const listen_row_t *row = lv_event_get_user_data(e);
	if (row == &listen[0] && listen_now_path[0]) {
		player_refresh_now_playing();
		switch_screen(player_screen);
		return;
	}
	continue_play(&row->state);
}

static void build_continue(void) {
	continue_list =
		metrolist_create(podcast_screen, g_cfg, page_top, turn, NULL, &continue_body, &continue_message);
	for (int k = 0; k < LISTEN_ROWS; k++) {
		listen_row_t *row = &listen[k];
		row->button = metrolist_row(continue_body, ROW_HEIGHT, listen_row_cb, row);
		lv_obj_set_y(row->button, k * ROW_PITCH);
		row->thumb = row_thumb(row->button);
		listen_thumb(row, false);
		metrolist_row_text(row->button, &row->title, &row->detail);
		row->bar = metrolist_row_bar(row->detail);
	}
}

// ---------------------------------------------------------------------------
// the search
// ---------------------------------------------------------------------------

static lv_obj_t *found_title;
static lv_obj_t *search_field;
static lv_obj_t *search_clear_btn;
static keyboard_t *search_keyboard;

static void refresh_search_clear(void) {
	if (!search_clear_btn) {
		return;
	}
	const char *text = lv_textarea_get_text(search_field);
	if (text && text[0]) {
		lv_obj_set_hidden(search_clear_btn, false);
	} else {
		lv_obj_set_hidden(search_clear_btn, true);
	}
}

static void search_field_changed_cb(lv_event_t *e) {
	(void)e;
	refresh_search_clear();
}

static void search_clear_cb(lv_event_t *e) {
	(void)e;
	lv_textarea_set_text(search_field, "");
	keyboard_reset(search_keyboard);
	lv_obj_add_state(search_field, LV_STATE_FOCUSED);
	lv_obj_send_event(search_field, LV_EVENT_FOCUSED, NULL);
	refresh_search_clear();
}

static void search_accept_cb(lv_event_t *e) {
	(void)e;
	const char *text = lv_textarea_get_text(search_field);
	if (!text || !text[0]) {
		return;
	}
	snprintf(found_text, sizeof(found_text), "%s", text);
	catalogue_forget(&found);
	lv_label_set_text(found_title, found_text);
	metrolist_place(podcast_list, g_cfg, found_screen, settingsrow_content_top(g_cfg));
	lv_obj_set_hidden(podcast_list, false);
	list_show(LIST_SEARCH, true);
	catalogue_ask(&found, false);
	switch_screen(found_screen);
}

static void search_loaded_cb(lv_event_t *e) {
	(void)e;
	// Back from what was found: the page behind this one has its list again.
	if (lv_obj_get_parent(podcast_list) != podcast_screen) {
		show_word(lit, false);
	}
}

// Search in this player has one shape -- the 62-high field with 12 radius, the x on the right edge, the
// 316-high keyboard below -- and a page that invents another is instantly not
// of this house.
static void build_search_page(gui_config_t *cfg) {
	search_screen = lv_obj_create(NULL);
	lv_obj_add_style(search_screen, &theme_style_screen, 0);

	settingsrow_title(search_screen, cfg, "podcast_search_for_a_podcast");
	int top = settingsrow_content_top(cfg);

	search_field = lv_textarea_create(search_screen);
	lv_textarea_set_one_line(search_field, true);
	lv_textarea_set_placeholder_text(search_field, tr("podcast_name_or_address"));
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
	lv_obj_add_event_cb(search_field, search_field_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

	// The x on the field's right edge: clears the query with one tap. Hidden
	// while the field is empty.
	search_clear_btn = lv_btn_create(search_screen);
	lv_obj_set_size(search_clear_btn, 56, 56);
	lv_obj_align(search_clear_btn, LV_ALIGN_TOP_RIGHT, -cfg->padding - 4, top + (62 - 56) / 2);
	lv_obj_set_style_bg_opa(search_clear_btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_shadow_width(search_clear_btn, 0, 0);
	lv_obj_set_style_border_width(search_clear_btn, 0, 0);
	lv_obj_set_style_pad_all(search_clear_btn, 0, 0);
	lv_obj_set_hidden(search_clear_btn, true);
	lv_obj_add_event_cb(search_clear_btn, search_clear_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *search_clear_icon = lv_image_create(search_clear_btn);
	lv_image_set_src(search_clear_icon, &icon_clear);
	lv_obj_add_style(search_clear_icon, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor(search_clear_icon, lv_color_black(), 0); // on the white field
	lv_obj_set_style_image_opa(search_clear_icon, LV_OPA_70, 0);
	lv_obj_center(search_clear_icon);

	// Room for it, so a long query does not run underneath.
	lv_obj_set_style_pad_right(search_field, 60, 0);

	// No search-type pills: there is one thing only to search for.
	search_keyboard =
		keyboard_create(search_screen, cfg->screen_width, 316, search_field, NULL, "ok", search_accept_cb, NULL);
	switcher_attach_back_gesture(search_screen);
	lv_obj_add_event_cb(search_screen, search_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);

	found_screen = lv_obj_create(NULL);
	lv_obj_add_style(found_screen, &theme_style_screen, 0);
	found_title = settingsrow_title(found_screen, cfg, "podcasts");
	settingsrow_title_corner_slots(found_title, cfg, 0);
	switcher_attach_back_gesture(found_screen);
	player_sheet_attach_drag(found_screen, true);
	lv_obj_add_event_cb(found_screen, list_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(found_screen, list_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

// ---------------------------------------------------------------------------
// the page
// ---------------------------------------------------------------------------

static pivothead_t head;
static lv_obj_t *search_btn;
static lv_obj_t *offline_body;	// in place of the chart without a network
static lv_obj_t *nothing_panel; // in place of everything without a card
static lv_obj_t *settings_body; // on the page, or on settings_screen

static unsigned states_seen; // podcaststate_revision() when the page was drawn

static bool network_up(void) {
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

static list_t word_list(int word) {
	return word == WORD_FOLLOWED ? LIST_FOLLOWED : word == WORD_CARD ? LIST_CARD : LIST_TRENDING;
}

static lv_obj_t *lit_body(void) {
	return lit == WORD_SETTINGS						? settings_body
		   : !gui_card_available()					? nothing_panel
		   : lit == WORD_CONTINUE					? continue_list
		   : lit == WORD_TRENDING && !online		? offline_body
													: podcast_list;
}

static void card_back(void) { show_word(lit, false); }

static void show_word(int word, bool slide) {
	bool again = word == lit;
	lit = word;
	online = network_up();
	pivothead_light(&head, WORD_TAGS, word, slide);
	metrolist_place(podcast_list, g_cfg, podcast_screen, page_top);
	if (word == WORD_SETTINGS) {
		metrolist_place(settings_body, g_cfg, podcast_screen, page_top);
	}

	// Without a card there is nothing at all: even an episode streamed from the
	// catalogue is written to the card first.
	lv_obj_t *body = lit_body();
	if (body == nothing_panel) {
		gridpage_show_no_card(NULL, nothing_panel, card_back);
	} else {
		gridpage_show_empty(NULL, nothing_panel, false);
	}
	lv_obj_t *const bodies[] = {continue_list, podcast_list, offline_body, settings_body};
	for (int i = 0; i < 4; i++) {
		if (lv_obj_get_parent(bodies[i]) == podcast_screen) {
			lv_obj_set_hidden(bodies[i], bodies[i] != body);
		}
	}
	lv_obj_set_hidden(search_btn, !online || !gui_card_available());

	states_seen = podcaststate_revision();
	if (body == continue_list) {
		refresh_listening();
	} else if (body == podcast_list) {
		if (word == WORD_TRENDING) {
			trending.error[0] = '\0'; // opened again, asked for again
		}
		list_show(word_list(word), !again || list_kind != word_list(word));
		if (word == WORD_TRENDING) {
			catalogue_ask(&trending, false);
		}
	}
}

static bool turn(int step, bool now) {
	int to = lit + step;
	bool there = lv_screen_active() == podcast_screen && to >= 0 && to < WORDS;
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

static void refresh_settings_rows(void);

static bool just_opened; // drawn as it was opened: not again once it is there

static void page_loaded_cb(lv_event_t *e) {
	pivothead_set_heading(&head, "podcasts"); // in the language of now
	refresh_settings_rows();
	if (!just_opened) {
		show_word(lit, false);
	}
	just_opened = false;
	list_loaded_cb(e);
	backfill_start();
}

static void page_unloaded_cb(lv_event_t *e) {
	just_opened = false;
	pivothead_slide(lit_body(), 0);
	list_unloaded_cb(e);
}

// What has been heard, and what is followed, changes under the page while the
// player sits over it as a sheet, and closing the sheet does not load the page
// again; the Wi-Fi comes and goes. So the page looks once a second.
static void watch_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == found_screen) {
		catalogue_ask(&found, false);
		return;
	}
	if (lv_screen_active() != podcast_screen) {
		return;
	}
	if (network_up() != online) {
		show_word(lit, false);
		backfill_start();
		return;
	}
	if (!gui_card_available()) {
		if (lit != WORD_SETTINGS && lv_obj_is_hidden(nothing_panel)) {
			show_word(lit, false);
		}
		return;
	}
	if (player_sheet_is_open()) {
		return;
	}
	bool heard = podcaststate_revision() != states_seen;
	states_seen = podcaststate_revision();
	if (lit == WORD_CONTINUE) {
		if (heard) {
			refresh_listening();
		} else {
			listen_tick();
		}
	} else if (lit == WORD_CARD && heard) {
		list_show(LIST_CARD, false);
	} else if (lit == WORD_FOLLOWED && podcastsubs_count() != list_count) {
		list_show(LIST_FOLLOWED, false);
	} else if (lit == WORD_TRENDING && online) {
		catalogue_ask(&trending, false);
	}
}

static void open_search_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		switch_screen(search_screen);
	}
}

static void wifi_row_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		switch_screen(wifisettings_screen);
	}
}

// The name of the episode in the player has its colour by hand.
static void repaint(void) {
	if (lit == WORD_CONTINUE && gui_card_available()) {
		refresh_listening();
	}
}

static void build_page(gui_config_t *cfg) {
	lv_obj_set_scrollable(podcast_screen, false); // or a page swiped right takes its heading along
	lv_obj_add_style(podcast_screen, &theme_style_screen, 0);
	pivothead_build(&head, podcast_screen, cfg, "podcasts", cfg->screen_width - cfg->padding - METROLIST_BUTTON);
	pivothead_set_heading(&head, "podcasts");
	player_sheet_attach_drag(head.heading, true);
	for (int i = 0; i < WORDS; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
	}
	search_btn = metrolist_button(podcast_screen, cfg, 0, &icon_search, open_search_cb);

	build_continue();
	build_list();

	offline_body = settingsrow_body(podcast_screen, cfg, page_top);
	settingsrow_line(offline_body, tr("enable_wi_fi_first"));
	settingsrow_add(offline_body, "wi_fi_settings", NULL, wifi_row_cb, NULL);
	player_sheet_attach_drag(offline_body, true);
	pivothead_swipe(offline_body, turn);

	nothing_panel = gridpage_empty_panel(podcast_screen, cfg, &icon_podcast_list, "sd_card_missing", NULL);
	lv_obj_set_y(nothing_panel, page_top);
	lv_obj_set_height(nothing_panel, cfg->screen_height - page_top);
	switcher_attach_back_gesture(nothing_panel);
	player_sheet_attach_drag(nothing_panel, true);
	pivothead_swipe(nothing_panel, turn);

	switcher_attach_back_gesture(podcast_screen);
	player_sheet_attach_drag(podcast_screen, true);
	theme_register_refresh(repaint);
	lv_obj_add_event_cb(podcast_screen, page_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(podcast_screen, page_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

// ---------------------------------------------------------------------------
// the podcast settings
//
// One page, with the two skip amounts. SEPARATE from the audiobooks' ones and
// not a link to their page: the two are alike but are not listened to the same
// way, and wanting -10/+30 on a podcast and -30/+10 on a book must not be a
// choice between them. See podcast.h.
// ---------------------------------------------------------------------------

#define SKIP_CHOICES 3

static lv_obj_t *skip_back_choice[SKIP_CHOICES];
static lv_obj_t *skip_forward_choice[SKIP_CHOICES];
static const int SKIP_VALUES[SKIP_CHOICES] = {PODCAST_SKIP_SHORT, PODCAST_SKIP_LONG, PODCAST_SKIP_HUGE};

static void refresh_skip_buttons(void) {
	int back = podcast_skip_back();
	int forward = podcast_skip_forward();
	for (int i = 0; i < SKIP_CHOICES; i++) {
		settingsrow_pill_active(skip_back_choice[i], SKIP_VALUES[i] == back);
		settingsrow_pill_active(skip_forward_choice[i], SKIP_VALUES[i] == forward);
	}
}

static void pick_skip_back_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	podcast_set_skip_back((int)(intptr_t)lv_event_get_user_data(e));
	refresh_skip_buttons();
	player_refresh_now_playing(); // the button it names changes its glyph
}

static void pick_skip_forward_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	podcast_set_skip_forward((int)(intptr_t)lv_event_get_user_data(e));
	refresh_skip_buttons();
	player_refresh_now_playing();
}

static lv_obj_t *make_skip_row(lv_obj_t *parent, const char *title) {
	lv_obj_t *choices;
	settingsrow_pills(parent, title, &choices);
	return choices;
}

static void settings_loaded_cb(lv_event_t *e) {
	(void)e;
	refresh_skip_buttons();
}

// The two skip buttons, on a page of their own. Same arrangement as the
// audiobooks': the settings page lists what the section does, and how the two
// side buttons are laid out is one thing among those rather than the first
// thing anybody reads.
static lv_obj_t *controls_screen;

static void build_controls_page(gui_config_t *cfg) {
	controls_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(controls_screen, cfg, "change_controls");

	lv_obj_t *back_row = make_skip_row(container, "back_button");
	skip_back_choice[0] = settingsrow_pill(back_row, "-10", PODCAST_SKIP_SHORT, pick_skip_back_cb);
	skip_back_choice[1] = settingsrow_pill(back_row, "-30", PODCAST_SKIP_LONG, pick_skip_back_cb);
	skip_back_choice[2] = settingsrow_pill(back_row, "-60", PODCAST_SKIP_HUGE, pick_skip_back_cb);

	lv_obj_t *forward_row = make_skip_row(container, "forward_button");
	skip_forward_choice[0] = settingsrow_pill(forward_row, "+10", PODCAST_SKIP_SHORT, pick_skip_forward_cb);
	skip_forward_choice[1] = settingsrow_pill(forward_row, "+30", PODCAST_SKIP_LONG, pick_skip_forward_cb);
	skip_forward_choice[2] = settingsrow_pill(forward_row, "+60", PODCAST_SKIP_HUGE, pick_skip_forward_cb);

	refresh_skip_buttons();
	theme_register_refresh(refresh_skip_buttons);
	lv_obj_add_event_cb(controls_screen, settings_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	switcher_attach_back_gesture(controls_screen);
}

static lv_obj_t *stop_episode_switch;
static settingsrow_duration_t sleep_row;
static lv_obj_t *order_pill[2];
static lv_obj_t *margin_pill[3];
static const int MARGIN_VALUES[3] = {30, 60, 120};

static void refresh_settings_rows(void) {
	if (stop_episode_switch) {
		if (podcast_stop_at_episode_end()) {
			lv_obj_add_state(stop_episode_switch, LV_STATE_CHECKED);
		} else {
			lv_obj_remove_state(stop_episode_switch, LV_STATE_CHECKED);
		}
	}
	// The control centre switches this timer too, so the switch and the
	// wheels are read again rather than trusted from the last visit.
	settingsrow_duration_set_minutes(&sleep_row, sleeptimer_minutes(SLEEPTIMER_PODCAST));
	settingsrow_duration_expanded(&sleep_row, sleeptimer_enabled(SLEEPTIMER_PODCAST));
	bool oldest = podcastcard_oldest_first();
	settingsrow_pill_active(order_pill[0], !oldest);
	settingsrow_pill_active(order_pill[1], oldest);
	int margin = podcaststate_margin();
	for (int i = 0; i < 3; i++) {
		settingsrow_pill_active(margin_pill[i], MARGIN_VALUES[i] == margin);
	}
}

static void order_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	podcastcard_set_oldest_first((int)(intptr_t)lv_event_get_user_data(e) != 0);
	refresh_settings_rows();
}

static void margin_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	podcaststate_set_margin((int)(intptr_t)lv_event_get_user_data(e));
	refresh_settings_rows();
}

static void import_opml_row_cb(lv_event_t *e) {
	(void)e;
	podcastopml_open_import();
}

static void export_opml_cb(lv_event_t *e) {
	(void)e;
	podcastopml_export();
}

static void settings_rows_loaded_cb(lv_event_t *e) {
	(void)e;
	refresh_settings_rows();
}

// Come back to after the page has had them.
static void settings_screen_loaded_cb(lv_event_t *e) {
	metrolist_place(settings_body, g_cfg, settings_screen, settingsrow_content_top(g_cfg));
	lv_obj_set_hidden(settings_body, false);
	settings_rows_loaded_cb(e);
}

static void stop_episode_cb(lv_event_t *e) {
	podcast_set_stop_at_episode_end(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void sleep_toggle_cb(lv_event_t *e) {
	(void)e;
	sleeptimer_set_enabled(SLEEPTIMER_PODCAST, lv_obj_has_state(sleep_row.toggle, LV_STATE_CHECKED));
	refresh_settings_rows();
}

static void sleep_wheel_cb(lv_event_t *e) {
	(void)e;
	sleeptimer_set_minutes(SLEEPTIMER_PODCAST, settingsrow_duration_minutes(&sleep_row));
}

static void build_settings_page(gui_config_t *cfg) {
	build_controls_page(cfg);

	lv_obj_t *container = settings_body = settingsrow_body(podcast_screen, cfg, page_top);
	pivothead_swipe(container, turn);
	settingsrow_add(container, "change_controls", NULL, switch_screen_cb, controls_screen);
	settingsrow_toggle(container, "podcast_stop_at_end_of_episode", &stop_episode_switch, stop_episode_cb);
	// Its own, and not the music one: a stretch set for falling asleep to a
	// podcast should not be counting down over an album the next morning.
	settingsrow_toggle_duration(container, "sleep_timer", sleep_toggle_cb, sleep_wheel_cb, &sleep_row);
	settingsrow_duration_set_minutes(&sleep_row, sleeptimer_minutes(SLEEPTIMER_PODCAST));

	// The subscriptions, in and out of other apps.
	settingsrow_add(container, "podcast_opml_import", NULL, import_opml_row_cb, NULL);
	settingsrow_action(container, "podcast_opml_export", export_opml_cb, NULL);

	// The podcasts on the card.
	lv_obj_t *pills = NULL;
	settingsrow_pills(container, "podcast_episode_order", &pills);
	order_pill[0] = settingsrow_pill(pills, "podcast_order_newest", 0, order_cb);
	order_pill[1] = settingsrow_pill(pills, "podcast_order_oldest", 1, order_cb);
	settingsrow_pills(container, "podcast_mark_heard_at", &pills);
	margin_pill[0] = settingsrow_pill_text(pills, "30 s", 30, margin_cb);
	margin_pill[1] = settingsrow_pill_text(pills, "60 s", 60, margin_cb);
	margin_pill[2] = settingsrow_pill_text(pills, "2 min", 120, margin_cb);

	refresh_settings_rows();
	theme_register_refresh(refresh_settings_rows);
	// When the control centre switches the timer with the page under it.
	lv_obj_add_event_cb(podcast_screen, settings_rows_loaded_cb, LV_EVENT_REFRESH, NULL);

	settings_screen = lv_obj_create(NULL);
	lv_obj_add_style(settings_screen, &theme_style_screen, 0);
	settingsrow_title(settings_screen, cfg, "podcast_settings");
	lv_obj_add_event_cb(settings_screen, settings_screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(settings_screen, settings_rows_loaded_cb, LV_EVENT_REFRESH, NULL);
	switcher_attach_back_gesture(settings_screen);
}

// ---------------------------------------------------------------------------
// from outside
// ---------------------------------------------------------------------------

// A screen of their own and not the page, which may be what to go back to.
lv_obj_t *podcastpage_settings_screen(void) {
	if (lv_screen_active() == podcast_screen && lit == WORD_SETTINGS) {
		return podcast_screen;
	}
	metrolist_place(settings_body, g_cfg, settings_screen, settingsrow_content_top(g_cfg));
	lv_obj_set_hidden(settings_body, false);
	return settings_screen;
}

void podcastpage_open(void) {
	catalogue_forget(&trending); // the chart of today
	online = network_up();
	int word = !gui_card_available() || refresh_listening() ? WORD_CONTINUE : online ? WORD_FOLLOWED : WORD_CARD;
	lit = -1; // from its top
	lv_obj_scroll_to_y(continue_list, 0, LV_ANIM_OFF);
	show_word(word, false);
	just_opened = true;
	switch_screen(podcast_screen);
}

void podcastpage_open_followed(void) {
	show_word(WORD_FOLLOWED, false);
	just_opened = true;
	switch_screen_return_to(podcast_screen);
}

// ---------------------------------------------------------------------------
// the feed addresses and episode counts of followed podcasts
//
// Asked of the catalogue once per run, in the background, the first time the
// page opens with a network: one request per podcast missing either. The
// player's star follows with neither, and a list kept before they were has
// none at all.
// ---------------------------------------------------------------------------

static bool backfill_done;

static void backfill_apply_cb(void *user) {
	podcast_feed_t *feed = user;
	podcastsubs_update(feed);
	free(feed);
}

// The followed list on screen takes the counts and authors in at the end, all
// at once.
static void backfill_finished_cb(void *user) {
	(void)user;
	if (list_kind == LIST_FOLLOWED && lit == WORD_FOLLOWED) {
		list_show(LIST_FOLLOWED, false);
	}
}

static void *backfill_main(void *arg) {
	long long *ids = arg;
	thread_be_background("podcast urls");
	bool any = false;
	for (int i = 0; ids[i] > 0; i++) {
		podcast_feed_t *feed = calloc(1, sizeof(*feed));
		if (!feed) {
			break;
		}
		if (!podcast_feed(ids[i], feed) || (!feed->url[0] && feed->episode_count <= 0)) {
			free(feed);
			continue;
		}
		feed->id = ids[i];
		if (gui_post(backfill_apply_cb, feed)) {
			any = true;
		} else {
			free(feed);
		}
	}
	free(ids);
	if (any) {
		gui_post(backfill_finished_cb, NULL);
	}
	return NULL;
}

static void backfill_start(void) {
	if (backfill_done || !online) {
		return;
	}
	backfill_done = true;
	long long *ids = calloc(PODCASTSUBS_MAX + 1, sizeof(*ids));
	if (!ids) {
		return;
	}
	int n = podcastsubs_missing_details(ids, PODCASTSUBS_MAX);
	if (n == 0) {
		free(ids);
		return;
	}
	pthread_t thread;
	if (pthread_create(&thread, NULL, backfill_main, ids) == 0) {
		pthread_detach(thread);
	} else {
		free(ids);
	}
}

bool podcastpage_open_feed(long long feed_id, const char *title) {
	if (feed_id <= 0) {
		return false;
	}
	// Arriving from the player's "Show podcast", only the id and the name are
	// known: the page asks the catalogue for the rest.
	podcast_feed_t feed;
	memset(&feed, 0, sizeof(feed));
	feed.id = feed_id;
	snprintf(feed.title, sizeof(feed.title), "%s", title && title[0] ? title : tr("podcasts"));
	podcastcard_open_feed(&feed);
	return true;
}

// Once a second: protects from pruning the episodes the queue still has ahead,
// and clears the waiting flag when the queue has moved on to something that is
// not a podcast.
static void queue_watch_cb(lv_timer_t *timer) {
	(void)timer;
	// A queue that is a library list holds no cache files, and walking it here
	// would be a database read per entry, once a second, for nothing. The
	// bookkeeping below still runs: a download already in flight keeps the
	// radio awake whether or not the queue moved off it.
	bool library_queue = playlist_is_library_backed();
	if (library_queue) {
		podcastcache_set_protected(NULL, 0);
		waiting_for_episode = false;
	}

	int count = playlist_count();
	int current = playlist_current_index();

	static char queued[PODCASTCACHE_PROTECTED_MAX][512];
	static const char *queued_ptr[PODCASTCACHE_PROTECTED_MAX];
	int protect = 0;
	for (int i = current; !library_queue && i >= 0 && i < count && protect < PODCASTCACHE_PROTECTED_MAX; i++) {
		if (playlist_path_at(i, queued[protect], sizeof(queued[0]))) {
			queued_ptr[protect] = queued[protect];
			protect++;
		}
	}
	if (!library_queue) {
		podcastcache_set_protected(queued_ptr, protect);
	}

	if (waiting_for_episode) {
		char wanted[512];
		if (current < 0 || !playlist_path_at(current, wanted, sizeof(wanted)) || !podcastcache_owns(wanted)) {
			waiting_for_episode = false;
		}
	}

	// Nothing further is asked of the network while the Wi-Fi transfer is on:
	// the episode would land on a card a server outside this process is
	// writing, and the wait it feeds is a wait to start playing, which is what
	// switching the transfer on put a stop to. The queued files stay protected
	// above either way -- they are still the queue.
	pthread_mutex_lock(&fetch_lock);
	if (wifitransfer_get_enabled()) {
		waiting_for_episode = false;
		fetch_want_id = 0;
	}
	bool downloading = fetch_want_id != 0;
	pthread_mutex_unlock(&fetch_lock);
	// The request is over and playback has not started: either the episode is
	// here and the message saying so was lost, or it could not be fetched. A
	// wait left standing keeps the Wi-Fi awake for good.
	if (waiting_for_episode && !downloading) {
		resume_if_waiting_async(NULL);
		if (waiting_for_episode) {
			waiting_for_episode = false;
			toast_error(tr("podcast_download_failed"));
		}
	}
	podcastcache_set_network_wanted(downloading || waiting_for_episode);
}

void podcastpage_init(gui_config_t *cfg) {
	for (int i = 0; i < ROW_ART_SLOTS; i++) {
		slot_owner[i] = -1;
	}
	for (int i = 0; i < ROW_POOL; i++) {
		card_slot_entry[i] = -1;
	}
	for (int i = 0; i < PODCAST_FEEDS_MAX; i++) {
		row_image_source[i] = -1;
	}

	g_cfg = cfg;
	page_top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;
	build_page(cfg);
	build_search_page(cfg);
	build_settings_page(cfg);
	podcastcard_init(cfg);
	podcastopml_init(cfg);
	dl_build(cfg);
	build_busy_layer();
	podcastcache_set_slow_start_cb(NULL);

	device_state_add_prepare_cb(podcastpage_prepare_track);
	fetch_start_thread();

	lv_timer_create(queue_watch_cb, 1000, NULL);
	pagetimer_bind(lv_timer_create(watch_cb, 1000, NULL), podcast_screen, found_screen);
	art_drop_timer = lv_timer_create(art_drop_cb, ART_DROP_DELAY_MS, NULL);
	lv_timer_pause(art_drop_timer);
	art_timer = lv_timer_create(art_poll_cb, 120, NULL);
	lv_timer_pause(art_timer);
	streamart_set_root(storage_sd_root());

	podcastcache_set_root(storage_sd_root());
	podcastsubs_set_root(storage_sd_root());
}
