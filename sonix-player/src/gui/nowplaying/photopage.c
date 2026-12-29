#include "photopage.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/nowplaying/artistphoto.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/screensaver.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/utils.h"
#include "src/system/playback/device_state.h"

lv_obj_t *photopage_screen;

#define BODY_UP 72 // the heading has no words under it
#define TILE_GAP 10
#define TILE_BORDER 5
#define BUSY_WAITS 3 // of a few seconds each, for a busy MusicBrainz, with somebody looking on

static pivothead_t head;
static lv_obj_t *body, *artist_line, *status_line, *grid;
static int tile_size;

static char artist[256], track[512];
static artistphoto_options_t options;
static cover_image_t shots[ARTISTPHOTO_OPTIONS]; // behind the tiles
static bool choosing;							 // one is on its way

// The visit. What a thread brings from an earlier one is thrown away.
static atomic_uint visit;

typedef struct {
	unsigned visit;
	char artist[256], track[512];
	int waits;
	artistphoto_options_t options;
	int index;			// of the picture, or the choice
	cover_image_t shot; // that picture
	bool ok;
} job_t;

static void tile_clicked_cb(lv_event_t *e);

static lv_obj_t *add_tile(int index) {
	lv_obj_t *tile = lv_button_create(grid);
	lv_obj_remove_style_all(tile);
	lv_obj_set_size(tile, tile_size, tile_size);
	lv_obj_set_style_bg_color(tile, lv_color_hex(0x1e1e1e), 0);
	lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
	lv_obj_set_style_opa(tile, LV_OPA_50, LV_STATE_PRESSED);
	if (index == options.chosen) {
		lv_obj_set_style_border_color(tile, theme()->accent, 0);
		lv_obj_set_style_border_width(tile, TILE_BORDER, 0);
		lv_obj_set_style_border_post(tile, true, 0); // over the picture
	}
	lv_obj_set_event_bubble(tile, true);
	lv_obj_add_event_cb(tile, tile_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)index);
	return tile;
}

static void options_ready(void *user) {
	job_t *job = user;
	if (job->visit != visit) {
		free(job);
		return;
	}
	options = job->options;
	free(job);
	bool none = options.count == 0;
	lv_obj_set_hidden(status_line, !none);
	if (none) {
		settingsrow_set_name(status_line, options.answered ? "artist_photo_not_found" : "artist_photo_failed");
		return;
	}
	for (int i = 0; i < options.count; i++) {
		add_tile(i);
	}
	lv_obj_t *label = settingsrow_line(add_tile(options.count), "artist_photo_none");
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_center(label);
}

static void shot_ready(void *user) {
	job_t *job = user;
	if (job->visit != visit) {
		cover_free(&job->shot);
		free(job);
		return;
	}
	lv_obj_t *tile = lv_obj_get_child(grid, job->index);
	if (job->ok) {
		cover_image_t *shot = &shots[job->index];
		*shot = job->shot;
		shot->dsc.data = shot->pixels;
		lv_obj_t *picture = lv_image_create(tile);
		lv_image_set_src(picture, &shot->dsc);
		lv_obj_set_ignore_layout(picture, true);
		lv_obj_set_pos(picture, 0, 0);
	} else {
		lv_obj_set_hidden(tile, true); // the place stays, for the numbers of the others
	}
	free(job);
}

// Hands a copy to the interface thread, which owns it then.
static bool post_copy(const job_t *job, void (*cb)(void *)) {
	job_t *copy = malloc(sizeof(*copy));
	if (!copy) {
		return false;
	}
	*copy = *job;
	if (gui_post(cb, copy)) {
		return true;
	}
	free(copy);
	return false;
}

static bool wait_while_busy(void *user) {
	job_t *job = user;
	for (int i = 0; i < 30 && job->visit == visit; i++) {
		usleep(100 * 1000);
	}
	return job->visit == visit && ++job->waits <= BUSY_WAITS;
}

static void *search_worker(void *user) {
	job_t *job = user;
	thread_be_background("artist photos");
	artistphoto_options(job->artist, job->track, &job->options, wait_while_busy, job);
	bool posted;
	while (!(posted = post_copy(job, options_ready)) && job->visit == visit) {
		usleep(50 * 1000); // the page waits for this one
	}
	if (posted) {
		for (job->index = 0; job->index < job->options.count && job->visit == visit; job->index++) {
			job->ok = artistphoto_preview(&job->options, job->index, tile_size, &job->shot);
			if (!post_copy(job, shot_ready)) {
				cover_free(&job->shot);
			}
		}
	}
	free(job);
	return NULL;
}

static void choice_ready(void *user) {
	job_t *job = user;
	choosing = false;
	toast_busy_end();
	if (job->ok) {
		options.chosen = -1; // should the page stay
		player_photo_changed();
		screensaver_photo_changed();
		if (job->visit == visit && lv_screen_active() == photopage_screen && !player_sheet_is_open() &&
			!switcher_back_drag_active()) {
			back_btn_cb(NULL);
		}
	} else {
		toast_error("artist_photo_failed");
	}
	free(job);
}

static void *choice_worker(void *user) {
	job_t *job = user;
	thread_be_background("artist photo choice");
	job->ok = artistphoto_choose(job->artist, &job->options, job->index);
	while (!gui_post(choice_ready, job)) {
		usleep(50 * 1000); // the page waits for this one
	}
	return NULL;
}

static bool start(void *(*worker)(void *), int index) {
	job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return false;
	}
	job->visit = visit;
	job->options = options;
	job->index = index;
	memcpy(job->artist, artist, sizeof(job->artist));
	memcpy(job->track, track, sizeof(job->track));
	pthread_t thread;
	if (pthread_create(&thread, NULL, worker, job) != 0) {
		free(job);
		return false;
	}
	pthread_detach(thread);
	return true;
}

static void tile_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	if (choosing) {
		toast_busy_dismissable("downloading");
		return;
	}
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	if (index == options.chosen) {
		back_btn_cb(NULL);
		return;
	}
	if (start(choice_worker, index)) {
		choosing = true;
		toast_busy_dismissable("downloading");
	}
}

// Also on the way back to it, from Wi-Fi by the control centre for one.
static void loaded_cb(lv_event_t *e) {
	(void)e;
	visit++;
	settingsrow_set_name(status_line, "searching");
	lv_obj_set_hidden(status_line, false);
	if (!start(search_worker, 0)) {
		settingsrow_set_name(status_line, "artist_photo_failed");
	}
}

static void unloaded_cb(lv_event_t *e) {
	(void)e;
	visit++;
	lv_obj_clean(grid);
	for (int i = 0; i < ARTISTPHOTO_OPTIONS; i++) {
		cover_free(&shots[i]);
	}
}

static void open_page(void) {
	if (!player_sheet_is_open()) {
		return; // left while Wi-Fi was connecting
	}
	device_state_t state;
	device_state_get(&state);
	snprintf(artist, sizeof(artist), "%s", player_photo_artist(&state));
	snprintf(track, sizeof(track), "%s", state.current_file);
	if (!artist[0]) {
		return;
	}
	lv_label_set_text(artist_line, artist);
	pivothead_set_heading(&head, "artist_photo");
	player_sheet_close(false);
	switch_screen(photopage_screen);
	switcher_set_player_return(photopage_screen);
}

void photopage_open(void) {
	if (!player_offer_wifi("artist_photo", "artist_photo_wifi_off_note", open_page)) {
		open_page();
	}
}

void photopage_init(gui_config_t *cfg) {
	lv_obj_set_scrollable(photopage_screen, false);
	pivothead_build(&head, photopage_screen, cfg, NULL, cfg->screen_width - cfg->padding);
	body = settingsrow_body(photopage_screen, cfg, settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT - BODY_UP);

	lv_obj_t *lines = lv_obj_create(body);
	settingsrow_plain(lines);
	lv_obj_set_flex_flow(lines, LV_FLEX_FLOW_COLUMN);
	artist_line = settingsrow_name(lines, "");
	status_line = settingsrow_line(lines, "searching");

	tile_size = (cfg->screen_width - 2 * SETTINGSROW_LEFT - TILE_GAP) / 2;
	grid = lv_obj_create(body);
	settingsrow_plain(grid);
	lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_style_pad_gap(grid, TILE_GAP, 0);
	lv_obj_add_event_cb(photopage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(photopage_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}
