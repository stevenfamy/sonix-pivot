#include "artistpage.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/medialist.h"
#include "src/gui/nowplaying/artistphoto.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/system.h"
#include "src/system/library/artistbio.h"
#include "src/system/library/metadata.h"
#include "src/system/net/wifi.h"

#define PHOTO_FADE_MS 300
#define BUSY_MS 3000 // between tries at a busy MusicBrainz

enum { WORD_ALBUMS, WORD_TRACKS, WORD_ABOUT, WORDS };

static pivothead_t head = {.lower = ARTISTPAGE_LOWER};
static lv_obj_t *photo, *about;
static cover_image_t photo_pic;
static char photo_track[512];
static bool photo_asked;

// Whose page it is, and the list under the top.
static char artist[256];
static library_filter_t artist_filter;
static lv_obj_t *artist_list;
static bool on_albums, on_about;

// What about says, from top to bottom.
static lv_obj_t *counts_label, *years_label, *plays_label, *summary_label, *origin_label, *text_label, *state_label,
	*source_label;

static int lit_word(void) { return on_about ? WORD_ABOUT : on_albums ? WORD_ALBUMS : WORD_TRACKS; }

static bool on_screen(lv_obj_t *screen) {
	return head.strip && lv_obj_get_parent(head.strip) == screen && !lv_obj_is_hidden(head.strip);
}

// ---------------------------------------------------------------------------
// the photo
// ---------------------------------------------------------------------------

static void photo_opa(void *obj, int32_t opa) { lv_obj_set_style_image_opa(obj, (lv_opa_t)opa, 0); }

static void photo_drop(void) {
	artistphoto_cancel(ARTISTPHOTO_PAGE);
	photo_asked = false;
	if (!photo_pic.pixels) return;
	lv_anim_delete(photo, photo_opa);
	lv_obj_set_hidden(photo, true);
	lv_image_set_src(photo, NULL);
	cover_free(&photo_pic);
}

static void photo_ready(cover_image_t *picture, bool of_artist) {
	(void)of_artist; // always
	bool first = !photo_pic.pixels;
	cover_image_t old = photo_pic;
	photo_pic = *picture;
	photo_pic.dsc.data = photo_pic.pixels;
	lv_image_set_src(photo, &photo_pic.dsc);
	cover_free(&old);
	lv_obj_set_hidden(photo, false);
	if (!first) return;
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, photo);
	lv_anim_set_exec_cb(&a, photo_opa);
	lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
	lv_anim_set_duration(&a, PHOTO_FADE_MS);
	lv_anim_start(&a);
}

void artistpage_photo_changed(void) { photo_drop(); }

void artistpage_photo(const char *track) {
	if (!player_artist_photos() || metadata_various_artists(artist)) {
		photo_drop();
		return;
	}
	if (photo_asked && (photo_pic.pixels || strcmp(track, photo_track) == 0)) return;
	photo_asked = true;
	snprintf(photo_track, sizeof(photo_track), "%s", track);
	int size = lv_obj_get_style_width(photo, 0);
	artistphoto_request(ARTISTPHOTO_PAGE, artist, track, size, size, photo_ready);
}

// ---------------------------------------------------------------------------
// about: what the card knows, then what the internet does
// ---------------------------------------------------------------------------

// Each read of it has a number; what comes of an older one is no longer wanted.
static atomic_uint about_read;

typedef struct {
	unsigned read;
	char artist[256], root[256], language[8];
	library_filter_t filter;
	bool biography; // whether it is wanted
} about_job_t;

typedef struct {
	unsigned read;
	bool has_facts, has_bio;
	library_artist_facts_t facts;
	artistbio_t bio;
	const char *state; // a tag; NULL for nothing to say
} about_news_t;

static void write_label(lv_obj_t *label, const char *text) {
	lv_label_set_text(label, text);
	lv_obj_set_hidden(label, !text[0]);
}

static void paint_facts(const library_artist_facts_t *facts) {
	char albums[64], tracks[64], line[160];
	snprintf(albums, sizeof(albums), tr(facts->albums == 1 ? "%d album" : "%d albums"), facts->albums);
	snprintf(tracks, sizeof(tracks), tr(facts->tracks == 1 ? "playlist_track_2" : "playlist_tracks"), facts->tracks);
	snprintf(line, sizeof(line), "%s%s%s", facts->albums ? albums : "", facts->albums ? " · " : "", tracks);
	write_label(counts_label, line);

	line[0] = '\0';
	if (facts->last_year > 0) {
		bool span = facts->first_year > 0 && facts->first_year != facts->last_year;
		snprintf(line, sizeof(line), span ? "%d – %d" : "%d", span ? facts->first_year : facts->last_year, facts->last_year);
	}
	write_label(years_label, line);

	line[0] = '\0';
	if (facts->plays > 0) {
		char last[96] = "", day[32];
		time_t when = (time_t)facts->last_played;
		struct tm date;
		// Of a clock that had not been set: no day.
		if (facts->last_played > 0 && localtime_r(&when, &date) && date.tm_year + 1900 >= 2020) {
			strftime(day, sizeof(day), "%-d %b %Y", &date);
			snprintf(last, sizeof(last), tr("artist_last_played"), day);
		}
		char plays[64];
		snprintf(plays, sizeof(plays), tr(facts->plays == 1 ? "stats_one_play" : "stats_plays_count"), facts->plays);
		snprintf(line, sizeof(line), "%s%s%s", plays, last[0] ? "\n" : "", last);
	}
	write_label(plays_label, line);
}

static void paint_bio(const artistbio_t *bio) {
	write_label(summary_label, bio->summary);
	char when[64] = "", line[256];
	if (bio->from[0] && bio->to[0]) {
		snprintf(when, sizeof(when), "%s – %s", bio->from, bio->to);
	} else if (bio->from[0]) {
		snprintf(when, sizeof(when), tr(bio->person ? "artist_born" : "artist_since"), bio->from);
	}
	snprintf(line, sizeof(line), "%s%s%s", bio->place, bio->place[0] && when[0] ? " · " : "", when);
	write_label(origin_label, line);
	write_label(text_label, bio->text);
	line[0] = '\0';
	if (bio->text[0]) {
		snprintf(line, sizeof(line), "Wikipedia, CC BY-SA 4.0\n%s.wikipedia.org: %s", bio->site, bio->title);
	}
	write_label(source_label, line);
}

static void news_cb(void *user) {
	about_news_t *news = user;
	if (news->read == atomic_load(&about_read)) {
		if (news->has_facts) paint_facts(&news->facts);
		if (news->has_bio) paint_bio(&news->bio);
		if (!news->has_facts) write_label(state_label, news->state ? tr(news->state) : "");
	}
	free(news);
}

static void tell(const about_job_t *job, const library_artist_facts_t *facts, const artistbio_t *bio, const char *state) {
	about_news_t *news = calloc(1, sizeof(*news));
	if (!news) return;
	news->read = job->read;
	news->has_facts = facts != NULL;
	news->has_bio = bio != NULL;
	if (facts) news->facts = *facts;
	if (bio) news->bio = *bio;
	news->state = state;
	if (!gui_post(news_cb, news)) free(news);
}

static bool wait_while_busy(void *user) {
	const about_job_t *job = user;
	for (int ms = 0; ms < BUSY_MS && job->read == atomic_load(&about_read); ms += 250) {
		usleep(250 * 1000);
	}
	return job->read == atomic_load(&about_read);
}

typedef struct {
	char *title[64];
	int count;
} titles_t;

static bool take_title(const char *name, const char *path, const char *by, void *user) {
	(void)path, (void)by;
	titles_t *titles = user;
	char title[256];
	library_album_title(name, title, sizeof(title));
	if ((titles->title[titles->count] = strdup(title)) != NULL) titles->count++;
	return titles->count < (int)(sizeof(titles->title) / sizeof(titles->title[0]));
}

static void find_biography(about_job_t *job) {
	static pthread_mutex_t asking = PTHREAD_MUTEX_INITIALIZER; // one at a time
	artistbio_t bio;
	bool fresh;
	bool kept = artistbio_kept(job->root, job->artist, job->language, &bio, &fresh);
	bool some = bio.text[0] != '\0';
	if (fresh) {
		tell(job, NULL, &bio, some ? NULL : "artist_bio_none");
		return;
	}
	wifi_status_t wifi;
	wifi_get_status(&wifi);
	bool online = wifi.state == WIFI_STATE_CONNECTED;
	tell(job, NULL, kept ? &bio : NULL, some ? NULL : online ? "artist_bio_looking" : "artist_bio_wifi");
	if (!online) return;

	pthread_mutex_lock(&asking);
	if (job->read == atomic_load(&about_read)) {
		titles_t titles = {.count = 0};
		library_for_each(LIBRARY_LIST_ALBUMS, job->filter, job->artist, take_title, &titles);
		deezer_result_t result = artistbio_ask(job->root, job->artist, job->language, titles.title, titles.count, &bio,
											   wait_while_busy, job);
		if (result == DEEZER_OK || result == DEEZER_NOT_FOUND) {
			tell(job, NULL, &bio, bio.text[0] ? NULL : "artist_bio_none");
		} else if (!some) {
			tell(job, NULL, NULL, "downloads_no_answer");
		}
		while (titles.count) free(titles.title[--titles.count]);
	}
	pthread_mutex_unlock(&asking);
}

static void *about_worker(void *user) {
	about_job_t *job = user;
	thread_be_background("artist page");
	library_artist_facts_t facts;
	if (library_artist_facts(job->artist, job->filter, &facts)) tell(job, &facts, NULL, NULL);
	if (job->biography) find_biography(job);
	free(job);
	return NULL;
}

static void about_load(void) {
	about_job_t *job = calloc(1, sizeof(*job));
	if (!job) return;
	job->read = atomic_fetch_add(&about_read, 1) + 1;
	snprintf(job->artist, sizeof(job->artist), "%s", artist);
	snprintf(job->root, sizeof(job->root), "%s", storage_sd_root());
	snprintf(job->language, sizeof(job->language), "%s", artistbio_language(lang_current()));
	job->filter = artist_filter;
	job->biography = player_artist_photos() && storage_sd_ready() && !metadata_various_artists(artist);
	pthread_t thread;
	if (pthread_create(&thread, NULL, about_worker, job) == 0) {
		pthread_detach(thread);
	} else {
		free(job);
	}
}

static void about_clear(void) {
	atomic_fetch_add(&about_read, 1);
	for (uint32_t i = 0; i < lv_obj_get_child_count(about); i++) write_label(lv_obj_get_child(about, (int32_t)i), "");
}

static void about_show(bool on) {
	if (on == on_about) return;
	on_about = on;
	lv_obj_set_hidden(artist_list, on);
	lv_obj_set_hidden(about, !on);
	if (on) {
		lv_obj_scroll_to_y(about, 0, LV_ANIM_OFF);
		about_load();
	}
}

static lv_obj_t *about_line(const lv_font_t *font, lv_style_t *style, int above) {
	lv_obj_t *label = lv_label_create(about);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_add_style(label, style, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_style_pad_top(label, above, 0);
	return label;
}

static void about_build(lv_obj_t *screen, gui_config_t *cfg) {
	about = settingsrow_body(screen, cfg, settingsrow_content_top(cfg) + ARTISTPAGE_HEAD_HEIGHT);
	lv_obj_set_style_pad_ver(about, 0, 0);
	lv_obj_set_style_pad_bottom(about, 40, 0);
	lv_obj_set_style_pad_gap(about, 4, 0);
	player_sheet_attach_drag(about, true);
	counts_label = about_line(fonts_metro_row(), &theme_style_text, 4);
	years_label = about_line(fonts_metro_line(), &theme_style_text_dim, 0);
	plays_label = about_line(fonts_metro_line(), &theme_style_text_dim, 0);
	summary_label = about_line(fonts_metro_row(), &theme_style_text, 26);
	origin_label = about_line(fonts_metro_line(), &theme_style_text_dim, 0);
	text_label = about_line(fonts_metro_line(), &theme_style_text, 12);
	state_label = about_line(fonts_metro_line(), &theme_style_text_dim, 26);
	source_label = about_line(fonts_metro_line(), &theme_style_text_dim, 18);
}

// ---------------------------------------------------------------------------
// the words
// ---------------------------------------------------------------------------

static void light(bool slide) {
	static const char *const tags[WORDS] = {"albums", "search_tracks_2", "artist_about"};
	pivothead_light(&head, tags, lit_word(), slide);
}

static void go(int to) {
	int from = lit_word();
	if (to != WORD_ABOUT && (to == WORD_ALBUMS) != on_albums) {
		medialist_artist_word(to == WORD_ALBUMS); // and back here through artistpage_show()
	} else {
		about_show(to == WORD_ABOUT);
		light(true);
	}
	if (lit_word() != to) return; // the card went, say
	lv_obj_t *body = on_about ? about : artist_list;
	pivothead_slide(body, (to > from ? 1 : -1) * lv_obj_get_style_width(photo, 0) / 3);
}

static bool turn(int step, bool now) {
	// On these screens there are other lists too, and one with rows chosen keeps
	// them: the way out of that is its own close button.
	if (!on_screen(lv_screen_active()) || medialist_selecting()) return false;
	int to = lit_word() + step;
	if (to < 0 || to >= WORDS) return false;
	if (now) go(to);
	return true;
}

static void word_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active() || medialist_selecting()) return;
	int to = (int)(intptr_t)lv_event_get_user_data(e);
	if (to != lit_word()) go(to);
}

void artistpage_swipe(lv_obj_t *list) { pivothead_swipe(list, turn); }

static void build(lv_obj_t *screen, gui_config_t *cfg) {
	photo = lv_image_create(screen);
	lv_obj_set_floating(photo, true);
	lv_obj_set_size(photo, cfg->screen_width, cfg->screen_width);
	lv_obj_set_pos(photo, 0, 0);
	lv_obj_set_clickable(photo, false);
	lv_obj_set_hidden(photo, true);
	about_build(screen, cfg);
	artistpage_swipe(about);
	lv_obj_set_hidden(about, true);
	pivothead_build(&head, screen, cfg, NULL, cfg->screen_width - cfg->padding);
	player_sheet_attach_drag(head.heading, true);
	for (int i = 0; i < WORDS; i++) pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
}

void artistpage_show(lv_obj_t *screen, lv_obj_t *list, gui_config_t *cfg, const char *name, library_filter_t filter,
					 bool albums, bool opened) {
	if (!head.strip) build(screen, cfg);
	bool there = on_screen(screen) && lv_screen_active() == screen;
	bool same = strcmp(name, artist) == 0 && filter == artist_filter;
	if (artist_list && (opened || list != artist_list || !same)) about_show(false); // gives that list back
	if (lv_obj_get_parent(photo) != screen) {
		lv_obj_set_parent(photo, screen);
		lv_obj_set_parent(about, screen);
		pivothead_move(&head, screen);
	}
	lv_obj_move_to_index(photo, 0);
	artist_list = list;
	on_albums = albums;
	if (!same) {
		snprintf(artist, sizeof(artist), "%s", name);
		artist_filter = filter;
		photo_drop();
		about_clear();
		pivothead_set_name(&head, name);
	}
	pivothead_set_hidden(&head, false);
	light(there);
	if (on_about && !opened) about_load(); // come back to: it may have been played since
}

void artistpage_hide(lv_obj_t *screen) {
	if (!on_screen(screen)) return;
	about_show(false);
	about_clear();
	photo_drop();
	artist[0] = '\0';
	pivothead_set_hidden(&head, true);
}
