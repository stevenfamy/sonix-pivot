#include "fetchall.h"

#include <ctype.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include "src/gui/nowplaying/albumcover.h"
#include "src/gui/nowplaying/artistphoto.h"
#include "src/gui/shell/gui.h"
#include "src/system/audio/audio.h"
#include "src/system/core/utils.h"
#include "src/system/device/system.h"
#include "src/system/device/usb.h"
#include "src/system/library/cue.h"
#include "src/system/library/library.h"
#include "src/system/library/lrclib.h"
#include "src/system/library/lyrics.h"
#include "src/system/library/metadata.h"
#include "src/system/net/http.h"
#include "src/system/net/wifi.h"

#define NONE_SECS (30L * 24 * 3600)
#define ASK_PAUSE_MS 1000  // LRCLIB asks for no more than about 45 questions a minute
#define BUSY_PAUSE_MS 3000 // between tries at a busy MusicBrainz
#define OFFLINE_SECS 300   // without Wi-Fi before it gives up
#define SILENCE_SECS 30	   // after no answer; twice as long after the next, and so on
#define SILENCES 5		   // in a row before it gives up
#define BATTERY_LEAST 10   // percent
#define ROOM_LEAST (8LL * 1024 * 1024)
#define WINDOW 32
// ponytail: more than this in one run is left for the next; the paths are in RAM.
#define RUN_MOST 5000
#define COLLECT_TRIES 5 // a scan changes the library when it starts and when it ends

typedef struct {
	char *path, *name, *artist; // a song's, or an album's with the path of a song; an artist has only a name
} item_t;

static const char *const KINDS[FETCHALL_KINDS] = {"lyrics", "photos", "covers"};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
// Under the lock.
static bool active, counting;
static bool wanted[FETCHALL_KINDS];
static fetchall_status_t status[FETCHALL_KINDS] = {{.missing = -1}, {.missing = -1}, {.missing = -1}};
static unsigned runs; // begun so far
static void (*ended_cb)(void *kind);

static bool still_wanted(fetchall_kind_t kind) {
	pthread_mutex_lock(&lock);
	bool yes = wanted[kind];
	pthread_mutex_unlock(&lock);
	return yes;
}

// Sleeps, unless the run is stopped. True when it is still wanted. In short
// sleeps and not to a time of day, which moves when the clock is set.
static bool pause_ms(fetchall_kind_t kind, unsigned ms) {
	for (; ms > 0 && still_wanted(kind); ms -= ms < 100 ? ms : 100) {
		usleep((ms < 100 ? ms : 100) * 1000);
	}
	return still_wanted(kind);
}

static void set_state(fetchall_kind_t kind, fetchall_state_t state) {
	pthread_mutex_lock(&lock);
	status[kind].state = state;
	pthread_mutex_unlock(&lock);
}

// ---------------------------------------------------------------------------
// the songs and albums left alone
// ---------------------------------------------------------------------------

// By its tags as well, so that a song whose tags were put right is asked for
// again. FNV-1a.
static uint64_t item_key(const item_t *item) {
	const char *const parts[] = {item->path, item->name, item->artist};
	uint64_t hash = 14695981039346656037ULL;
	for (int i = 0; i < 3; i++) {
		const char *p = parts[i];
		do {
			hash = (hash ^ (unsigned char)*p) * 1099511628211ULL;
		} while (*p++);
	}
	return hash;
}

static int by_key(const void *a, const void *b) {
	uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
	return x < y ? -1 : x > y;
}

static void none_path(fetchall_kind_t kind, char *out, size_t size) {
	snprintf(out, size, "%s/.local/%s.none", storage_sd_root(), KINDS[kind]);
}

// Those noted within the month, sorted. The clock may have been set since, in
// either direction.
static uint64_t *none_read(fetchall_kind_t kind, int *count) {
	*count = 0;
	char path[320], line[80];
	none_path(kind, path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) {
		return NULL;
	}
	uint64_t *keys = NULL;
	int room = 0;
	while (fgets(line, sizeof(line), f)) {
		long long when;
		unsigned long long key;
		if (sscanf(line, "%lld %16llx", &when, &key) != 2 || llabs((long long)time(NULL) - when) >= NONE_SECS) {
			continue;
		}
		if (*count == room) {
			uint64_t *grown = realloc(keys, (size_t)(room += 512) * sizeof(*keys));
			if (!grown) {
				break;
			}
			keys = grown;
		}
		keys[(*count)++] = key;
	}
	fclose(f);
	if (keys) {
		qsort(keys, (size_t)*count, sizeof(*keys), by_key);
	}
	return keys;
}

// ponytail: only ever added to, some thirty bytes a song a month; write it anew
// without the old lines if it ever gets long.
static void none_note(fetchall_kind_t kind, const item_t *item) {
	char path[320];
	none_path(kind, path, sizeof(path));
	if (!usb_card_hold()) {
		return;
	}
	FILE *f = fopen(path, "a");
	if (f) {
		fprintf(f, "%lld %016llx\n", (long long)time(NULL), (unsigned long long)item_key(item));
		fclose(f);
	}
	usb_card_release();
}

// ---------------------------------------------------------------------------
// what is missing
// ---------------------------------------------------------------------------

typedef struct {
	item_t *items;
	int count;
} list_t;

static void item_free(item_t *item) {
	free(item->path);
	free(item->name);
	free(item->artist);
}

static void list_free(list_t *list) {
	for (int i = 0; i < list->count; i++) {
		item_free(&list->items[i]);
	}
	free(list->items);
	*list = (list_t){0};
}

static bool take_row(const char *name, const char *path, const char *artist, void *user) {
	list_t *window = user;
	item_t *item = &window->items[window->count];
	item->name = strdup(name ? name : "");
	item->path = strdup(path ? path : "");
	item->artist = strdup(artist ? artist : "");
	window->count++; // list_free() has it either way
	return item->name && item->path && item->artist;
}

static bool first_track(const char *name, const char *path, const char *artist, void *user) {
	(void)name, (void)artist;
	snprintf(user, 1024, "%s", path ? path : "");
	return false;
}

static bool is_missing(fetchall_kind_t kind, const item_t *item, const uint64_t *none, int none_count) {
	uint64_t key = item_key(item);
	if (none && bsearch(&key, none, (size_t)none_count, sizeof(key), by_key)) {
		return false;
	}
	if (kind == FETCHALL_LYRICS) {
		char sheet[1024];
		return cue_split_path(item->path, sheet, sizeof(sheet)) == 0 && !lyrics_beside(item->path, item->name);
	}
	if (kind == FETCHALL_COVERS) {
		return albumcover_missing(item->name, item->artist);
	}
	if (metadata_various_artists(item->name) || !artistphoto_missing(item->name, NULL)) {
		return false;
	}
	char track[1024] = "";
	library_for_each(LIBRARY_LIST_TRACKS, metadata_track_artist() ? LIBRARY_FILTER_ARTIST : LIBRARY_FILTER_ALBUM_ARTIST,
					 item->name, first_track, track);
	return artistphoto_missing(item->name, track);
}

// How many are missing, with up to RUN_MOST of them in `out` when that is not
// NULL. -1 when the library could not be read, or the run was stopped; `stale`
// when that is because a scan changed it meanwhile.
//
// In small windows, with the card looked at between them: the library is locked
// for as long as one is read, and the interface wants it too.
static int collect_once(fetchall_kind_t kind, list_t *out, bool *stale) {
	*stale = false;
	library_list_t rows = kind == FETCHALL_LYRICS	 ? LIBRARY_LIST_TRACKS
						  : kind == FETCHALL_COVERS	 ? LIBRARY_LIST_ALBUMS
						  : metadata_track_artist() ? LIBRARY_LIST_ARTISTS
													 : LIBRARY_LIST_ALBUM_ARTISTS;
	library_index_t *index = library_index_open(rows, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
	if (!index) {
		return -1;
	}
	int none_count = 0, missing = 0, total = library_index_count(index);
	uint64_t *none = kind == FETCHALL_PHOTOS ? NULL : none_read(kind, &none_count);
	for (int at = 0; at < total && missing >= 0; at += WINDOW) {
		item_t space[WINDOW] = {0};
		list_t window = {.items = space};
		int read = library_index_window(index, at, WINDOW, take_row, &window);
		if (read <= 0 || !storage_sd_ready() || (out && !still_wanted(kind))) {
			missing = -1;
		}
		for (int i = 0; i < read && missing >= 0; i++) {
			if (!is_missing(kind, &space[i], none, none_count)) {
				continue;
			}
			if (out && missing < RUN_MOST) {
				if (missing % 256 == 0) {
					item_t *grown = realloc(out->items, (size_t)(missing + 256) * sizeof(*grown));
					if (!grown) {
						missing = -1;
						break;
					}
					out->items = grown;
				}
				out->items[out->count++] = space[i];
				space[i] = (item_t){0};
			}
			missing++;
		}
		for (int i = 0; i < window.count; i++) {
			item_free(&space[i]);
		}
	}
	free(none);
	*stale = missing < 0 && library_index_stale(index);
	library_index_close(index);
	return missing;
}

static int collect(fetchall_kind_t kind, list_t *out) {
	int missing;
	bool stale;
	int tries = 0;
	do {
		if (out) {
			list_free(out);
			*out = (list_t){0};
		}
		missing = collect_once(kind, out, &stale);
	} while (stale && ++tries < COLLECT_TRIES);
	return missing;
}

static void *count_main(void *unused) {
	(void)unused;
	thread_be_low_priority("count missing");
	for (int kind = 0; kind < FETCHALL_KINDS; kind++) {
		pthread_mutex_lock(&lock);
		unsigned before = runs;
		pthread_mutex_unlock(&lock);
		int missing = collect((fetchall_kind_t)kind, NULL);
		pthread_mutex_lock(&lock);
		// A run keeps count itself, from the start of it.
		if (before == runs && (status[kind].state == FETCHALL_IDLE || status[kind].state == FETCHALL_QUEUED)) {
			status[kind].missing = missing;
		}
		pthread_mutex_unlock(&lock);
	}
	pthread_mutex_lock(&lock);
	counting = false;
	pthread_mutex_unlock(&lock);
	return NULL;
}

// ---------------------------------------------------------------------------
// one of them
// ---------------------------------------------------------------------------

// No answer; everything else is a result.
#define SILENT ((fetchall_result_t) - 1)

static fetchall_result_t fetch_lyrics(const item_t *song) {
	if (access(song->path, R_OK) != 0 || lyrics_beside(song->path, song->name)) {
		return FETCHALL_MISSED; // deleted, or found by hand meanwhile
	}
	char *own = metadata_read_lyrics(song->path);
	bool carries = own && own[0];
	free(own);
	if (carries) {
		none_note(FETCHALL_LYRICS, song);
		return FETCHALL_IN_FILE;
	}

	song_metadata_t tags;
	metadata_read(song->path, &tags);
	int duration = (int)(audio_file_duration(song->path) + 0.5);
	// The performer is who LRCLIB files it under; the album's artist where that is
	// a list of guests.
	const char *names[] = {tags.artist, tags.album_artist};
	lrclib_result_t result = LRCLIB_NO_TAGS;
	lrclib_record_t record = {0};
	for (int i = 0; i < 2; i++) {
		if (!names[i][0] || (i && (strcasecmp(names[0], names[1]) == 0 || metadata_various_artists(names[1])))) {
			continue;
		}
		if (!pause_ms(FETCHALL_LYRICS, ASK_PAUSE_MS)) {
			return FETCHALL_MISSED;
		}
		result = lrclib_get(tags.title, names[i], duration, &record);
		if (result != LRCLIB_NOT_FOUND) {
			break;
		}
	}
	if (result == LRCLIB_NETWORK) {
		return SILENT;
	}
	if (result == LRCLIB_OK) {
		// Not over a file that was put there while LRCLIB was looking.
		bool saved = !lyrics_beside(song->path, song->name) && lrclib_save(song->path, record.text);
		free(record.text);
		return !saved ? FETCHALL_MISSED : record.synced ? FETCHALL_SAVED : FETCHALL_SAVED_PLAIN;
	}
	none_note(FETCHALL_LYRICS, song);
	return result == LRCLIB_INSTRUMENTAL ? FETCHALL_INSTRUMENTAL : FETCHALL_NOT_FOUND;
}

static bool wait_while_busy(void *kind) { return pause_ms((fetchall_kind_t)(intptr_t)kind, BUSY_PAUSE_MS); }

static fetchall_result_t fetch_photo(const item_t *artist) {
	if (!pause_ms(FETCHALL_PHOTOS, ASK_PAUSE_MS)) {
		return FETCHALL_MISSED;
	}
	switch (artistphoto_download(artist->name, wait_while_busy, (void *)FETCHALL_PHOTOS)) {
	case DEEZER_OK:
		return FETCHALL_SAVED;
	case DEEZER_NOT_FOUND:
		return FETCHALL_NOT_FOUND;
	case DEEZER_NETWORK:
		return SILENT;
	default:
		return FETCHALL_MISSED;
	}
}

static fetchall_result_t fetch_cover(const item_t *album) {
	if (!pause_ms(FETCHALL_COVERS, ASK_PAUSE_MS)) {
		return FETCHALL_MISSED;
	}
	switch (albumcover_download(album->name, album->artist, wait_while_busy, (void *)FETCHALL_COVERS)) {
	case ALBUMCOVER_SAVED:
		return FETCHALL_SAVED;
	case ALBUMCOVER_IN_SONGS:
		none_note(FETCHALL_COVERS, album);
		return FETCHALL_IN_FILE;
	case ALBUMCOVER_NOT_FOUND:
		none_note(FETCHALL_COVERS, album);
		return FETCHALL_NOT_FOUND;
	case ALBUMCOVER_NETWORK:
		return SILENT;
	default:
		return FETCHALL_MISSED;
	}
}

static fetchall_result_t fetch(fetchall_kind_t kind, const item_t *item) {
	return kind == FETCHALL_LYRICS ? fetch_lyrics(item) : kind == FETCHALL_PHOTOS ? fetch_photo(item) : fetch_cover(item);
}

// ---------------------------------------------------------------------------
// a run
// ---------------------------------------------------------------------------

// FETCHALL_DONE when the next one may be fetched, else why not. Waits for a
// Wi-Fi network that is away for a while.
static fetchall_end_t may_go_on(fetchall_kind_t kind) {
	for (int waited = 0;; waited += 2) {
		if (!still_wanted(kind)) {
			return FETCHALL_STOPPED;
		}
		struct statvfs card;
		if (!storage_sd_ready() || !storage_sd_writable() ||
			(statvfs(storage_sd_root(), &card) == 0 && (long long)card.f_bavail * (long long)card.f_frsize < ROOM_LEAST)) {
			return FETCHALL_NO_CARD;
		}
		const char *battery = read_battery_percent();
		if (isdigit((unsigned char)battery[0]) && atoi(battery) < BATTERY_LEAST && !read_battery_charging()) {
			return FETCHALL_BATTERY;
		}
		wifi_status_t wifi;
		wifi_get_status(&wifi);
		if (wifi.state == WIFI_STATE_CONNECTED) {
			set_state(kind, FETCHALL_RUNNING);
			return FETCHALL_DONE;
		}
		if (!wifi_get_enabled() || waited >= OFFLINE_SECS) {
			return FETCHALL_NO_WIFI;
		}
		set_state(kind, FETCHALL_WAITING);
		pause_ms(kind, 2000);
	}
}

static void note_looking(fetchall_kind_t kind, const item_t *item) {
	pthread_mutex_lock(&lock);
	fetchall_status_t *s = &status[kind];
	memmove(s->recent + 1, s->recent, sizeof(s->recent) - sizeof(s->recent[0]));
	library_album_title(item->name, s->recent[0].name, sizeof(s->recent[0].name)); // a name without a key stays as it is
	s->recent[0].result = FETCHALL_LOOKING;
	if (s->recent_count < FETCHALL_RECENT) {
		s->recent_count++;
	}
	pthread_mutex_unlock(&lock);
}

// Only while one is asked for is there one being looked at.
static void drop_looking(fetchall_kind_t kind) {
	pthread_mutex_lock(&lock);
	fetchall_status_t *s = &status[kind];
	if (s->recent_count && s->recent[0].result == FETCHALL_LOOKING) {
		memmove(s->recent, s->recent + 1, sizeof(s->recent) - sizeof(s->recent[0]));
		s->recent_count--;
	}
	pthread_mutex_unlock(&lock);
}

static fetchall_end_t run(fetchall_kind_t kind) {
	pthread_mutex_lock(&lock);
	runs++;
	status[kind] = (fetchall_status_t){.state = FETCHALL_RUNNING, .missing = status[kind].missing, .minutes_left = -1};
	pthread_mutex_unlock(&lock);

	fetchall_end_t end = may_go_on(kind);
	list_t list = {0};
	if (end == FETCHALL_DONE) {
		int missing = collect(kind, &list);
		if (missing < 0) {
			end = still_wanted(kind) ? FETCHALL_NO_CARD : FETCHALL_STOPPED;
		} else {
			pthread_mutex_lock(&lock);
			status[kind].missing = missing;
			status[kind].todo = list.count;
			pthread_mutex_unlock(&lock);
		}
	}

	int silences = 0;
	double busy_secs = 0;
	for (int i = 0; end == FETCHALL_DONE && i < list.count;) {
		if ((end = may_go_on(kind)) != FETCHALL_DONE) {
			break;
		}
		struct timespec before, after;
		clock_gettime(CLOCK_MONOTONIC, &before);
		note_looking(kind, &list.items[i]);
		fetchall_result_t result = fetch(kind, &list.items[i]);
		if (!still_wanted(kind) && (result == SILENT || result == FETCHALL_MISSED)) {
			end = FETCHALL_STOPPED;
			break;
		}
		if (result == SILENT) {
			int asked_for = http_last_retry_after();
			drop_looking(kind);
			if (++silences >= SILENCES) {
				end = FETCHALL_NO_ANSWER;
				break;
			}
			set_state(kind, FETCHALL_WAITING);
			int secs = SILENCE_SECS << (silences - 1);
			// A little more than asked for, as LRCLIB would have it.
			// In short steps, or a card changed meanwhile would go unnoticed.
			for (int left = asked_for > secs ? asked_for + 3 : secs; left > 0 && end == FETCHALL_DONE; left -= 2) {
				if (!storage_sd_ready()) {
					end = FETCHALL_NO_CARD;
				} else if (!pause_ms(kind, 2000)) {
					break;
				}
			}
			continue; // the same one again
		}
		silences = 0;
		i++;
		clock_gettime(CLOCK_MONOTONIC, &after);
		busy_secs += (double)(after.tv_sec - before.tv_sec) + (double)(after.tv_nsec - before.tv_nsec) / 1e9;
		pthread_mutex_lock(&lock);
		fetchall_status_t *s = &status[kind];
		s->recent[0].result = result;
		s->done = i;
		s->saved += result == FETCHALL_SAVED || result == FETCHALL_SAVED_PLAIN;
		s->missing -= result != FETCHALL_MISSED;
		if (i >= 5) {
			s->minutes_left = (int)(busy_secs / i * (list.count - i) / 60 + 1);
		}
		pthread_mutex_unlock(&lock);
	}
	drop_looking(kind);
	list_free(&list);
	return end;
}

// The first that is wanted, FETCHALL_KINDS for none. Under the lock.
static fetchall_kind_t next_kind(void) {
	int kind = 0;
	while (kind < FETCHALL_KINDS && !wanted[kind]) {
		kind++;
	}
	return (fetchall_kind_t)kind;
}

static void *worker_main(void *unused) {
	(void)unused;
	thread_be_background("download all");
	pthread_mutex_lock(&lock);
	for (fetchall_kind_t kind; (kind = next_kind()) != FETCHALL_KINDS;) {
		pthread_mutex_unlock(&lock);
		fetchall_end_t end = run(kind);
		pthread_mutex_lock(&lock);
		if (end == FETCHALL_STOPPED && wanted[kind]) {
			continue; // stopped, and started again before it had noticed
		}
		wanted[kind] = false;
		status[kind].state = FETCHALL_IDLE;
		status[kind].end = end;
		void (*tell)(void *) = end == FETCHALL_STOPPED ? NULL : ended_cb;
		pthread_mutex_unlock(&lock);
		fprintf(stderr, "fetchall: %s ended (%d)\n", KINDS[kind], (int)end);
		if (tell) {
			gui_post(tell, (void *)(intptr_t)kind);
		}
		pthread_mutex_lock(&lock);
	}
	active = false;
	pthread_mutex_unlock(&lock);
	return NULL;
}

// ---------------------------------------------------------------------------

static bool start_thread(void *(*body)(void *)) {
	pthread_t thread;
	if (pthread_create(&thread, NULL, body, NULL) != 0) {
		return false;
	}
	pthread_detach(thread);
	return true;
}

void fetchall_set_ended(void (*ended)(void *kind)) { ended_cb = ended; }

void fetchall_count(void) {
	pthread_mutex_lock(&lock);
	if (!counting) {
		counting = start_thread(count_main);
	}
	pthread_mutex_unlock(&lock);
}

void fetchall_start(fetchall_kind_t kind) {
	pthread_mutex_lock(&lock);
	if (!wanted[kind]) {
		wanted[kind] = true;
		if (status[kind].state == FETCHALL_IDLE) {
			status[kind].state = FETCHALL_QUEUED;
		}
		if (!active && !(active = start_thread(worker_main))) {
			wanted[kind] = false;
			status[kind].state = FETCHALL_IDLE;
		}
	}
	pthread_mutex_unlock(&lock);
}

void fetchall_stop(fetchall_kind_t kind) {
	pthread_mutex_lock(&lock);
	wanted[kind] = false;
	if (status[kind].state == FETCHALL_QUEUED) {
		status[kind].state = FETCHALL_IDLE;
	}
	pthread_mutex_unlock(&lock);
}

void fetchall_status(fetchall_kind_t kind, fetchall_status_t *out) {
	pthread_mutex_lock(&lock);
	*out = status[kind];
	if (!wanted[kind] && out->state != FETCHALL_IDLE) { // on its way out
		out->state = FETCHALL_IDLE;
		out->end = FETCHALL_STOPPED;
	}
	pthread_mutex_unlock(&lock);
}

bool fetchall_busy(void) {
	pthread_mutex_lock(&lock);
	bool busy = active;
	pthread_mutex_unlock(&lock);
	return busy;
}
