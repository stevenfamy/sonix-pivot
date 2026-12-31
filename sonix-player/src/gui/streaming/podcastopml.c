#include "podcastopml.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pagetimer.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/gui/streaming/podcastpage.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/system.h"
#include "src/system/net/wifi.h"
#include "src/system/streaming/opml.h"
#include "src/system/streaming/podcast.h"
#include "src/system/streaming/podcastdl.h"
#include "src/system/streaming/podcastrss.h"
#include "src/system/streaming/podcastsubs.h"

#define ROW_HEIGHT 76
#define ROW_PITCH (ROW_HEIGHT + 8)
#define ROW_POOL 10 // what fits on the page, and one of overdraw at either end
#define TICK_WIDTH 52
#define BUTTON_HEIGHT 64
#define EXPORT_NAME "Sonix.opml"

static gui_config_t *g_cfg;
static int page_top; // where the feeds start, under the words
static int row_width;

static lv_obj_t *files_screen;
static pivothead_t files_head;
static lv_obj_t *files_list;
static lv_obj_t *files_body;
static lv_obj_t *files_empty;
static lv_obj_t *offline_body;	// in place of the files without a network
static lv_obj_t *nothing_panel; // and without a card
static bool online;
static bool card;

static char files[OPML_MAX_FILES][512];
static int file_count;
static char chosen_file[512];

static bool network_up(void) {
#ifdef HOST_BUILD
	// A file in the simulator's folder takes the network away.
	return access("nowifi", F_OK) != 0;
#else
	wifi_status_t status;
	wifi_get_status(&status);
	return status.state == WIFI_STATE_CONNECTED && status.ip[0] != '\0';
#endif
}

// ---------------------------------------------------------------------------
// the feeds of the chosen file, and where each one stands
//
// Each is under one of three words. What follows a feed moves it from "found"
// to "followed", so the page is its own report of what the import did.
// ---------------------------------------------------------------------------

enum { WORD_FOLLOWED, WORD_FOUND, WORD_MISSING, WORDS };
static const char *const WORD_TAGS[WORDS] = {"podcast_pill_followed", "podcast_opml_word_found", "podcast_opml_word_missing"};

typedef enum {
	FEED_LOOKING,  // under no word yet
	FEED_FOUND,	   // in the catalogue or read from the feed, and not followed yet
	FEED_ALREADY,  // followed before the import
	FEED_FOLLOWED, // followed by it
	FEED_MISSING,  // the catalogue does not have it
	FEED_FAILED,   // the catalogue could not be asked
} feed_state_t;

typedef struct {
	opml_feed_t source;
	podcast_feed_t found;
	feed_state_t state;
	bool from_feed; // not in the catalogue: read from the feed itself
	bool ticked;
	bool refused; // the list of followed podcasts was full
} feed_t;

typedef struct {
	lv_obj_t *button;
	lv_obj_t *name;
	lv_obj_t *line;
	lv_obj_t *tick;
	int index; // into shown[]
} row_t;

static feed_t *feeds;
static int feed_count;
static int looked_at;
static const char *unread; // why there are no feeds

static bool reported; // something has been followed, or there was no room for it
static int added;
static int refused; // the list of followed podcasts was full

static lv_obj_t *feeds_screen;
static pivothead_t head;
static int lit = WORD_FOUND;
static lv_obj_t *feeds_list;
static lv_obj_t *feeds_body;
static lv_obj_t *feeds_empty;
static lv_obj_t *top; // scrolls with the rows
static lv_obj_t *top_name;
static lv_obj_t *top_line;
static lv_obj_t *top_bar;
static lv_obj_t *button;
static row_t rows[ROW_POOL];

static int shown[OPML_MAX_FEEDS]; // the feeds under the lit word, in the file's order
static int shown_count;

// Bumped whenever the list is replaced or left: a lookup still running for the
// old one sees it and stops.
static pthread_mutex_t lookup_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned lookup_generation;

static int state_word(feed_state_t state) {
	switch (state) {
	case FEED_FOUND:
		return WORD_FOUND;
	case FEED_ALREADY:
	case FEED_FOLLOWED:
		return WORD_FOLLOWED;
	case FEED_MISSING:
	case FEED_FAILED:
		return WORD_MISSING;
	default:
		return -1;
	}
}

static int count_state(feed_state_t state) {
	int n = 0;
	for (int i = 0; i < feed_count; i++) {
		n += feeds[i].state == state;
	}
	return n;
}

static int count_ticked(void) {
	int n = 0;
	for (int i = 0; i < feed_count; i++) {
		n += feeds[i].state == FEED_FOUND && feeds[i].ticked;
	}
	return n;
}

// Where on the card the file is: "Podcast/My podcasts.opml".
static const char *card_path(const char *path) {
	const char *root = storage_sd_root();
	size_t n = root ? strlen(root) : 0;
	return n && strncmp(path, root, n) == 0 && path[n] == '/' ? path + n + 1 : path;
}

// ---------------------------------------------------------------------------
// the rows
// ---------------------------------------------------------------------------

static void row_line(const feed_t *f, char *out, size_t size) {
	const char *tag = f->state == FEED_ALREADY	 ? "podcast_opml_already"
					  : f->state == FEED_MISSING ? "podcast_opml_missing"
					  : f->state == FEED_FAILED	 ? "podcast_opml_failed"
					  : f->from_feed			 ? "podcast_opml_from_feed"
												 : "podcast_opml_found";
	if ((f->state == FEED_FOUND || f->state == FEED_FOLLOWED) && !f->from_feed && f->found.author[0]) {
		snprintf(out, size, "%s", f->found.author);
	} else {
		metro_lower(tr(tag), out, size);
	}
}

static void row_bind(row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	row->index = index;
	bool there = index >= 0 && index < shown_count;
	lv_obj_set_hidden(row->button, !there);
	if (!there) {
		return;
	}
	const feed_t *f = &feeds[shown[index]];
	bool ticked = f->state == FEED_FOLLOWED || (f->state == FEED_FOUND && f->ticked);
	lv_obj_set_y(row->button, index * ROW_PITCH);
	metrolist_name(row->name, f->source.title, row_width - METROLIST_GAP - TICK_WIDTH, 1);
	lv_obj_set_style_text_color(row->name, ticked ? theme()->text_primary : theme()->text_secondary, 0);
	char line[PODCAST_AUTHOR_MAX + 1];
	row_line(f, line, sizeof(line));
	lv_label_set_text(row->line, line);
	// Not hidden: the name keeps its width when the tick goes.
	lv_obj_set_style_image_opa(row->tick, ticked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
	lv_obj_set_style_image_recolor(row->tick, theme()->accent, 0);
}

static void rows_window(void) {
	int first = (lv_obj_get_scroll_y(feeds_list) - lv_obj_get_y(feeds_body)) / ROW_PITCH - 1;
	first = LV_MAX(LV_MIN(first, shown_count - ROW_POOL), 0);
	for (int i = first; i < first + ROW_POOL; i++) {
		row_bind(&rows[i % ROW_POOL], i < shown_count ? i : -1);
	}
}

static void feeds_scrolled_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		rows_window();
	}
}

// ---------------------------------------------------------------------------
// what stands over the rows, and the button under them
// ---------------------------------------------------------------------------

// " · left out: 2"
static void report_add(char *out, size_t size, const char *tag, int count) {
	if (count <= 0) {
		return;
	}
	char lower[128];
	metro_lower(tr(tag), lower, sizeof(lower));
	size_t len = strlen(out);
	snprintf(out + len, size - len, "%s%s: %d", len ? " \xC2\xB7 " : "", lower, count);
}

static void top_paint(void) {
	bool looking = looked_at < feed_count;
	char text[900] = "", raw[256];

	lv_obj_set_hidden(top_name, !reported);
	snprintf(raw, sizeof(raw), tr(added == 1 ? "podcast_opml_followed_one" : "podcast_opml_followed_n"), added);
	metro_lower(raw, text, sizeof(text));
	lv_label_set_text(top_name, text);

	text[0] = '\0';
	if (looking) {
		snprintf(raw, sizeof(raw), tr("podcast_opml_looking_count"), looked_at, feed_count);
		metro_lower(raw, text, sizeof(text));
	} else if (reported) {
		report_add(text, sizeof(text), "podcast_opml_result_already", count_state(FEED_ALREADY));
		report_add(text, sizeof(text), "podcast_opml_result_missing", count_state(FEED_MISSING));
		report_add(text, sizeof(text), "podcast_opml_result_failed", count_state(FEED_FAILED));
		// Not the ones found since, still ticked, nor those there was no room for.
		int left_out = 0;
		for (int i = 0; i < feed_count; i++) {
			left_out += feeds[i].state == FEED_FOUND && !feeds[i].ticked && !feeds[i].refused;
		}
		report_add(text, sizeof(text), "podcast_opml_result_skipped", left_out);
	} else {
		snprintf(text, sizeof(text), tr("podcast_opml_place_count"), card_path(chosen_file), feed_count);
	}
	if (refused) {
		size_t len = strlen(text);
		snprintf(raw, sizeof(raw), tr("podcast_opml_list_full"), refused, PODCASTSUBS_MAX);
		snprintf(text + len, sizeof(text) - len, "%s%s", len ? "\n" : "", raw);
	}
	// A path may be long and is cut; a report is not.
	const lv_font_t *font = fonts_metro(false);
	lv_obj_set_style_max_height(top_line, reported ? LV_COORD_MAX : 2 * lv_font_get_line_height(font), 0);
	lv_label_set_text(top_line, text);

	metrolist_bar_set(top_bar, looked_at, feed_count);
	// Its room stays, or the rows would jump when the last answer is in.
	lv_obj_set_style_opa(top_bar, looking ? LV_OPA_COVER : LV_OPA_TRANSP, 0);

	lv_obj_update_layout(top);
	int height = lv_obj_get_height(top);
	lv_obj_set_y(feeds_body, height);
	lv_obj_set_y(feeds_empty, height);
}

static void empty_paint(void) {
	bool looking = looked_at < feed_count;
	lv_obj_set_hidden(feeds_empty, shown_count > 0 || looking);
	if (unread) {
		lv_label_set_text(feeds_empty, tr(unread));
	} else if (lit == WORD_FOUND) {
		char raw[128], text[128];
		snprintf(raw, sizeof(raw), tr("podcast_opml_to_follow"), 0, feed_count);
		metro_lower(raw, text, sizeof(text));
		lv_label_set_text(feeds_empty, text);
	} else {
		char text[128];
		metro_lower(tr(lit == WORD_FOLLOWED ? "podcast_opml_already" : "podcast_opml_missing"), text, sizeof(text));
		lv_label_set_text_fmt(feeds_empty, "%s: 0", text);
	}
}

// Follows what is ticked. With nothing left to follow it leads to the podcasts.
static void button_paint(void) {
	int ticked = count_ticked();
	bool open = ticked == 0 && count_state(FEED_FOLLOWED) + count_state(FEED_ALREADY) > 0 &&
				(reported || looked_at == feed_count);
	bool there = ticked > 0 || open;
	char raw[128], text[128];
	snprintf(raw, sizeof(raw),
			 tr(open		  ? "podcast_opml_open_followed"
				: ticked == 1 ? "podcast_opml_follow_one"
							  : "podcast_opml_follow_n"),
			 ticked);
	metro_lower(raw, text, sizeof(text));
	lv_label_set_text(lv_obj_get_child(button, 0), text);
	lv_obj_set_hidden(button, !there);
	lv_obj_set_height(feeds_list, g_cfg->screen_height - page_top -
									  (there ? BUTTON_HEIGHT + SETTINGSROW_LEFT + g_cfg->padding : 0));
}

// Draws the feeds under the lit word again, from the row of `changed` on, or
// all of them for -1.
static void feeds_paint(int changed) {
	int from = changed < 0 ? 0 : OPML_MAX_FEEDS;
	shown_count = 0;
	for (int i = 0; i < feed_count; i++) {
		if (state_word(feeds[i].state) == lit) {
			if (i == changed) {
				from = shown_count;
			}
			shown[shown_count++] = i;
		}
	}
	for (int i = 0; i < ROW_POOL; i++) {
		if (rows[i].index < 0 || rows[i].index >= from) {
			rows[i].index = -2;
		}
	}
	top_paint();
	empty_paint();
	button_paint();
	metrolist_set_height(feeds_list, feeds_body, shown_count * ROW_PITCH);
	rows_window();
}

static void show_word(int word, bool slide) {
	lit = word;
	pivothead_light(&head, WORD_TAGS, word, slide);
	lv_obj_scroll_to_y(feeds_list, 0, LV_ANIM_OFF);
	feeds_paint(-1);
}

static bool turn(int step, bool now) {
	int to = lit + step;
	bool there = lv_screen_active() == feeds_screen && to >= 0 && to < WORDS;
	if (there && now) {
		show_word(to, true);
		pivothead_slide(feeds_list, (step > 0 ? 1 : -1) * lv_obj_get_width(feeds_list) / 3);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	int word = (int)(intptr_t)lv_event_get_user_data(e);
	if (!metrolist_dragged() && word != lit) {
		turn(word - lit, true);
	}
}

static void feed_clicked_cb(lv_event_t *e) {
	const row_t *row = lv_event_get_user_data(e);
	if (metrolist_dragged() || row->index < 0 || row->index >= shown_count) {
		return;
	}
	int i = shown[row->index];
	if (feeds[i].state == FEED_FOUND) {
		feeds[i].ticked = !feeds[i].ticked;
		feeds_paint(i);
	}
}

// ---------------------------------------------------------------------------
// asking the catalogue, one feed at a time
// ---------------------------------------------------------------------------

typedef struct {
	unsigned generation;
	int index;
	int result; // podcast_feed_by_url's answer, or 2 for a feed read directly
	podcast_feed_t found;
} answer_t;

static void answer_cb(void *user) {
	answer_t *a = user;
	pthread_mutex_lock(&lookup_lock);
	bool current = a->generation == lookup_generation;
	pthread_mutex_unlock(&lookup_lock);
	if (current && a->index >= 0 && a->index < feed_count) {
		feed_t *f = &feeds[a->index];
		if (a->result > 0) {
			f->found = a->found;
			f->from_feed = a->result == 2;
			f->state = podcastsubs_is_followed(a->found.id) ? FEED_ALREADY : FEED_FOUND;
			f->ticked = true;
		} else {
			f->state = a->result == 0 ? FEED_MISSING : FEED_FAILED;
		}
		looked_at++;
		feeds_paint(a->index);
	}
	free(a);
}

typedef struct {
	unsigned generation;
	int count;
	char (*urls)[PODCAST_FEED_URL_MAX];
	int *indexes;
} lookup_job_t;

static void *lookup_main(void *arg) {
	lookup_job_t *job = arg;
	thread_be_background("podcast opml");
	for (int i = 0; i < job->count; i++) {
		pthread_mutex_lock(&lookup_lock);
		bool stale = job->generation != lookup_generation;
		pthread_mutex_unlock(&lookup_lock);
		if (stale) {
			break;
		}
		answer_t *a = calloc(1, sizeof(*a));
		if (!a) {
			break;
		}
		a->generation = job->generation;
		a->index = job->indexes[i];
		a->result = podcast_feed_by_url(job->urls[i], &a->found);
		// Not in the catalogue, or the catalogue out of reach: the feed itself.
		if (a->result <= 0 && podcastrss_read_feed(job->urls[i], &a->found)) {
			a->result = 2;
		}
		while (!gui_post(answer_cb, a)) {
			usleep(50000); // the queue is full: a lost answer would stay "looking"
		}
	}
	free(job->urls);
	free(job->indexes);
	free(job);
	return NULL;
}

static void lookup_start(void) {
	lookup_job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	job->urls = calloc((size_t)(feed_count > 0 ? feed_count : 1), sizeof(*job->urls));
	job->indexes = calloc((size_t)(feed_count > 0 ? feed_count : 1), sizeof(int));
	if (!job->urls || !job->indexes) {
		free(job->urls);
		free(job->indexes);
		free(job);
		return;
	}
	for (int i = 0; i < feed_count; i++) {
		if (feeds[i].state != FEED_LOOKING) {
			continue;
		}
		snprintf(job->urls[job->count], PODCAST_FEED_URL_MAX, "%s", feeds[i].source.url);
		job->indexes[job->count] = i;
		job->count++;
	}
	pthread_mutex_lock(&lookup_lock);
	job->generation = lookup_generation;
	pthread_mutex_unlock(&lookup_lock);
	pthread_t thread;
	if (pthread_create(&thread, NULL, lookup_main, job) == 0) {
		pthread_detach(thread);
	} else {
		free(job->urls);
		free(job->indexes);
		free(job);
	}
}

static void lookup_stop(void) {
	pthread_mutex_lock(&lookup_lock);
	lookup_generation++;
	pthread_mutex_unlock(&lookup_lock);
}

// ---------------------------------------------------------------------------
// following
// ---------------------------------------------------------------------------

// The lookup goes on meanwhile: what it still finds can be followed after.
static void follow(int ticked) {
	podcast_feed_t *chosen = calloc((size_t)ticked, sizeof(*chosen));
	if (!chosen) {
		toast_error(tr("podcast_opml_failed"));
		return;
	}
	int n = 0;
	for (int i = 0; i < feed_count; i++) {
		const feed_t *f = &feeds[i];
		if (f->state != FEED_FOUND || !f->ticked) {
			continue;
		}
		chosen[n] = f->found;
		// The address the user subscribed with, when the catalogue had none of
		// its own to give.
		if (!chosen[n].url[0]) {
			snprintf(chosen[n].url, sizeof(chosen[n].url), "%s", f->source.url);
		}
		n++;
	}
	added += podcastsubs_follow_batch(chosen, n);
	free(chosen);

	reported = true;
	refused = 0;
	for (int i = 0; i < feed_count; i++) {
		feed_t *f = &feeds[i];
		f->refused = false;
		if (f->state != FEED_FOUND || !f->ticked) {
			continue;
		}
		if (podcastsubs_is_followed(f->found.id)) {
			f->state = FEED_FOLLOWED;
		} else {
			f->ticked = false;
			f->refused = true;
			refused++;
		}
	}
	show_word(WORD_FOLLOWED, true);
}

static void button_cb(lv_event_t *e) {
	(void)e;
	int ticked = count_ticked();
	if (ticked > 0) {
		follow(ticked);
	} else {
		podcastpage_open_followed();
	}
}

// ---------------------------------------------------------------------------
// opening a file
// ---------------------------------------------------------------------------

static void feeds_free(void) {
	lookup_stop();
	free(feeds);
	feeds = NULL;
	feed_count = 0;
	looked_at = 0;
	shown_count = 0;
	unread = NULL;
	reported = false;
	added = 0;
	refused = 0;
}

// Reads the chosen file, and says in `unread` why there is nothing in it.
static void feeds_read(void) {
	feeds_free();
	opml_feed_t *read = calloc(OPML_MAX_FEEDS, sizeof(*read));
	int n = read ? opml_read(chosen_file, read, OPML_MAX_FEEDS) : -1;
	if (n > 0) {
		feeds = calloc((size_t)n, sizeof(*feeds));
	}
	if (feeds) {
		for (int i = 0; i < n; i++) {
			feeds[i].source = read[i];
			// Followed already by this address: no need to ask.
			if (podcastsubs_is_followed_url(read[i].url)) {
				feeds[i].state = FEED_ALREADY;
				looked_at++;
			}
		}
		feed_count = n;
	} else {
		unread = n == 0 ? "podcast_opml_no_feeds" : "podcast_opml_unreadable";
	}
	free(read);
}

static void feeds_begin(void) {
	pivothead_set_heading(&head, "playlist_import"); // in the language of now
	show_word(feed_count > 0 && looked_at == feed_count ? WORD_FOLLOWED : WORD_FOUND, false);
	lookup_start();
}

static bool just_opened; // drawn by open_file(): not again once it is there

static void open_file(const char *path) {
	snprintf(chosen_file, sizeof(chosen_file), "%s", path);
	feeds_read();
	if (unread) {
		if (lv_screen_active() != files_screen) {
			switch_screen(files_screen);
		}
		confirm_notice(strrchr(path, '/') ? strrchr(path, '/') + 1 : path, unread);
		return;
	}
	feeds_begin();
	just_opened = true;
	switch_screen(feeds_screen);
}

static void feeds_loaded_cb(lv_event_t *e) {
	(void)e;
	if (!just_opened) {
		feeds_read();
		feeds_begin();
	}
	just_opened = false;
}

static void feeds_unloaded_cb(lv_event_t *e) {
	(void)e;
	just_opened = false;
	pivothead_slide(feeds_list, 0);
	feeds_free();
}

// ---------------------------------------------------------------------------
// the files, when there is not just the one
// ---------------------------------------------------------------------------

static void file_clicked_cb(lv_event_t *e) {
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	if (!metrolist_dragged() && i < file_count) {
		open_file(files[i]);
	}
}

static void files_fill(void) {
	online = network_up();
	card = gui_card_available();
	file_count = card ? opml_find_files(storage_sd_root(), files, OPML_MAX_FILES) : 0;
	pivothead_set_heading(&files_head, "playlist_import");
	if (card) {
		gridpage_show_empty(NULL, nothing_panel, false);
	} else {
		gridpage_show_no_card(NULL, nothing_panel, files_fill);
	}
	lv_obj_set_hidden(offline_body, online || file_count == 0);
	lv_obj_set_hidden(files_list, !card || (!online && file_count > 0));
	lv_label_set_text(files_empty, tr("podcast_opml_no_files"));
	lv_obj_set_hidden(files_empty, file_count > 0);

	lv_obj_clean(files_body);
	for (int i = 0; i < file_count; i++) {
		lv_obj_t *row = metrolist_row(files_body, ROW_HEIGHT, file_clicked_cb, (void *)(intptr_t)i);
		lv_obj_t *name, *line;
		metrolist_row_text(row, &name, &line);
		const char *path = card_path(files[i]);
		const char *slash = strrchr(path, '/');
		metrolist_name(name, slash ? slash + 1 : path, row_width, 1);
		if (slash) {
			lv_label_set_text_fmt(line, "%.*s", (int)(slash - path + 1), path);
		} else {
			char root[128];
			metro_lower(tr("podcast_card_root"), root, sizeof(root));
			lv_label_set_text(line, root);
		}
		lv_obj_set_y(row, i * ROW_PITCH);
		lv_obj_set_hidden(row, false);
	}
	metrolist_set_height(files_list, files_body, file_count * ROW_PITCH);
}

void podcastopml_open_import(void) {
	files_fill();
	if (file_count == 1 && online) {
		open_file(files[0]);
	} else {
		switch_screen(files_screen);
	}
}

static void files_loaded_cb(lv_event_t *e) {
	(void)e;
	files_fill();
}

// The Wi-Fi and the card come and go while the page is open.
static void watch_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == files_screen && (network_up() != online || gui_card_available() != card)) {
		files_fill();
	}
}

static void wifi_row_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		switch_screen(wifisettings_screen);
	}
}

// ---------------------------------------------------------------------------
// export
// ---------------------------------------------------------------------------

// The followed podcasts are written as they are on the card. Those followed
// before Sonix kept their feed's address are asked of the catalogue first,
// when it can be reached, one request each, with a busy toast meanwhile.
static bool export_busy;

static void export_write(void) {
	const char *root = podcastdl_root();
	if (!root[0]) {
		toast_error(tr("sd_card_missing"));
		return;
	}
	int total = podcastsubs_count();
	if (total == 0) {
		confirm_notice("podcast_opml_export", "podcast_none_followed");
		return;
	}
	podcast_feed_t *subs = calloc((size_t)total, sizeof(*subs));
	opml_feed_t *out = calloc((size_t)total, sizeof(*out));
	if (!subs || !out) {
		free(subs);
		free(out);
		toast_error(tr("podcast_opml_failed"));
		return;
	}
	total = podcastsubs_list(subs, total);
	int n = 0;
	for (int i = 0; i < total; i++) {
		if (!subs[i].url[0]) {
			continue;
		}
		snprintf(out[n].title, sizeof(out[n].title), "%s", subs[i].title);
		snprintf(out[n].url, sizeof(out[n].url), "%s", subs[i].url);
		n++;
	}
	free(subs);

	mkdir(root, 0777);
	char path[600];
	snprintf(path, sizeof(path), "%s/%s", root, EXPORT_NAME);
	bool ok = n > 0 && opml_write(path, out, n);
	free(out);
	if (n == 0) {
		confirm_notice("podcast_opml_export", "podcast_opml_export_no_urls");
		return;
	}
	if (!ok) {
		toast_error(tr("card_write_failed"));
		return;
	}
	char message[400];
	if (n == total && n == 1) {
		snprintf(message, sizeof(message), tr("podcast_opml_exported_one"), PODCASTDL_FOLDER "/" EXPORT_NAME);
	} else if (n == total) {
		snprintf(message, sizeof(message), tr("podcast_opml_exported"), n, PODCASTDL_FOLDER "/" EXPORT_NAME);
	} else {
		snprintf(message, sizeof(message), tr("podcast_opml_exported_some"), n, PODCASTDL_FOLDER "/" EXPORT_NAME,
				 total - n);
	}
	confirm_notice("podcast_opml_export", message);
}

typedef struct {
	long long id;
	char url[PODCAST_FEED_URL_MAX];
} export_url_t;

static void export_url_cb(void *user) {
	export_url_t *u = user;
	podcastsubs_set_url(u->id, u->url);
	free(u);
}

static void export_done_cb(void *user) {
	(void)user;
	export_busy = false;
	toast_busy_end();
	export_write();
}

static void *export_lookup_main(void *arg) {
	long long *ids = arg;
	thread_be_background("opml export");
	for (int i = 0; ids[i] > 0; i++) {
		podcast_feed_t feed;
		if (!podcast_feed(ids[i], &feed) || !feed.url[0]) {
			continue;
		}
		export_url_t *u = calloc(1, sizeof(*u));
		if (!u) {
			break;
		}
		u->id = ids[i];
		snprintf(u->url, sizeof(u->url), "%s", feed.url);
		while (!gui_post(export_url_cb, u)) {
			usleep(50000);
		}
	}
	free(ids);
	// After the addresses: the posts are taken in the order they were made.
	while (!gui_post(export_done_cb, NULL)) {
		usleep(50000); // it is what ends the busy toast
	}
	return NULL;
}

void podcastopml_export(void) {
	if (export_busy) {
		return;
	}
	if (podcastdl_root()[0] && podcastsubs_count() > 0 && network_up()) {
		long long *ids = calloc(PODCASTSUBS_MAX + 1, sizeof(*ids));
		if (ids && podcastsubs_missing_urls(ids, PODCASTSUBS_MAX) > 0) {
			pthread_t thread;
			if (pthread_create(&thread, NULL, export_lookup_main, ids) == 0) {
				pthread_detach(thread);
				export_busy = true;
				toast_busy("loading");
				return;
			}
		}
		free(ids);
	}
	export_write();
}

// ---------------------------------------------------------------------------
// building
// ---------------------------------------------------------------------------

static lv_obj_t *build_screen(pivothead_t *heading) {
	lv_obj_t *screen = lv_obj_create(NULL);
	lv_obj_set_scrollable(screen, false); // or a page swiped right takes its heading along
	lv_obj_add_style(screen, &theme_style_screen, 0);
	pivothead_build(heading, screen, g_cfg, NULL, g_cfg->screen_width - g_cfg->padding);
	player_sheet_attach_drag(heading->heading, true);
	return screen;
}

static void build_files(void) {
	files_screen = build_screen(&files_head);
	// Level with the words of the page a file leads to.
	int files_top = page_top - PIVOTHEAD_HEIGHT + 40;
	files_list = metrolist_create(files_screen, g_cfg, files_top, NULL, NULL, &files_body, &files_empty);

	offline_body = settingsrow_body(files_screen, g_cfg, files_top);
	settingsrow_line(offline_body, tr("enable_wi_fi_first"));
	settingsrow_add(offline_body, "wi_fi_settings", NULL, wifi_row_cb, NULL);
	player_sheet_attach_drag(offline_body, true);

	nothing_panel = gridpage_empty_panel(files_screen, g_cfg, &icon_podcast_list, "sd_card_missing", NULL);
	lv_obj_set_y(nothing_panel, files_top);
	lv_obj_set_height(nothing_panel, g_cfg->screen_height - files_top);
	switcher_attach_back_gesture(nothing_panel);
	player_sheet_attach_drag(nothing_panel, true);

	lv_obj_add_event_cb(files_screen, files_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	pagetimer_bind(lv_timer_create(watch_cb, 1000, NULL), files_screen, NULL);
}

static void build_feeds(void) {
	feeds_screen = build_screen(&head);
	for (int i = 0; i < WORDS; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
	}
	feeds_list = metrolist_create(feeds_screen, g_cfg, page_top, turn, feeds_scrolled_cb, &feeds_body, &feeds_empty);

	top = lv_obj_create(feeds_list);
	lv_obj_remove_style_all(top);
	lv_obj_set_size(top, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_pad_bottom(top, 10, 0);
	lv_obj_set_flex_flow(top, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_clickable(top, false); // the list's own press
	top_name = lv_label_create(top);
	lv_label_set_long_mode(top_name, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(top_name, lv_pct(100));
	lv_obj_add_style(top_name, &theme_style_text, 0);
	lv_obj_set_style_text_font(top_name, fonts_metro_row(), 0);
	top_line = lv_label_create(top);
	lv_label_set_long_mode(top_line, LV_LABEL_LONG_DOT);
	lv_obj_set_width(top_line, lv_pct(100));
	lv_obj_add_style(top_line, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(top_line, fonts_metro(false), 0);
	top_bar = metrolist_row_bar(top_line);

	for (int i = 0; i < ROW_POOL; i++) {
		row_t *row = &rows[i];
		row->button = metrolist_row(feeds_body, ROW_HEIGHT, feed_clicked_cb, row);
		metrolist_row_text(row->button, &row->name, &row->line);
		row->tick = lv_image_create(row->button);
		lv_image_set_src(row->tick, &icon_check);
		lv_obj_set_width(row->tick, TICK_WIDTH);
		lv_image_set_inner_align(row->tick, LV_IMAGE_ALIGN_CENTER);
		lv_obj_add_style(row->tick, &theme_style_icon, 0);
		row->index = -1;
	}

	button = dialog_button(feeds_screen, "", true, button_cb, NULL);
	lv_obj_set_size(button, row_width, BUTTON_HEIGHT);
	lv_obj_align(button, LV_ALIGN_BOTTOM_MID, 0, -SETTINGSROW_LEFT);

	lv_obj_add_event_cb(feeds_screen, feeds_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(feeds_screen, feeds_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

void podcastopml_init(gui_config_t *cfg) {
	g_cfg = cfg;
	page_top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;
	build_files();
	build_feeds();
}
