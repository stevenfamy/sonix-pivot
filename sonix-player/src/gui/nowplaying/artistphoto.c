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
#include "src/system/library/deezer.h"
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

// The user's own picture. Never from the root of the card, which is nobody's
// folder.
static bool load_own(job_t *job) {
	static const char *const names[] = {"artist.jpg", "artist.jpeg", "artist.png"};
	size_t root_len = strlen(job->root);
	char folder[512], path[560];
	snprintf(folder, sizeof(folder), "%s", job->track);
	for (int up = 0; up <= PHOTO_FOLDERS_UP; up++) {
		char *slash = strrchr(folder, '/');
		if (!slash) {
			return false;
		}
		*slash = '\0';
		if (strncmp(folder, job->root, root_len) != 0 || strlen(folder) <= root_len) {
			return false;
		}
		for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
			snprintf(path, sizeof(path), "%s/%s", folder, names[i]);
			if (load(job, path)) {
				return true;
			}
		}
	}
	return false;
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

static bool fetch(job_t *job, const char *path, const char *none) {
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
	char *body = NULL;
	size_t len = 0;
	if (result == DEEZER_OK && !http_get(url, &body, &len, PHOTO_MAX_BYTES, PHOTO_TIMEOUT_SECS)) {
		result = DEEZER_NETWORK;
	}
	failed_at = result == DEEZER_NETWORK ? now.tv_sec : 0;
	bool jpeg = body && len > 3 && len < PHOTO_MAX_BYTES && memcmp(body, "\xFF\xD8\xFF", 3) == 0;
	bool saved = false;
	if (storage_sd_ready() && storage_sd_writable()) { // it may have gone while Deezer answered
		char dir[320];
		snprintf(dir, sizeof(dir), "%s/.local", job->root);
		mkdir(dir, 0777);
		snprintf(dir, sizeof(dir), "%s/" PHOTO_DIR, job->root);
		mkdir(dir, 0777);
		if (jpeg) {
			saved = save(path, body, len);
			unlink(none);
		} else if (result == DEEZER_NOT_FOUND) {
			unlink(none); // so that its date is today's
			save(none, "", 0);
		}
	}
	free(body);
	fprintf(stderr, "artistphoto: '%s': %s\n", job->artist,
			saved						   ? "saved"
			: result == DEEZER_NOT_FOUND ? "Deezer has none"
			: result == DEEZER_ASK_AGAIN ? "MusicBrainz did not answer"
										 : "not downloaded");
	return saved;
}

static bool find(job_t *job) {
	if (load_own(job)) {
		return true;
	}
	char key[256], hash[MD5_HEX_LEN], path[400], none[400];
	deezer_name_key(job->artist, key, sizeof(key));
	md5_hex(key, strlen(key), hash);
	snprintf(path, sizeof(path), "%s/" PHOTO_DIR "/%s.jpg", job->root, hash);
	snprintf(none, sizeof(none), "%s/" PHOTO_DIR "/%s.unknown", job->root, hash);
	if (load(job, path)) {
		return true;
	}
	if (access(path, F_OK) == 0 || known_none(none)) {
		return false; // one that does not decode would not the next time either
	}
	wifi_status_t wifi;
	wifi_get_status(&wifi);
	return wifi.state == WIFI_STATE_CONNECTED && settle(job, PHOTO_SETTLE_MS) && fetch(job, path, none) && load(job, path);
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
