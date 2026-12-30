#include "mix.h"

#include "src/system/core/utils.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"

#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define MIX_POOL 60 // songs to choose from
#define MIX_ADD 10	// added at a time
#define MIX_LEFT 3	// when fewer than this many are to come
// Off the score of a song for each of its artist just added: more than luck gives
// one, less than being of the right kind does.
#define MIX_SAME_ARTIST 25
#define MIX_APART 5 // a song comes round again after this many others, at the least

// What is being read. The thread has all of it to itself until `ready`.
static struct {
	library_mix_t mix;
	library_mix_song_t songs[MIX_POOL];
	int count;
} *read_for;
static pthread_t thread;
static atomic_bool ready;

static void *reader(void *arg) {
	(void)arg;
	thread_be_low_priority("mix");
	struct timespec a, b;
	clock_gettime(CLOCK_MONOTONIC, &a);
	read_for->count = library_mix_pool(&read_for->mix, read_for->songs, MIX_POOL);
	clock_gettime(CLOCK_MONOTONIC, &b);
	fprintf(stderr, "mix: %d songs to choose from, in %ld ms\n", read_for->count,
			(long)(b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
	atomic_store(&ready, true);
	return NULL;
}

// Where the queue was when it was last asked for. With nothing found it is not
// asked again there, twice a second or at every press of next, for as long as
// the card is away.
static unsigned asked_revision;
static int asked_index = -1;

static bool wanted(void) {
	playback_mode_t mode = playlist_get_mode();
	return playlist_mix() && (playlist_revision() != asked_revision || playlist_current_index() != asked_index) && (mode == PLAYBACK_MODE_NORMAL || mode == PLAYBACK_MODE_SHUFFLE) &&
		   playlist_count() - 1 - playlist_current_index() < MIX_LEFT;
}

static bool ask(void) {
	read_for = calloc(1, sizeof(*read_for));
	if (!read_for) {
		return false;
	}
	asked_revision = playlist_revision();
	asked_index = playlist_current_index();
	read_for->mix = *playlist_mix();
	atomic_store(&ready, false);
	if (pthread_create(&thread, NULL, reader, NULL) != 0) {
		free(read_for);
		read_for = NULL;
		return false;
	}
	return true;
}

// What speaks against taking this song next, the least wins; -1 never. `place` is
// where it was queued last, `added` how many went in just now, whose artists are
// at the end of `artists` after that of the song before them.
static int against(const library_mix_song_t *song, int place, int count, const char *const *artists, int added) {
	int of_artist = 0;
	for (int i = 0; song->artist[0] && i <= added; i++) {
		of_artist += !strcasecmp(artists[i], song->artist);
	}
	bool other = !song->artist[0] || strcasecmp(artists[added], song->artist) != 0;

	// First what must not be if there is any way round it, then how well it fits.
	int worse;
	if (place < 0) {
		worse = !other ? 2 : song->heard ? 1 : 0;
	} else if (place < count - MIX_APART) {
		worse = other ? 3 : 4;
	} else if (place < count - 1) {
		worse = 5;
	} else {
		return -1;
	}
	return worse * 10000 + 1000 - song->score + MIX_SAME_ARTIST * of_artist;
}

static int add_songs(void) {
	int count = playlist_count(), places[MIX_POOL];
	char path[512], before[sizeof(read_for->songs[0].artist)] = "";
	for (int i = 0; i < read_for->count; i++) {
		places[i] = -1;
	}
	for (int at = 0; at < count; at++) {
		if (!playlist_path_at(at, path, sizeof(path))) {
			continue;
		}
		for (int i = 0; i < read_for->count; i++) {
			if (!strcasecmp(path, read_for->songs[i].path)) {
				places[i] = at;
				break;
			}
		}
	}
	if (playlist_path_at(count - 1, path, sizeof(path))) {
		library_track_names(path, NULL, 0, before, sizeof(before));
	}
	const char *artists[1 + MIX_ADD] = {before};
	int added = 0;
	while (added < MIX_ADD) {
		int best = -1, least = INT_MAX;
		for (int i = 0; i < read_for->count; i++) {
			int c = against(&read_for->songs[i], places[i], count, artists, added);
			if (c >= 0 && c < least) {
				least = c;
				best = i;
			}
		}
		if (best < 0 || !playlist_insert_at(read_for->songs[best].path, INT_MAX)) {
			break;
		}
		places[best] = count++;
		artists[++added] = read_for->songs[best].artist;
	}
	return added;
}

static bool take(void) {
	pthread_join(thread, NULL);
	const library_mix_t *mix = playlist_mix();
	bool came = mix && !memcmp(mix, &read_for->mix, sizeof(*mix)) && add_songs() > 0;
	if (came) {
		device_state_queue_changed();
	}
	free(read_for);
	read_for = NULL;
	return came;
}

bool mix_poll(void) {
	if (read_for) {
		return atomic_load(&ready) && take();
	}
	if (wanted()) {
		ask();
	}
	return false;
}

void mix_fill_now(void) {
	if (!playlist_mix() || !playlist_at_end()) {
		return;
	}
	if (read_for) {
		take(); // perhaps of the mix before this one
	}
	if (wanted() && ask()) {
		take();
	}
}

bool mix_start(library_filter_t filter, const char *value, const char *name, bool playing) {
	library_mix_t mix = {.filter = filter};
	snprintf(mix.value, sizeof(mix.value), "%s", value);
	snprintf(mix.name, sizeof(mix.name), "%s", name ? name : "");
	char first[512];
	if (!library_mix_first(&mix, first, sizeof(first))) {
		return false;
	}
	playlist_set_mode(PLAYBACK_MODE_NORMAL); // it is a shuffle already, and never comes to an end
	const char *const list[] = {first};
	if (playing) {
		playlist_load_paths(list, 1, 0);
	} else {
		device_state_play_list(list, 1, 0);
	}
	playlist_set_mix(&mix);
	device_state_queue_changed();
	mix_poll();
	return true;
}
