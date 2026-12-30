// The rules of a smart playlist against a real library file.
#include <assert.h>
#include "src/system/library/library.c"

#define DAY 86400

static char file[512];

static void opened(void) { assert(db_open_file(file)); }

static void closed(void) {
	sqlite3_close(db);
	db = NULL;
}

// `sets` are given with '|' between the names.
static library_smart_t made(const char *genres, const char *artists, const char *decades) {
	library_smart_t s = {0};
	const char *from[LIBRARY_SMART_SETS] = {genres, artists, decades};
	for (int i = 0; i < LIBRARY_SMART_SETS; i++) {
		snprintf(s.sets[i], sizeof(s.sets[i]), "%s", from[i] ? from[i] : "");
		for (char *c = s.sets[i]; *c; c++) {
			if (*c == '|') *c = LIBRARY_SMART_SEP;
		}
	}
	s.picks[LIBRARY_SMART_ORDER] = LIBRARY_SMART_BY_TITLE;
	return s;
}

static library_smart_t picked(library_smart_pick_t pick, int option) {
	library_smart_t s = made(NULL, NULL, NULL);
	s.picks[pick] = option;
	return s;
}

static bool join_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)path;
	(void)artist;
	strcat(user, name);
	return true;
}

// The one-letter names of what the list holds, in its order. Saved, opened the
// way the page opens it, and counted the way the rules page counts it.
static const char *got(library_smart_t s) {
	static char names[256];
	names[0] = '\0';
	s.id = 0;
	snprintf(s.name, sizeof(s.name), "test");
	assert(library_smart_save(&s) && s.id > 0);
	char id[16];
	snprintf(id, sizeof(id), "%d", s.id);
	library_index_t *ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_SMART, id, LIBRARY_ORDER_ALBUM, true);
	assert(ix);
	int letters[LIBRARY_INDEX_BUCKETS];
	assert(!library_index_bucket_rows(ix, letters));
	library_index_window(ix, 0, 100, join_cb, names);
	assert(library_smart_count(&s) == library_index_count(ix));
	library_index_t *copy = library_index_clone(ix);
	assert(library_index_count(copy) == (int)strlen(names));
	library_index_close(copy);
	library_index_close(ix);
	assert(library_smart_delete(s.id));
	return names;
}

#define IS(list, want)                                                       \
	do {                                                                     \
		const char *g = got(list);                                           \
		if (strcmp(g, want)) {                                               \
			fprintf(stderr, "%d: got '%s', want '%s'\n", __LINE__, g, want); \
			abort();                                                         \
		}                                                                    \
	} while (0)

static void add(const char *name, const char *genre, const char *artist, int year, int format, int bits, int rate,
				int added_days, int plays, int played_days, bool star) {
	char sql[1024];
	snprintf(sql, sizeof(sql),
			 "INSERT INTO MEDIA_TABLE(id,cue_id,path,name,genre,artist,album,year,format,bit,sample_rate,ctime)"
			 " VALUES(%d,0,'/m/%s.flac','%s','%s','%s','%s',%d,%d,%d,%d,strftime('%%s','now')-%d)",
			 name[0], name, name, genre, artist, artist, year, format, bits, rate, added_days * DAY + 60);
	assert(exec(sql));
	if (plays) {
		// The case of the path as the player had it, which is that of the library.
		snprintf(sql, sizeof(sql), "INSERT INTO PLAY_COUNTS VALUES('/m/%s.flac',%d,strftime('%%s','now')-%d)", name,
				 plays, played_days * DAY + 60);
		assert(exec(sql));
	}
	if (star) {
		snprintf(sql, sizeof(sql), "INSERT INTO FAVOURITES(path,added_at) VALUES('/m/%s.flac',1)", name);
		assert(exec(sql));
	}
}

static void check_rules(void) {
	//   genre          artist    year  format          bit rate   added plays ago star
	add("A", "Jazz", "Miles", 1959, FORMAT_FLAC, 24, 96000, 3, 9, 2, true);
	add("B", "Soul", "Aretha", 1967, FORMAT_FLAC, 16, 44100, 20, 2, 40, true);
	add("C", "Rock", "Miles", 1994, FORMAT_MP3, 16, 44100, 50, 6, 200, false);
	add("D", "Jazz; Soul", "O''Jays", 1999, FORMAT_DSD, 1, 2822400, 200, 0, 0, false);
	add("E", "", "", 0, FORMAT_FLAC, 16, 48000, 500, 0, 0, true);
	assert(exec("INSERT INTO GENRE_LINK VALUES('/m/D.flac','Jazz'),('/m/D.flac','Soul')"));
	assert(exec("INSERT INTO ARTIST_LINK VALUES('/m/D.flac','Aretha')"));

	IS(made(NULL, NULL, NULL), "ABCDE");
	IS(made("jazz", NULL, NULL), "A"); // no split tags known: the tag itself
	genre_links = artist_links = true;
	IS(made("jazz", NULL, NULL), "AD");
	IS(made("Rock|Soul", NULL, NULL), "BCD");
	IS(made(NULL, "Aretha", NULL), "BD");
	IS(made(NULL, "O'Jays", NULL), "D"); // a quote is a letter like any other
	IS(made(NULL, NULL, "1990"), "CD");
	IS(made(NULL, NULL, "1960|1950"), "AB");
	IS(made("Jazz", "Miles", "1950"), "A"); // all of them at once
	IS(made("Rock", NULL, "1950"), "");

	IS(picked(LIBRARY_SMART_FAVOURITE, 1), "ABE");
	IS(picked(LIBRARY_SMART_FAVOURITE, 2), "CD");
	IS(picked(LIBRARY_SMART_QUALITY, 1), "AD"); // hi-res, as the player's badge has it
	IS(picked(LIBRARY_SMART_QUALITY, 2), "ABDE");
	IS(picked(LIBRARY_SMART_QUALITY, 3), "C");
	IS(picked(LIBRARY_SMART_PLAYED, 1), "DE"); // never
	IS(picked(LIBRARY_SMART_PLAYED, 2), "AC"); // more than five times
	IS(picked(LIBRARY_SMART_PLAYED, 3), "A");  // in the last week
	IS(picked(LIBRARY_SMART_PLAYED, 4), "BC"); // not for a month, and played before that
	IS(picked(LIBRARY_SMART_PLAYED, 5), "C");  // not for half a year
	IS(picked(LIBRARY_SMART_ADDED, 1), "A");
	IS(picked(LIBRARY_SMART_ADDED, 2), "AB");
	IS(picked(LIBRARY_SMART_ADDED, 3), "ABC");
	IS(picked(LIBRARY_SMART_ADDED, 4), "ABCD");

	IS(picked(LIBRARY_SMART_ORDER, LIBRARY_SMART_BY_ALBUM), "EBACD");
	IS(picked(LIBRARY_SMART_ORDER, LIBRARY_SMART_NEWEST), "ABCDE");
	IS(picked(LIBRARY_SMART_ORDER, LIBRARY_SMART_MOST_PLAYED), "ACBDE");
	IS(picked(LIBRARY_SMART_ORDER, LIBRARY_SMART_LEAST_PLAYED), "DEBCA");
	IS(picked(LIBRARY_SMART_ORDER, LIBRARY_SMART_LONGEST_AGO), "DECBA");
	assert(strlen(got(picked(LIBRARY_SMART_ORDER, LIBRARY_SMART_RANDOM))) == 5);

	// A number no version of the list has: any, not a query of its own.
	IS(picked(LIBRARY_SMART_PLAYED, 99), "ABCDE");
	IS(picked(LIBRARY_SMART_QUALITY, -1), "ABCDE");
}

static library_smart_t in_folder(const char *word) {
	library_smart_t s = made(NULL, NULL, NULL);
	snprintf(s.sets[LIBRARY_SMART_FOLDER], sizeof(s.sets[0]), "%s", word);
	return s;
}

static void check_folders(void) {
	assert(exec("DELETE FROM MEDIA_TABLE"));
	assert(exec("INSERT INTO MEDIA_TABLE(id,cue_id,path,name) VALUES"
				"(1,0,'/mnt/sd_0/Chinese/Teresa/a.flac','A'),(2,0,'/mnt/sd_0/Pop/old CHINESE songs/b.flac','B'),"
				"(3,0,'/mnt/sd_0/Pop/chinese.flac','C'),(4,0,'/mnt/sd_0/d.flac','D'),"
				"(5,0,'/mnt/sd_0/100% Björk''s/中文 歌/mnt/e.flac','E')"));
	library_set_card_root("/mnt/sd_0"); // the library itself may be in /tmp
	IS(in_folder(""), "ABCDE");
	IS(in_folder("chinese"), "AB"); // in any case, at any depth, and not in the file's own name
	IS(in_folder("pop"), "BC");
	IS(in_folder("bjork's"), "E");
	IS(in_folder("中文"), "E");
	IS(in_folder("%"), "E"); // not LIKE's
	IS(in_folder("_"), "");
	IS(in_folder("mnt"), "E"); // where the card is, is not a folder on it
	IS(in_folder("teresa/a"), "");
	IS(in_folder("sd_0"), "");
}

static void check_limit(void) {
	assert(exec("DELETE FROM MEDIA_TABLE") && exec("DELETE FROM PLAY_COUNTS"));
	assert(exec("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<60)"
				" INSERT INTO MEDIA_TABLE(id,cue_id,path,name) SELECT i,0,'/n/'||i,printf('%c',64+i%26) FROM n"));
	assert(strlen(got(picked(LIBRARY_SMART_LIMIT, 0))) == 60);
	assert(strlen(got(picked(LIBRARY_SMART_LIMIT, 1))) == 25);
	assert(strlen(got(picked(LIBRARY_SMART_LIMIT, 3))) == 60); // fewer than the most

	// The queue it was playing: saved and loaded with the filter and the number.
	library_smart_t s = made(NULL, NULL, NULL);
	assert(library_smart_save(&s));
	char number[16];
	snprintf(number, sizeof(number), "%d", s.id);
	library_index_t *ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_SMART, number, 0, false);
	assert(library_index_count(ix) == 60);
	library_index_spec_t spec;
	library_index_describe(ix, &spec);
	assert(spec.valid && spec.filter == LIBRARY_FILTER_SMART && !strcmp(spec.value, number));
	library_index_close(ix);
	// One that has been deleted is an empty list and not all the tracks.
	ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_SMART, "4711", 0, false);
	assert(library_index_count(ix) == 0);
	library_index_close(ix);
}

// One track off each record, in the order of the list. The table is what
// check_rules() filled, where the album has the name of the artist.
static void check_sleeves(void) {
	assert(exec("DELETE FROM MEDIA_TABLE") && exec("DELETE FROM PLAY_COUNTS"));
	char paths[9][512];
	library_smart_t s = made(NULL, NULL, NULL);
	assert(library_smart_sleeves(&s, paths, 9) == 0);
	assert(exec("WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<59)"
				" INSERT INTO MEDIA_TABLE(id,cue_id,path,name,album,ctime)"
				" SELECT i,0,'/n/'||i,printf('%02d',i),'Record '||(i/5),i FROM n")); // twelve of five
	assert(library_smart_sleeves(&s, paths, 9) == 9);
	assert(!strcmp(paths[0], "/n/0") && !strcmp(paths[1], "/n/5") && !strcmp(paths[8], "/n/40"));
	assert(library_smart_sleeves(&s, paths, 4) == 4);
	s.picks[LIBRARY_SMART_ORDER] = LIBRARY_SMART_NEWEST;
	assert(library_smart_sleeves(&s, paths, 9) == 9 && !strcmp(paths[0], "/n/59") && !strcmp(paths[1], "/n/54"));
	s.picks[LIBRARY_SMART_LIMIT] = 1; // 25 of them: five records
	assert(library_smart_sleeves(&s, paths, 9) == 5);
	// In random order it would be another picture every time.
	s = picked(LIBRARY_SMART_ORDER, LIBRARY_SMART_RANDOM);
	for (int i = 0; i < 5; i++) assert(library_smart_sleeves(&s, paths, 9) == 9 && !strcmp(paths[1], "/n/5"));
	// Tracks of no record are one each.
	assert(exec("UPDATE MEDIA_TABLE SET album=NULL"));
	assert(library_smart_sleeves(&s, paths, 9) == 9 && !strcmp(paths[1], "/n/1"));
}

static void check_storage(void) {
	int ids[LIBRARY_SMART_MAX];
	assert(library_smart_ids(ids, LIBRARY_SMART_MAX) == 4); // the ones it comes with
	library_smart_t s;
	assert(library_smart_get(ids[0], &s) && s.id == ids[0] && s.name[0] == LIBRARY_SMART_GIVEN);
	assert(s.picks[LIBRARY_SMART_ORDER] == LIBRARY_SMART_NEWEST);

	unsigned before = library_smart_revision(), playlists = library_revision(LIBRARY_LIST_PLAYLIST),
			 tracks = library_revision(LIBRARY_LIST_TRACKS);
	assert(library_smart_delete(ids[1]));
	assert(!library_smart_get(ids[1], &s));
	library_smart_t mine = made("Jazz|Soul", "O'Jays", "1990");
	mine.picks[LIBRARY_SMART_PLAYED] = 4;
	mine.picks[LIBRARY_SMART_LIMIT] = 3;
	snprintf(mine.sets[LIBRARY_SMART_FOLDER], sizeof(mine.sets[0]), "it's 中文");
	snprintf(mine.name, sizeof(mine.name), "It's \"late\" 東京");
	assert(library_smart_save(&mine));
	assert(library_smart_revision() == before + 2);
	// No list that is open or playing is out of date for it.
	assert(library_revision(LIBRARY_LIST_TRACKS) == tracks && library_revision(LIBRARY_LIST_PLAYLIST) == playlists);
	int first = mine.id;
	snprintf(mine.name, sizeof(mine.name), "Renamed");
	assert(library_smart_save(&mine) && mine.id == first);

	closed();
	opened(); // the next start: nothing that was deleted comes back
	assert(library_smart_ids(ids, LIBRARY_SMART_MAX) == 4 && ids[3] == first);
	assert(library_smart_get(first, &s) && s.id == first && !strcmp(s.name, "Renamed"));
	assert(!memcmp(s.picks, mine.picks, sizeof(s.picks)));
	for (int i = 0; i < LIBRARY_SMART_SETS; i++) assert(!strcmp(s.sets[i], mine.sets[i]));
	assert(library_smart_ids(ids, 2) == 2);

	// The number of a deleted one is never given to another: a queue or the way
	// back could still ask for it.
	assert(library_smart_delete(first));
	library_smart_t next = made(NULL, NULL, NULL);
	assert(library_smart_save(&next) && next.id > first);

	// Out of a damaged file: these, not the ones a new file comes with.
	mine.id = 0;
	assert(library_smart_save(&mine));
	first = mine.id;
	closed();
	char damaged[600];
	snprintf(damaged, sizeof(damaged), "%s.damaged", file);
	assert(rename(file, damaged) == 0);
	opened();
	rescue_user_tables(damaged);
	assert(library_smart_ids(ids, LIBRARY_SMART_MAX) == 5 && ids[4] == first);
	assert(library_smart_get(first, &s) && !strcmp(s.name, "Renamed"));
	// One without a readable table leaves what the new file came with.
	closed();
	remove(file);
	opened();
	sqlite3 *old;
	assert(sqlite3_open(damaged, &old) == SQLITE_OK);
	assert(sqlite3_exec(old, "DROP TABLE SMART_LISTS", NULL, NULL, NULL) == SQLITE_OK);
	sqlite3_close(old);
	rescue_user_tables(damaged);
	assert(library_smart_ids(ids, LIBRARY_SMART_MAX) == 4);
	// And one whose lists were all deleted has none after it either.
	assert(sqlite3_open(damaged, &old) == SQLITE_OK);
	assert(sqlite3_exec(old, SMART_TABLE, NULL, NULL, NULL) == SQLITE_OK); // from before the folder rule
	sqlite3_close(old);
	rescue_user_tables(damaged);
	assert(library_smart_ids(ids, LIBRARY_SMART_MAX) == 0);
	assert(sqlite3_open(damaged, &old) == SQLITE_OK);
	assert(sqlite3_exec(old,
						"DROP TABLE SMART_LISTS;" SMART_TABLE ";INSERT INTO SMART_LISTS(name,genres,max) VALUES('Old','Jazz',3)",
						NULL, NULL, NULL) == SQLITE_OK);
	sqlite3_close(old);
	rescue_user_tables(damaged);
	assert(library_smart_ids(ids, LIBRARY_SMART_MAX) == 1 && library_smart_get(ids[0], &s));
	assert(!strcmp(s.name, "Old") && !strcmp(s.sets[LIBRARY_SMART_GENRE], "Jazz") && !s.sets[LIBRARY_SMART_FOLDER][0]);
	assert(library_smart_delete(ids[0]));
	// The same table in a sound file: the lists of the version before stay.
	closed();
	remove(file);
	assert(rename(damaged, file) == 0);
	opened();
	assert(library_smart_ids(ids, LIBRARY_SMART_MAX) == 1 && library_smart_get(ids[0], &s) && !strcmp(s.name, "Old"));
	assert(library_smart_save(&s) && library_smart_delete(s.id));
	remove(damaged);

	// Read from one card, saved with another in: not over the list that has its
	// number there.
	library_smart_t here = made(NULL, NULL, NULL);
	assert(library_smart_save(&here) && library_smart_get(here.id, &s));
	stats_session++;
	assert(!library_smart_save(&s));
	assert(library_smart_get(here.id, &s) && library_smart_save(&s));
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(file, sizeof(file), "%s/library.db", argv[1]);
	assert(library_smart_count(&(library_smart_t){0}) == 0); // no card
	assert(!library_smart_save(&(library_smart_t){0}));
	opened();
	check_storage();
	check_rules();
	check_folders();
	check_limit();
	check_sleeves();
	closed();
	puts("PASS: smart playlists: rules, order, limit, sleeves, split tags, storage, starters once, rescue");
	return 0;
}
