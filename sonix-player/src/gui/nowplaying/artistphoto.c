#include "artistphoto.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "src/gui/shell/gui.h"
#include "src/system/core/md5.h"
#include "src/system/core/utils.h"
#include "src/system/device/system.h"
#include "src/system/device/usb.h"
#include "src/system/library/theaudiodb.h"
#include "src/system/net/http.h"
#include "src/system/net/wifi.h"

#define PHOTO_DIR ".local/artists"
#define PHOTO_TIMEOUT_SECS 15
#define PHOTO_MAX_BYTES (4 * 1024 * 1024)
#define PHOTO_NONE_SECS (30L * 24 * 3600) // before Deezer is asked again
// Nothing is asked of Deezer before this long on one artist, so that skipping
// through a queue does not look all of them up.
#define PHOTO_SETTLE_MS 1000
#define PHOTO_BUSY_MS 3000 // between tries at a busy MusicBrainz
// After no answer -- a hotspot's sign-in page, Deezer down -- nothing is asked
// for this long: a try can hold the photos behind it up for most of a minute.
#define PHOTO_RETRY_SECS 300
#define PHOTO_FOLDERS_UP 2 // Artist/Album/CD 1
#define PREVIEW_MAX_BYTES (512 * 1024)
#define CHOICE_NONE "none"

typedef struct {
	artistphoto_user_t user;
	unsigned generation;
	char artist[256];
	char track[512];
	char root[256];
	int w, h;
	artistphoto_cb_t ready;
	cover_image_t photo;
	bool of_artist;
} job_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wakeup = PTHREAD_COND_INITIALIZER;
static bool started;
// One of each per user; under the lock.
static bool pending[ARTISTPHOTO_USERS];
static job_t next_job[ARTISTPHOTO_USERS];
static unsigned generation[ARTISTPHOTO_USERS]; // the latest request's

static bool still_wanted(const job_t *job) {
	pthread_mutex_lock(&lock);
	bool wanted = job->generation == generation[job->user];
	pthread_mutex_unlock(&lock);
	return wanted;
}

// Sleeps, unless another request comes. True when this one is still wanted.
static bool settle(const job_t *job, int ms) {
	struct timespec until;
	deadline_in_ms(&until, ms);
	pthread_mutex_lock(&lock);
	while (job->generation == generation[job->user] && pthread_cond_timedwait(&wakeup, &lock, &until) != ETIMEDOUT) {
	}
	bool wanted = job->generation == generation[job->user];
	pthread_mutex_unlock(&lock);
	return wanted;
}

static bool wait_while_busy(void *job) { return settle(job, PHOTO_BUSY_MS); }

static bool load(job_t *job, const char *path) {
	if (access(path, R_OK) != 0) {
		return false;
	}
	return job->user == ARTISTPHOTO_LOCK ? cover_load_lock_picture(path, false, job->w, job->h, &job->photo)
										 : cover_load_photo_backdrop(path, job->w, job->h, &job->photo);
}

// The user's own picture for `track`: the first that `use` takes. Never from the
// root of the card, which is nobody's folder.
static bool find_own(const char *root, const char *track, bool (*use)(void *ctx, const char *path), void *ctx) {
	static const char *const names[] = {"artist.jpg", "artist.jpeg", "artist.png"};
	size_t root_len = strlen(root);
	char folder[512], path[560];
	snprintf(folder, sizeof(folder), "%s", track);
	for (int up = 0; up <= PHOTO_FOLDERS_UP; up++) {
		char *slash = strrchr(folder, '/');
		if (!slash) {
			return false;
		}
		*slash = '\0';
		if (strncmp(folder, root, root_len) != 0 || strlen(folder) <= root_len) {
			return false;
		}
		for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
			snprintf(path, sizeof(path), "%s/%s", folder, names[i]);
			if (use(ctx, path)) {
				return true;
			}
		}
	}
	return false;
}

static bool load_own(void *job, const char *path) { return load(job, path); }

// What is kept of an artist, in PHOTO_DIR: the photo, a mark that Deezer has
// none, and what the user chose, which is where that photo came from or
// CHOICE_NONE.
typedef struct {
	char photo[400], unknown[400], choice[400];
} kept_t;

static void kept_paths(const char *root, const char *artist, kept_t *kept) {
	char key[256], hash[MD5_HEX_LEN];
	deezer_name_key(artist, key, sizeof(key));
	md5_hex(key, strlen(key), hash);
	snprintf(kept->photo, sizeof(kept->photo), "%s/" PHOTO_DIR "/%s.jpg", root, hash);
	snprintf(kept->unknown, sizeof(kept->unknown), "%s/" PHOTO_DIR "/%s.unknown", root, hash);
	snprintf(kept->choice, sizeof(kept->choice), "%s/" PHOTO_DIR "/%s.choice", root, hash);
}

static bool read_choice(const kept_t *kept, char *out, size_t size) {
	out[0] = '\0';
	FILE *f = fopen(kept->choice, "rb");
	if (!f) {
		return false;
	}
	size_t len = fread(out, 1, size - 1, f);
	out[len] = '\0';
	fclose(f);
	return len > 0;
}

// Held while any of those are written: a photo is chosen on another thread than
// the one that looks them up.
static pthread_mutex_t card = PTHREAD_MUTEX_INITIALIZER;

static void make_dirs(const char *root) {
	char dir[320];
	snprintf(dir, sizeof(dir), "%s/.local", root);
	mkdir(dir, 0777);
	snprintf(dir, sizeof(dir), "%s/" PHOTO_DIR, root);
	mkdir(dir, 0777);
}

// Written to a temporary name and renamed, so a card pulled halfway leaves no
// half picture behind.
static bool save(const char *path, const char *data, size_t len) {
	char temp[480];
	snprintf(temp, sizeof(temp), "%s.part", path);
	FILE *f = fopen(temp, "wb");
	if (!f) {
		return false;
	}
	bool ok = fwrite(data, 1, len, f) == len;
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(temp, path) != 0) {
		unlink(temp);
		return false;
	}
	return true;
}

// Whether Deezer said not long ago that it has no photo, by any of the
// artist's names. The clock may have
// been set since, in either direction.
static bool known_none(const char *path) {
	struct stat st;
	return stat(path, &st) == 0 && labs((long)(time(NULL) - st.st_mtime)) < PHOTO_NONE_SECS;
}

// Downloads what Deezer answered with and keeps it, or the mark that there is
// none. What came of it: DEEZER_OK for a photo on the card.
static deezer_result_t keep(const char *root, const char *artist, const kept_t *kept, deezer_result_t result, const char *url) {
	char *body = NULL;
	size_t len = 0;
	if (result == DEEZER_OK && !http_get(url, &body, &len, PHOTO_MAX_BYTES, PHOTO_TIMEOUT_SECS)) {
		result = DEEZER_NETWORK;
	}
	bool jpeg = body && len > 3 && len < PHOTO_MAX_BYTES && memcmp(body, "\xFF\xD8\xFF", 3) == 0;
	bool saved = false;
	pthread_mutex_lock(&card);
	// The card may have gone while Deezer answered, or the user have chosen.
	if (usb_card_hold()) {
		if (access(kept->choice, F_OK) != 0) {
			make_dirs(root);
			if (jpeg) {
				saved = save(kept->photo, body, len);
				unlink(kept->unknown);
			} else if (result == DEEZER_NOT_FOUND) {
				unlink(kept->unknown); // so that its date is today's
				save(kept->unknown, "", 0);
			}
		}
		usb_card_release();
	}
	pthread_mutex_unlock(&card);
	free(body);
	fprintf(stderr, "artistphoto: '%s': %s\n", artist,
			saved						   ? "saved"
			: result == DEEZER_NOT_FOUND ? "Deezer has none"
			: result == DEEZER_ASK_AGAIN ? "MusicBrainz did not answer"
										 : "not downloaded");
	return result == DEEZER_OK && !saved ? DEEZER_ASK_AGAIN : result;
}

static bool fetch(job_t *job, const kept_t *kept) {
	static time_t failed_at; // since boot; 0 for not lately
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	if (failed_at && now.tv_sec - failed_at < PHOTO_RETRY_SECS) {
		return false;
	}
	char url[512];
	deezer_result_t result = deezer_artist_picture(job->artist, url, sizeof(url), wait_while_busy, job);
	if (!still_wanted(job) && result != DEEZER_NOT_FOUND) {
		return false;
	}
	result = keep(job->root, job->artist, kept, result, url);
	failed_at = result == DEEZER_NETWORK ? now.tv_sec : 0;
	return result == DEEZER_OK;
}

static bool find(job_t *job) {
	kept_t kept;
	char choice[sizeof(((artist_picture_t *)0)->url)];
	kept_paths(job->root, job->artist, &kept);
	if (read_choice(&kept, choice, sizeof(choice))) {
		if (strcmp(choice, CHOICE_NONE) == 0) {
			return false;
		}
		if (load(job, kept.photo)) {
			return true;
		}
	}
	pthread_mutex_lock(&card);
	if (access(kept.photo, F_OK) != 0) {
		unlink(kept.choice); // of a photo that has been deleted: any will do again
	}
	pthread_mutex_unlock(&card);
	if (find_own(job->root, job->track, load_own, job) || load(job, kept.photo)) {
		return true;
	}
	if (access(kept.photo, F_OK) == 0 || known_none(kept.unknown)) {
		return false; // one that does not decode would not the next time either
	}
	wifi_status_t wifi;
	wifi_get_status(&wifi);
	return wifi.state == WIFI_STATE_CONNECTED && settle(job, PHOTO_SETTLE_MS) && fetch(job, &kept) && load(job, kept.photo);
}

static void deliver(void *user) {
	job_t *job = user;
	if (still_wanted(job)) {
		job->photo.dsc.data = job->photo.pixels;
		job->ready(&job->photo, job->of_artist);
	} else {
		cover_free(&job->photo);
	}
	free(job);
}

// ponytail: one at a time, so a photo on the card waits for a download under way
// to finish or give up; a second thread for the downloads if that ever shows.
static void *worker_main(void *arg) {
	(void)arg;
	thread_be_background("artist photo");
	for (;;) {
		job_t *job = calloc(1, sizeof(*job));
		if (!job) {
			sleep(1);
			continue;
		}
		pthread_mutex_lock(&lock);
		while (!pending[ARTISTPHOTO_PLAYER] && !pending[ARTISTPHOTO_LOCK]) {
			pthread_cond_wait(&wakeup, &lock);
		}
		artistphoto_user_t user = pending[ARTISTPHOTO_PLAYER] ? ARTISTPHOTO_PLAYER : ARTISTPHOTO_LOCK;
		pending[user] = false;
		*job = next_job[user];
		pthread_mutex_unlock(&lock);

		job->of_artist = job->artist[0] && find(job);
		if (user == ARTISTPHOTO_LOCK && !job->of_artist && still_wanted(job)) {
			cover_load_lock_picture(job->track, true, job->w, job->h, &job->photo);
		}
		if ((job->of_artist || user == ARTISTPHOTO_LOCK) && gui_post(deliver, job)) {
			continue; // deliver() frees it
		}
		cover_free(&job->photo);
		free(job);
	}
	return NULL;
}

void artistphoto_request(artistphoto_user_t user, const char *artist, const char *track, int w, int h,
						 artistphoto_cb_t ready) {
	artistphoto_cancel(user);
	if ((!artist[0] && user == ARTISTPHOTO_PLAYER) || !storage_sd_ready()) {
		return;
	}
	pthread_mutex_lock(&lock);
	job_t *job = &next_job[user];
	*job = (job_t){.user = user, .generation = generation[user], .w = w, .h = h, .ready = ready};
	snprintf(job->artist, sizeof(job->artist), "%s", artist);
	snprintf(job->track, sizeof(job->track), "%s", track);
	snprintf(job->root, sizeof(job->root), "%s", storage_sd_root());
	pending[user] = true;
	if (!started) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, worker_main, NULL) == 0) {
			pthread_detach(thread);
			started = true;
		}
	}
	pthread_cond_signal(&wakeup);
	pthread_mutex_unlock(&lock);
}

void artistphoto_cancel(artistphoto_user_t user) {
	pthread_mutex_lock(&lock);
	generation[user]++;
	pending[user] = false;
	pthread_cond_signal(&wakeup);
	pthread_mutex_unlock(&lock);
}

// ---------------------------------------------------------------------------
// everyone at once
// ---------------------------------------------------------------------------

static bool is_there(void *unused, const char *path) { return (void)unused, access(path, R_OK) == 0; }

bool artistphoto_missing(const char *artist, const char *track) {
	kept_t kept;
	char choice[sizeof(((artist_picture_t *)0)->url)];
	kept_paths(storage_sd_root(), artist, &kept);
	if (access(kept.photo, F_OK) == 0 || known_none(kept.unknown)) {
		return false;
	}
	if (read_choice(&kept, choice, sizeof(choice)) && strcmp(choice, CHOICE_NONE) == 0) {
		return false;
	}
	return !track || !find_own(storage_sd_root(), track, is_there, NULL);
}

static bool note_own(void *own, const char *path) {
	if (access(path, R_OK) != 0) {
		return false;
	}
	snprintf(own, sizeof(((artistphoto_options_t *)0)->own), "%s", path);
	return true;
}

bool artistphoto_on_card(const char *artist, const char *track, char *out, size_t size) {
	kept_t kept;
	char choice[sizeof(((artist_picture_t *)0)->url)], own[sizeof(((artistphoto_options_t *)0)->own)];
	kept_paths(storage_sd_root(), artist, &kept);
	bool chosen = read_choice(&kept, choice, sizeof(choice));
	bool photo = access(kept.photo, R_OK) == 0;
	if (chosen && strcmp(choice, CHOICE_NONE) == 0) {
		return false;
	}
	bool users = !(chosen && photo) && find_own(storage_sd_root(), track, note_own, own);
	return (users || photo) && snprintf(out, size, "%s", users ? own : kept.photo) < (int)size;
}

deezer_result_t artistphoto_download(const char *artist, deezer_wait_t wait, void *user) {
	char root[256], url[512];
	kept_t kept;
	snprintf(root, sizeof(root), "%s", storage_sd_root());
	kept_paths(root, artist, &kept);
	pthread_mutex_lock(&card);
	if (access(kept.photo, F_OK) != 0 && usb_card_hold()) {
		char choice[sizeof(((artist_picture_t *)0)->url)];
		if (read_choice(&kept, choice, sizeof(choice)) && strcmp(choice, CHOICE_NONE) != 0) {
			unlink(kept.choice); // of a photo that has been deleted: any will do again
		}
		usb_card_release();
	}
	pthread_mutex_unlock(&card);
	deezer_result_t result = deezer_artist_picture(artist, url, sizeof(url), wait, user);
	return result == DEEZER_OK || result == DEEZER_NOT_FOUND ? keep(root, artist, &kept, result, url) : result;
}

// ---------------------------------------------------------------------------
// choosing one
// ---------------------------------------------------------------------------

void artistphoto_options(const char *artist, const char *track, artistphoto_options_t *out, deezer_wait_t wait, void *user) {
	memset(out, 0, sizeof(*out));
	if (find_own(storage_sd_root(), track, note_own, out->own)) {
		out->count = 1;
	}
	int first = out->count; // what is shown without a choice, unless it is the user's own

	artist_picture_t namesakes[ARTISTPHOTO_NAMESAKES];
	int deezers;
	deezer_result_t result = deezer_artist_pictures(artist, namesakes, ARTISTPHOTO_NAMESAKES, &deezers, wait, user);
	if (deezers) {
		out->picture[out->count++] = namesakes[0];
	}
	// Under the name Deezer has, which is in Latin letters and has no guests.
	int others = audiodb_artist_pictures(deezers ? namesakes[0].name : artist, out->picture + out->count,
										 ARTISTPHOTO_OPTIONS - out->count - ARTISTPHOTO_NAMESAKES + 1);
	out->count += others > 0 ? others : 0;
	for (int i = 1; i < deezers; i++) {
		out->picture[out->count++] = namesakes[i];
	}
	out->answered = others >= 0 || result == DEEZER_OK || result == DEEZER_NOT_FOUND;

	kept_t kept;
	char choice[sizeof(out->picture[0].url)];
	kept_paths(storage_sd_root(), artist, &kept);
	bool photo = access(kept.photo, F_OK) == 0;
	out->chosen = -1;
	if (!read_choice(&kept, choice, sizeof(choice)) || (!photo && strcmp(choice, CHOICE_NONE) != 0)) {
		out->chosen = out->own[0] ? 0 : photo && deezers ? first : -1;
		return;
	}
	if (strcmp(choice, CHOICE_NONE) == 0) {
		out->chosen = out->count;
	}
	for (int i = 0; i < out->count; i++) {
		if (strcmp(choice, out->picture[i].url) == 0) {
			out->chosen = i;
		}
	}
}

bool artistphoto_preview(const artistphoto_options_t *options, int index, int size, cover_image_t *out) {
	if (index == 0 && options->own[0]) {
		return cover_load_image_file(options->own, size, size, COVER_FIT_COVER, out);
	}
	memset(out, 0, sizeof(*out));
	char *body = NULL;
	size_t len = 0;
	bool ok = http_get(options->picture[index].preview, &body, &len, PREVIEW_MAX_BYTES, PHOTO_TIMEOUT_SECS) &&
			  len < PREVIEW_MAX_BYTES && cover_load_image_memory(body, len, size, size, COVER_FIT_COVER, out);
	free(body);
	return ok;
}

bool artistphoto_choose(const char *artist, const artistphoto_options_t *options, int index) {
	bool none = index >= options->count, own = index == 0 && options->own[0];
	char *body = NULL;
	size_t len = 0;
	if (!none && !own) {
		cover_image_t tried;
		// Whether it is a picture at all, before it takes the place of one that is.
		if (!http_get(options->picture[index].url, &body, &len, PHOTO_MAX_BYTES, PHOTO_TIMEOUT_SECS) ||
			len >= PHOTO_MAX_BYTES || !cover_load_image_memory(body, len, 64, 64, COVER_FIT_COVER, &tried)) {
			free(body);
			return false;
		}
		cover_free(&tried);
	}
	bool ok = false;
	pthread_mutex_lock(&card);
	if (usb_card_hold()) {
		kept_t kept;
		kept_paths(storage_sd_root(), artist, &kept);
		make_dirs(storage_sd_root());
		if (own) {
			ok = unlink(kept.choice) == 0 || errno == ENOENT;
			unlink(kept.photo); // for albums without one, Deezer's again
		} else {
			const char *choice = none ? CHOICE_NONE : options->picture[index].url;
			ok = none || save(kept.photo, body, len);
			if (ok) {
				unlink(kept.choice); // that of the photo before, should this one not be written
				ok = save(kept.choice, choice, strlen(choice));
			}
		}
		usb_card_release();
	}
	pthread_mutex_unlock(&card);
	free(body);
	return ok;
}
