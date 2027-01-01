#include "pickspage.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/medialist.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/power.h"
#include "src/system/device/usb.h"
#include "src/system/library/albumpicks.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"

lv_obj_t *pickspage_screen;

#define COVERS_TOP 172
#define GAP 14
#define POLL_MS 100
#define CHECK_MS 1000 // for a changed library; also before a word about loading

typedef struct {
	lv_obj_t *box, *cover, *title, *artist;
	cover_image_t art;
	bool waiting;
	char path[sizeof(((library_pin_t *)0)->path)]; // whose picture it is, or is to be
} tile_t;

typedef struct {
	albumpick_t hand[ALBUMPICKS];
	bool others, all;
	unsigned revision;
} deal_t;

static pivothead_t head;
static tile_t tiles[ALBUMPICKS];
static lv_obj_t *others_word, *note;
static lv_timer_t *timer;
static int cover_size;

static albumpick_t hand[ALBUMPICKS];
static bool all;
static unsigned hand_revision; // of the library it was dealt from, 0 for none yet
static bool busy, was_open;
static uint32_t opened, checked;

static void release(int i) {
	tile_t *tile = &tiles[i];
	coverloader_release(COVERLOADER_PICKS_BASE + i);
	lv_image_set_src(tile->cover, &icon_album);
	lv_obj_set_style_image_recolor_opa(tile->cover, LV_OPA_COVER, 0);
	cover_free(&tile->art);
	tile->waiting = false;
	tile->path[0] = '\0';
}

static void show_tile(int i, bool shown) {
	tile_t *tile = &tiles[i];
	const albumpick_t *pick = &hand[i];
	lv_obj_set_hidden(tile->box, !shown);
	if (!shown) {
		release(i);
		return;
	}
	lv_label_set_text(tile->title, pick->album.name);
	lv_label_set_text(tile->artist, pick->artist);
	if (strcmp(tile->path, pick->album.path)) {
		release(i);
		snprintf(tile->path, sizeof(tile->path), "%s", pick->album.path);
		coverloader_request(COVERLOADER_PICKS_BASE + i, tile->path, cover_size);
		tile->waiting = true;
	}
}

static void set_lower(lv_obj_t *label, const char *tag) {
	char text[256];
	metro_lower(tr(tag), text, sizeof(text));
	lv_label_set_text(label, text);
}

static void show(void) {
	was_open = library_is_open();
	int title_height = lv_font_get_line_height(fonts_metro_line()), artist_height = lv_font_get_line_height(fonts_metro(false));
	int height = cover_size + 6 + title_height + artist_height, bottom = COVERS_TOP;
	int count = 0;
	for (int i = 0; i < ALBUMPICKS; i++) {
		bool shown = was_open && hand[i].album.value[0];
		lv_obj_set_y(tiles[i].box, COVERS_TOP + i / 2 * (height + GAP));
		lv_obj_set_height(tiles[i].box, height);
		lv_obj_set_y(tiles[i].title, cover_size + 6);
		lv_obj_set_height(tiles[i].title, title_height);
		lv_obj_set_y(tiles[i].artist, cover_size + 6 + title_height);
		lv_obj_set_height(tiles[i].artist, artist_height);
		show_tile(i, shown);
		if (shown) {
			count++;
			bottom = lv_obj_get_style_y(tiles[i].box, 0) + height + GAP;
		}
	}
	const char *text = NULL;
	if (!was_open) {
		text = usb_storage_active() ? "usb_storage_shared" : "sd_card_missing";
	} else if (!count && (busy || !hand_revision)) {
		text = lv_tick_elaps(opened) < CHECK_MS ? NULL : "loading";
	} else if (!count) {
		text = "picks_empty";
	} else if (all) {
		text = "picks_all";
	}
	lv_label_set_text(note, text ? tr(text) : "");
	lv_obj_set_y(note, bottom);
	lv_obj_set_hidden(note, !text);
	lv_obj_set_hidden(others_word, text || !count);
	set_lower(others_word, "picks_others");
	lv_obj_set_y(others_word, bottom - 6);
}

static void dealt(void *user) {
	deal_t *deal = user;
	busy = false;
	// What was asked while the card went, or a scan built the library anew, says
	// nothing about these four.
	if (library_is_open() && !library_scan_running()) {
		memcpy(hand, deal->hand, sizeof(hand));
		all = deal->all;
		hand_revision = deal->revision;
	}
	free(deal);
	if (lv_screen_active() == pickspage_screen) {
		show();
	}
}

static void *dealer(void *user) {
	deal_t *deal = user;
	thread_be_low_priority("album picks");
	deal->revision = library_revision(LIBRARY_LIST_ALBUMS);
	albumpicks_deal(deal->hand, deal->others, &deal->all);
	while (!gui_post(dealt, deal)) {
		usleep(100 * 1000);
	}
	return NULL;
}

static void deal(bool others) {
	deal_t *next = busy ? NULL : calloc(1, sizeof(*next));
	if (!next) {
		return;
	}
	memcpy(next->hand, hand, sizeof(hand));
	next->others = others;
	pthread_t thread;
	if (pthread_create(&thread, NULL, dealer, next) != 0) {
		free(next);
		return;
	}
	pthread_detach(thread);
	busy = true;
}

static void poll_cb(lv_timer_t *t) {
	if (lv_screen_active() != pickspage_screen) {
		lv_timer_pause(t); // it was left while the screen was dark
		return;
	}
	for (int i = 0; i < ALBUMPICKS; i++) {
		tile_t *tile = &tiles[i];
		bool finished = false;
		if (!tile->waiting) {
			continue;
		}
		if (coverloader_take(COVERLOADER_PICKS_BASE + i, &tile->art, &finished)) {
			tile->art.dsc.data = tile->art.pixels;
			lv_image_set_src(tile->cover, &tile->art.dsc);
			lv_obj_set_style_image_recolor_opa(tile->cover, LV_OPA_TRANSP, 0);
		}
		tile->waiting = !finished;
	}
	if (lv_tick_elaps(checked) < CHECK_MS) {
		return;
	}
	checked = lv_tick_get();
	if (library_is_open() && !library_scan_running() && hand_revision != library_revision(LIBRARY_LIST_ALBUMS)) {
		deal(false);
	}
	if (was_open != library_is_open() || !hand[0].album.value[0]) {
		show();
	}
}

static void play_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	playlist_set_mode(PLAYBACK_MODE_NORMAL); // as with play over an album's songs
	if (!device_state_play_album(hand[i].album.value)) {
		gui_notify_popup("pin_missing");
		return;
	}
	player_refresh_now_playing();
	switch_screen(player_screen);
}

static void held_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	lv_indev_wait_release(lv_indev_active());
	medialist_open_album(hand[i].album.name, hand[i].album.value, tiles[i].art.pixels ? &tiles[i].art : NULL);
}

static void others_cb(lv_event_t *e) {
	(void)e;
	if (!metrolist_dragged()) {
		deal(true);
	}
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "picks"); // in the language of now
	opened = lv_tick_get();
	checked = opened - CHECK_MS;
	show();
	lv_timer_resume(timer);
	lv_timer_ready(timer);
}

static void unloaded_cb(lv_event_t *e) {
	(void)e;
	lv_timer_pause(timer);
	for (int i = 0; i < ALBUMPICKS; i++) {
		release(i);
	}
}

static lv_obj_t *line(lv_obj_t *parent, const lv_font_t *font, lv_style_t *style, int width) {
	lv_obj_t *label = lv_label_create(parent);
	lv_obj_add_style(label, style, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_width(label, width);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	return label;
}

static void build_tile(int i) {
	tile_t *tile = &tiles[i];
	lv_obj_t *box = tile->box = lv_obj_create(pickspage_screen);
	lv_obj_remove_style_all(box);
	lv_obj_set_width(box, cover_size);
	lv_obj_set_x(box, SETTINGSROW_LEFT + i % 2 * (cover_size + GAP));
	lv_obj_set_scrollable(box, false);
	lv_obj_set_event_bubble(box, true); // the page's swipes start anywhere on it
	lv_obj_set_style_opa(box, LV_OPA_60, LV_STATE_PRESSED);
	lv_obj_add_event_cb(box, play_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
	lv_obj_add_event_cb(box, held_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);

	tile->cover = lv_image_create(box);
	lv_obj_add_style(tile->cover, &theme_style_icon, 0);
	lv_obj_set_style_bg_color(tile->cover, theme()->surface, 0);
	lv_obj_set_style_bg_opa(tile->cover, LV_OPA_COVER, 0);
	lv_obj_set_size(tile->cover, cover_size, cover_size);
	lv_image_set_inner_align(tile->cover, LV_IMAGE_ALIGN_CENTER);
	lv_obj_set_clickable(tile->cover, false);
	tile->title = line(box, fonts_metro_line(), &theme_style_text, cover_size);
	tile->artist = line(box, fonts_metro(false), &theme_style_text_dim, cover_size);
	release(i);
}

void pickspage_init(gui_config_t *cfg) {
	pickspage_screen = lv_obj_create(NULL);
	lv_obj_add_style(pickspage_screen, &theme_style_screen, 0);
	lv_obj_set_scrollable(pickspage_screen, false);
	pivothead_build(&head, pickspage_screen, cfg, "picks", cfg->screen_width - cfg->padding);
	lv_obj_set_hidden(head.strip, true); // no words, and the covers stand there
	player_sheet_attach_drag(head.heading, true);

	int width = cfg->screen_width - 2 * SETTINGSROW_LEFT;
	cover_size = (width - GAP) / 2;
	for (int i = 0; i < ALBUMPICKS; i++) {
		build_tile(i);
	}
	note = line(pickspage_screen, fonts_metro_line(), &theme_style_text_dim, width);
	lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
	lv_obj_set_x(note, SETTINGSROW_LEFT);
	others_word = lv_label_create(pickspage_screen);
	lv_obj_add_style(others_word, &theme_style_text, 0);
	lv_obj_set_style_text_font(others_word, fonts_metro_fit(), 0);
	lv_obj_set_style_opa(others_word, LV_OPA_60, LV_STATE_PRESSED);
	lv_obj_set_x(others_word, SETTINGSROW_LEFT - 2);
	lv_obj_set_clickable(others_word, true);
	lv_obj_add_event_cb(others_word, others_cb, LV_EVENT_CLICKED, NULL);

	timer = lv_timer_create(poll_cb, POLL_MS, NULL);
	lv_timer_pause(timer);
	power_pause_in_standby(timer);
	lv_obj_add_event_cb(pickspage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(pickspage_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
	switcher_attach_back_gesture(pickspage_screen);
	player_sheet_attach_drag(pickspage_screen, true);
}
