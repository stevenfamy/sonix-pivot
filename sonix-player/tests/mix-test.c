// Which songs a mix goes on with, and how it keeps the queue filled, against a
// real library file and the real queue.
#include <assert.h>
#include "src/system/library/library.c"
#include "src/system/playback/mix.h"
#include "src/system/playback/playlist.h"

static char file[512], card[512];
static int saved, played;

// What the player around the queue would do.
static struct { char key[32]; long value; } settings[16];
long config_get_int(const char *s, const char *k, long fallback) {
	(void)s;
	for (int i = 0; i < 16; i++) if (!strcmp(settings[i].key, k)) return settings[i].value;
	return fallback;
}
void config_set_int(const char *s, const char *k, long v) {
	(void)s;
	int i = 0;
	while (settings[i].key[0] && strcmp(settings[i].key, k)) i++;
	snprintf(settings[i].key, sizeof(settings[i].key), "%s", k);
	settings[i].value = v;
}
bool config_save(void) { return true; }
void thread_be_low_priority(const char *name) { (void)name; }
void device_state_queue_changed(void) { saved++; }
void device_state_play_list(const char *const *list, int count, int start) {
	playlist_load_paths(list, count, start);
	played++;
}

static bool no_music; // a book, an episode, a station: no mix goes on from it
bool device_state_mix_song(library_mix_t *out) {
	*out = (library_mix_t){.filter = LIBRARY_FILTER_NONE, .name = "Last"};
	return !no_music && playlist_current_path(out->value, sizeof(out->value));
}

static void add(int id, const char *artist, const char *album, const char *genre, int year) {
	char *sql = sqlite3_mprintf("INSERT INTO MEDIA_TABLE(id,cue_id,path,name,artist,album,album_key,genre,year)"
								" VALUES(%d,0,'%q/%d.flac','%d',%Q,%Q,'k',%Q,%d)",
								id, card, id, id, artist, album, genre, year);
	assert(exec(sql));
	sqlite3_free(sql);
	char path[600];
	snprintf(path, sizeof(path), "%s/%d.flac", card, id);
	FILE *f = fopen(path, "w");
	assert(f);
	fclose(f);
}

static void empty(void) {
	assert(exec("DELETE FROM MEDIA_TABLE") && exec("DELETE FROM PLAY_HISTORY") && exec("DELETE FROM GENRE_LINK"));
	genre_links = false;
	playlist_clear();
}

static const char *song(int id) {
	static char path[600];
	snprintf(path, sizeof(path), "%s/%d.flac", card, id);
	return path;
}

static int id_of(const char *path) { return atoi(strrchr(path, '/') + 1); }

static int queued(int i) {
	char path[512];
	assert(playlist_path_at(i, path, sizeof(path)));
	return id_of(path);
}

static library_mix_t from(library_filter_t filter, const char *value) {
	library_mix_t m = {.filter = filter};
	snprintf(m.value, sizeof(m.value), "%s", value);
	return m;
}

// 40 rock songs by ten artists (1-40), 40 of jazz by ten others (101-140).
static void two_genres(void) {
	empty();
	for (int i = 0; i < 40; i++) {
		char artist[16], jazz[16];
		snprintf(artist, sizeof(artist), "R%d", i % 10);
		snprintf(jazz, sizeof(jazz), "J%d", i % 10);
		add(1 + i, artist, artist, "Rock", 1990 + i % 5);
		add(101 + i, jazz, jazz, "Jazz", 1960);
	}
}

static void check_pool(void) {
	static library_mix_song_t pool[60];
	two_genres();
	library_mix_t m = from(LIBRARY_FILTER_NONE, song(1));
	int n = library_mix_pool(&m, pool, 60);
	assert(n >= 40);
	bool seen[200] = {false};
	for (int i = 0; i < n; i++) {
		int id = id_of(pool[i].path);
		assert(!seen[id]);
		seen[id] = true;
		assert(!pool[i].heard);
		if (i < 40) assert(id <= 40); // its own kind first
	}
	// What was heard lately comes last, and says so.
	for (int i = 2; i <= 21; i++) {
		library_history_add(song(i), "", "", 0);
	}
	n = library_mix_pool(&m, pool, 60);
	for (int i = 0; i < n; i++) {
		int id = id_of(pool[i].path);
		assert(pool[i].heard == (id >= 2 && id <= 21));
		assert(!i || pool[i].heard >= pool[i - 1].heard);
	}
	// A file that has gone from the card is not offered.
	remove(song(30));
	n = library_mix_pool(&m, pool, 60);
	for (int i = 0; i < n; i++) assert(id_of(pool[i].path) != 30);

	// By an artist and by an album; an artist of two genres is of both.
	m = from(LIBRARY_FILTER_ARTIST, "J3");
	library_mix_pool(&m, pool, 60);
	for (int i = 0; i < 20; i++) assert(id_of(pool[i].path) > 100);
	m = from(LIBRARY_FILTER_ALBUM, "R3\x1fk");
	library_mix_pool(&m, pool, 60);
	for (int i = 0; i < 15; i++) assert(id_of(pool[i].path) <= 40);
	char first[512];
	for (int i = 0; i < 10; i++) assert(library_mix_first(&m, first, sizeof(first)) && (id_of(first) - 1) % 10 == 3);

	// A tag that splits: the song is of each of its genres, and finds both.
	add(50, "S", "S", "Rock; Jazz", 0);
	char *link = sqlite3_mprintf("INSERT INTO GENRE_LINK VALUES('%q','Rock'),('%q','Jazz')", song(50), song(50));
	assert(exec(link));
	sqlite3_free(link);
	genre_links = true;
	m = from(LIBRARY_FILTER_NONE, song(50));
	n = library_mix_pool(&m, pool, 60);
	int rock = 0, jazz = 0;
	for (int i = 0; i < n; i++) *(id_of(pool[i].path) > 100 ? &jazz : &rock) += 1;
	assert(rock > 5 && jazz > 5);
	m = from(LIBRARY_FILTER_NONE, song(1));
	bool found = false;
	for (int tries = 0; tries < 20 && !found; tries++) {
		n = library_mix_pool(&m, pool, 60);
		for (int i = 0; i < n; i++) found |= id_of(pool[i].path) == 50;
	}
	assert(found);

	// No genre: by the years, and then anything at all.
	empty();
	for (int i = 1; i <= 100; i++) add(i, "", "", i % 2 ? "" : "Other", i <= 70 ? 1975 : 2015);
	m = from(LIBRARY_FILTER_NONE, song(1));
	n = library_mix_pool(&m, pool, 60);
	assert(n == 60);
	for (int i = 0; i < n; i++) assert(id_of(pool[i].path) <= 70);
	// A song the library does not know still gets a mix of whatever there is.
	m = from(LIBRARY_FILTER_NONE, "/nowhere.flac");
	assert(library_mix_pool(&m, pool, 60) == 60);
	assert(!library_mix_first(&(library_mix_t){LIBRARY_FILTER_ARTIST, "nobody", ""}, first, sizeof(first)));
}

// By the timer, off this thread.
static void fill_from(int before, int after) {
	assert(playlist_count() == before);
	for (int i = 0; i < 500 && !mix_poll(true); i++) {
		usleep(10000);
	}
	assert(playlist_count() == after);
}
static void fill(void) { fill_from(playlist_count(), playlist_count() + 10); }

static void check_queue(void) {
	two_genres();
	playlist_set_mode(PLAYBACK_MODE_SHUFFLE_REPEAT);
	saved = played = 0;
	assert(mix_start(LIBRARY_FILTER_NONE, song(1), "One", false));
	assert(played == 1 && playlist_get_mode() == PLAYBACK_MODE_NORMAL);
	assert(queued(0) == 1 && playlist_current_index() == 0);
	assert(playlist_mix() && !strcmp(playlist_mix()->name, "One"));
	mix_fill_now(); // the song is at its end already
	assert(saved > 0 && playlist_count() == 11 && playlist_current_index() == 0);
	// Its own kind, none twice, and ten artists.
	bool song_seen[200] = {false}, artist_seen[10] = {false};
	for (int i = 0; i < 11; i++) {
		int id = queued(i);
		assert(id <= 40 && !song_seen[id]);
		song_seen[id] = true;
		if (i && i < 10) {
			assert(!artist_seen[(id - 1) % 10]);
			artist_seen[(id - 1) % 10] = true;
		}
	}
	// Enough to come: nothing is added until fewer than three are left.
	playlist_set_current(7);
	for (int i = 0; i < 20; i++) {
		assert(!mix_poll(true));
		usleep(2000);
	}
	playlist_set_current(8);
	fill();
	assert(playlist_count() == 21);
	playlist_set_current(20);
	mix_fill_now();
	assert(playlist_count() == 31);
	// Not while something repeats, and again when it no longer does.
	playlist_set_current(30);
	playlist_set_mode(PLAYBACK_MODE_REPEAT_ALL);
	mix_fill_now();
	assert(playlist_count() == 31);
	playlist_set_mode(PLAYBACK_MODE_NORMAL);
	playlist_set_current(30);
	fill();

	// Taking a song out, moving one or adding one leaves it a mix.
	assert(playlist_remove((int[]){1}, 1) && playlist_mix());
	assert(playlist_move(2, 4) && playlist_mix());
	assert(playlist_insert_next(song(140)) && playlist_mix());
	// Back from the first song stays on it, and does not go round to the last.
	char path[512];
	playlist_set_current(0);
	assert(playlist_prev(path, sizeof(path)) && playlist_current_index() == 0);
	// Another queue is no mix, and what was being read for this one is dropped.
	playlist_set_current(playlist_count() - 1);
	mix_poll(true);
	const char *other = song(101);
	playlist_load_paths(&other, 1, 0);
	assert(!playlist_mix());
	for (int i = 0; i < 50; i++) {
		mix_poll(true);
		usleep(2000);
	}
	assert(playlist_count() == 1);

	// From the song that plays: the sound is left alone.
	played = 0;
	assert(mix_start(LIBRARY_FILTER_NONE, song(101), "x", true) && played == 0 && queued(0) == 101);
	assert(!mix_start(LIBRARY_FILTER_ARTIST, "nobody", "x", false));
	assert(playlist_mix() && queued(0) == 101); // left as it was
	assert(mix_start(LIBRARY_FILTER_ARTIST, "R4", "R4", false) && (queued(0) - 1) % 10 == 4);
}

// The same song never follows itself, and it goes on for as long as it can.
static void check_small(void) {
	for (int size = 1; size <= 12; size++) {
		empty();
		for (int i = 1; i <= size; i++) {
			add(i, i % 2 ? "A" : "B", "", "Rock", 2000);
			library_history_add(song(i), "", "", 0);
		}
		assert(mix_start(LIBRARY_FILTER_NONE, song(1), "", false));
		mix_fill_now();
		assert(playlist_count() == (size == 1 ? 1 : 11));
		for (int i = 1; i < playlist_count(); i++) {
			assert(queued(i) != queued(i - 1));
		}
		if (size == 12) {
			bool seen[13] = {false};
			for (int i = 0; i < 11; i++) {
				assert(!seen[queued(i)]);
				seen[queued(i)] = true;
			}
		}
	}
}

static void settle(bool playing) {
	for (int i = 0; i < 50; i++) {
		mix_poll(playing);
		usleep(2000);
	}
}

// An album of songs 1, 11, 21, 31 (or the first `count` songs) with its last playing.
static void at_last(int count) {
	static char paths[80][600];
	const char *list[80];
	for (int i = 0; i < count; i++) {
		snprintf(paths[i], sizeof(paths[i]), "%s", song(count == 4 ? 1 + i * 10 : 1 + i));
		list[i] = paths[i];
	}
	playlist_load_paths(list, count, count - 1);
}

// What a queue does at its end, by the setting.
static void check_end(void) {
	// The two switches there were, read once.
	memset(settings, 0, sizeof(settings));
	assert(playlist_queue_end() == QUEUE_END_STOP);
	const char *const old[] = {"album_chaining", "folder_chaining"};
	for (int i = 0; i < 2; i++) {
		memset(settings, 0, sizeof(settings));
		config_set_int("player", old[i], 1);
		assert(playlist_queue_end() == QUEUE_END_NEXT);
		config_set_int("player", old[i], 0);
		assert(playlist_queue_end() == QUEUE_END_NEXT);
		playlist_set_queue_end(QUEUE_END_STOP);
		config_set_int("player", old[i], 1);
		assert(playlist_queue_end() == QUEUE_END_STOP);
	}
	memset(settings, 0, sizeof(settings));
	config_set_int("player", "queue_end", 77);
	assert(playlist_queue_end() == QUEUE_END_STOP);

	two_genres();
	playlist_set_mode(PLAYBACK_MODE_NORMAL);
	char path[512];

	// Stop, and the next album: no songs come.
	for (int end = QUEUE_END_STOP; end <= QUEUE_END_NEXT; end++) {
		playlist_set_queue_end(end);
		at_last(4);
		settle(true);
		mix_fill_now();
		assert(playlist_count() == 4 && !playlist_mix());
	}

	// Similar songs: there before the last one ends, with what was played still behind it.
	playlist_set_queue_end(QUEUE_END_SIMILAR);
	at_last(4);
	saved = 0;
	playlist_set_current(2); // not the last yet
	settle(true);
	assert(playlist_count() == 4 && !playlist_mix());
	playlist_set_current(3);
	settle(false); // nor while nothing plays
	assert(playlist_count() == 4 && !playlist_mix());
	fill();
	assert(saved > 0 && playlist_mix() && !strcmp(playlist_mix()->name, "Last") &&
		   !strcmp(playlist_mix()->value, song(31)));
	assert(playlist_current_index() == 3 && queued(0) == 1 && queued(3) == 31 && playlist_is_custom());
	for (int i = 4; i < 14; i++) assert(queued(i) <= 40 && (queued(i) - 1) % 10 != 0); // its kind, none of the album
	assert(playlist_peek_auto(path, sizeof(path)) && !strcmp(path, song(queued(4))));
	assert(playlist_peek_second(path, sizeof(path)) && !strcmp(path, song(queued(5))));
	assert(playlist_prev(path, sizeof(path)) && !strcmp(path, song(21)));
	// And on from there as any mix.
	playlist_set_current(11);
	fill();
	assert(playlist_count() == 24);

	// The next key at the end at once.
	at_last(4);
	mix_fill_now();
	assert(playlist_count() == 14 && playlist_next(path, sizeof(path)) && playlist_current_index() == 4);

	// Not from a book or a station, nor while repeating; each is asked again after.
	at_last(4);
	no_music = true;
	settle(true);
	mix_fill_now();
	assert(playlist_count() == 4 && !playlist_mix());
	no_music = false;
	const playback_mode_t never[] = {PLAYBACK_MODE_REPEAT_ALL, PLAYBACK_MODE_REPEAT_ONE, PLAYBACK_MODE_SHUFFLE_REPEAT};
	for (int i = 0; i < 3; i++) {
		playlist_set_mode(never[i]);
		at_last(4);
		playlist_set_current(3);
		settle(true);
		mix_fill_now();
		assert(playlist_count() == 4 && !playlist_mix());
	}
	playlist_set_mode(PLAYBACK_MODE_NORMAL);
	at_last(4);
	fill();

	// Changed its mind while the songs were looked up, and back again.
	at_last(4);
	mix_poll(true);
	playlist_set_queue_end(QUEUE_END_STOP);
	settle(true);
	assert(playlist_count() == 4 && !playlist_mix());
	playlist_set_queue_end(QUEUE_END_SIMILAR);
	fill();
	// Or queued a song itself.
	at_last(4);
	mix_poll(true);
	playlist_insert_next(song(140));
	settle(true);
	assert(playlist_count() == 5 && !playlist_mix());

	// Shuffled once through: the order it was played in stays, and so does shuffle.
	playlist_set_mode(PLAYBACK_MODE_SHUFFLE);
	at_last(4);
	playlist_set_current(3);
	int order[4];
	for (int i = 0; i < 4; i++) order[i] = queued(i);
	fill();
	for (int i = 0; i < 4; i++) assert(queued(i) == order[i]);
	assert(playlist_get_mode() == PLAYBACK_MODE_SHUFFLE && playlist_current_index() == 3);
	playlist_set_mode(PLAYBACK_MODE_NORMAL);
	for (int i = 0; i < 4; i++) assert(queued(i) == order[i]);

	// Of a long queue only the last fifty stay behind it.
	at_last(80);
	fill_from(80, 60);
	assert(playlist_current_index() == 49 && queued(0) == 31);
	library_index_t *ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
	assert(library_index_count(ix) == 80 && playlist_load_index(ix, 79));
	int last = queued(79);
	fill_from(80, 60);
	assert(!playlist_is_library_backed() && playlist_current_index() == 49 && queued(49) == last);

	// A library of nothing else: it stops there, and the queue is as it was.
	empty();
	add(1, "A", "", "Rock", 2000);
	const char *one = song(1);
	playlist_load_paths(&one, 1, 0);
	settle(true);
	mix_fill_now();
	assert(playlist_count() == 1 && !playlist_mix());
	playlist_set_queue_end(QUEUE_END_STOP);
}

static void check_saved(void) {
	library_mix_t m = {LIBRARY_FILTER_ALBUM, "It's\x1fk", "It's"}, back;
	library_queue_save_mix(&m);
	assert(library_queue_load_mix(&back) && back.filter == m.filter && !strcmp(back.value, m.value) &&
		   !strcmp(back.name, m.name));
	library_queue_save_mix(NULL);
	assert(!library_queue_load_mix(&back));
}

static void print_time(void) {
	empty();
	char sheet[600], sql[1024];
	snprintf(sheet, sizeof(sheet), "%s/x.cue", card);
	fclose(fopen(sheet, "w"));
	snprintf(sql, sizeof(sql),
			 "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<30000)"
			 " INSERT INTO MEDIA_TABLE(id,cue_id,path,name,artist,album,genre,year)"
			 " SELECT i,0,'%s?track='||(1+i%%90),'n','a'||(i%%900),'b','g'||(i%%4),1960+i%%60 FROM n",
			 sheet);
	assert(exec("BEGIN") && exec(sql) && exec("COMMIT"));
	for (size_t i = 0; i < sizeof(SORT_INDEXES) / sizeof(SORT_INDEXES[0]); i++) exec(SORT_INDEXES[i]);
	static library_mix_song_t pool[60];
	library_mix_t m = from(LIBRARY_FILTER_NONE, strcat(sheet, "?track=77"));
	struct timespec a, b;
	clock_gettime(CLOCK_MONOTONIC, &a);
	int n = library_mix_pool(&m, pool, 60);
	clock_gettime(CLOCK_MONOTONIC, &b);
	assert(n == 60);
	printf("30000 songs: %.1f ms\n", (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6);
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(card, sizeof(card), "%s", argv[1]);
	snprintf(file, sizeof(file), "%s/library.db", argv[1]);
	assert(db_open_file(file));
	check_pool();
	check_queue();
	check_small();
	check_end();
	check_saved();
	print_time();
	puts("PASS: mix: what fits, heard last, split tags, no tags, top-up, repeat, small libraries, the end of a queue, saved");
	return 0;
}
