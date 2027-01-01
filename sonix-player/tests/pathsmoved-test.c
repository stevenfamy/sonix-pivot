// Renaming and moving: what the player keeps by path goes along, whatever the
// names are, whatever stands at the new one, whatever is going on meanwhile.
#include <assert.h>
#include <sys/time.h>
#include "src/system/library/library.c"
#include "src/system/library/pathmove.c"

static char card[400];
static volatile bool scan_slow, scan_reached; // the scan stands in a file

// The tags and the other readers of files, which this has no use for.
void metadata_read(const char *path, song_metadata_t *out) {
	(void)path;
	memset(out, 0, sizeof(*out));
	// "NN Title [Album].mp3" has tags; any other file has none.
	const char *name = strrchr(path, '/') + 1, *open = strchr(name, '['), *shut = strchr(name, ']');
	if (open && shut) {
		snprintf(out->title, sizeof(out->title), "%.*s", (int)(open - name - 4), name + 3);
		snprintf(out->album, sizeof(out->album), "%.*s", (int)(shut - open - 1), open + 1);
	}
	while (scan_slow) {
		scan_reached = true;
		usleep(1000);
	}
}
bool playlist_is_junk_name(const char *name) { return name[0] == '.' && name[1] == '_'; }
bool apedec_probe(const char *path, int *rate, int *bits) { return path && rate && bits && false; }
bool mp4_file_has_video(const char *path) { return path && false; }
void thread_be_background(const char *name) { (void)name; }
void thread_be_low_priority(const char *name) { (void)name; }
bool cover_cache_on_card(const char *root) { return root && false; }
void crumb_set(const char *what) { (void)what; }
void file_identity_read(const char *path, file_identity_t *out) { (void)path, (void)out; }
static char config_file[500];
const char *config_path(void) { return config_file; }
const char *config_get(const char *section, const char *key, const char *fallback) {
	(void)section, (void)key;
	return fallback;
}
long config_get_int(const char *section, const char *key, long fallback) {
	(void)section, (void)key;
	return fallback;
}
bool config_get_bool(const char *section, const char *key, bool fallback) {
	(void)section, (void)key;
	return fallback;
}
bool has_extension(const char *name, const char *ext) {
	size_t n = strlen(name), m = strlen(ext);
	return n > m && strcasecmp(name + n - m, ext) == 0;
}


// The other databases, which have tests of their own.
static int others_told;
static bool others_fail;
bool audiobookdb_paths_moved(const char *from, const char *to) { return ++others_told && from && to && !others_fail; }
bool podcaststate_paths_moved(const char *from, const char *to) { return from && to; }
void audiobookdb_scan_hold(void) {}
void audiobookdb_scan_release(void) {}
bool playlist_is_playable_file(const char *name) { return is_playable(name) && !cue_is_sheet(name); }

static int number(const char *sql) {
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
		fprintf(stderr, "%s\n%s\n", sqlite3_errmsg(db), sql);
		abort();
	}
	int n = sqlite3_step(stmt) == SQLITE_ROW ? sqlite3_column_int(stmt, 0) : -1;
	sqlite3_finalize(stmt);
	return n;
}

static const char *at(const char *name) {
	static char path[4][600];
	static int next;
	next = (next + 1) % 4;
	snprintf(path[next], sizeof(path[next]), "%s/%s", card, name);
	return path[next];
}

// SQL in which "@" stands for the card.
static const char *on_card(const char *sql) {
	static char out[4000];
	size_t n = 0;
	for (; *sql; sql++) {
		n += (size_t)snprintf(out + n, sizeof(out) - n, "%.*s", *sql == '@' ? (int)strlen(card) : 1,
							  *sql == '@' ? card : sql);
	}
	return out;
}
static int count(const char *sql) { return number(on_card(sql)); }
static void run_sql(const char *sql) { assert(exec(on_card(sql))); }

static void put(const char *name, const char *text) {
	FILE *f = fopen(at(name), "wb");
	assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}
static bool on_it(const char *name) { return access(at(name), F_OK) == 0; }
static void folder(const char *name) { assert(mkdir(at(name), 0777) == 0); }

static void wait_scan(void) {
	while (scan_running) {
		usleep(1000);
	}
}
static void run(scan_mode_t mode) {
	fflush(stdout);
	assert(scan_launch(card, mode));
	wait_scan();
}

// Neither look finds anything come or gone, and no file has two rows.
static void check_settled(const char *when) {
	int tracks = number("SELECT COUNT(*) FROM MEDIA_TABLE");
	run(SCAN_UPDATE);
	if (update_added || update_removed || number("SELECT COUNT(*) FROM MEDIA_TABLE") != tracks) {
		fprintf(stderr, "%s: %d new, %d gone\n", when, update_added, update_removed);
		abort();
	}
	assert(number("SELECT COUNT(*) FROM MEDIA_TABLE") == number("SELECT COUNT(DISTINCT path) FROM MEDIA_TABLE"));
	assert(number("SELECT COUNT(*) FROM PENDING_MOVES") == 0);
}

static bool moved(const char *from, const char *to) {
	char a[600], b[600];
	snprintf(a, sizeof(a), "%s", at(from));
	snprintf(b, sizeof(b), "%s", at(to));
	bool ok = pathmove(a, b, NULL) == PATHMOVE_DONE;
	library_follow(NULL, NULL);
	return ok;
}

// A mark in every place that keeps a path, for each of the files.
static void mark(const char *path) {
	sqlite3_stmt *stmt = NULL;
	static const char *const EVERY[] = {
		"INSERT INTO FAVOURITES VALUES(?1,'n','a',5)",
		"INSERT INTO PLAY_COUNTS VALUES(?1,7,100)",
		"INSERT INTO LISTENING_DAYS SELECT ?1,'2026-01-02',name,artist,album,album||char(31)||album_key,'',60,2"
		" FROM MEDIA_TABLE WHERE path=?1",
		"INSERT INTO LISTENING_DAYS(path,day,seconds,plays) VALUES(?1,'2026-01-03',30,1)",
		"INSERT INTO PLAY_HISTORY(path) VALUES(?1)",
		"INSERT INTO PLAYBACK_QUEUE(idx,path) SELECT COUNT(*),?1 FROM PLAYBACK_QUEUE",
		"INSERT OR REPLACE INTO PLAYBACK_STATE VALUES(0,?1,12.5,1)",
		"INSERT INTO PINS(kind,value) VALUES(0,?1)",
		"INSERT INTO M3U_Mine(idx,path,present) SELECT COUNT(*),?1,1 FROM M3U_Mine",
	};
	for (size_t i = 0; i < sizeof(EVERY) / sizeof(EVERY[0]); i++) {
		assert(sqlite3_prepare_v2(db, EVERY[i], -1, &stmt, NULL) == SQLITE_OK);
		sqlite3_bind_text(stmt, 1, path, -1, SQLITE_TRANSIENT);
		assert(sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
}

// Whether all of it is at `path` now.
static bool marked(const char *name) {
	static const char *const EVERY[] = {
		"SELECT added_at=5 FROM FAVOURITES WHERE path='%q'",
		"SELECT plays=7 AND last_played=100 FROM PLAY_COUNTS WHERE path='%q'",
		"SELECT COUNT(*)=2 AND SUM(seconds)=90 AND SUM(plays)=3 FROM LISTENING_DAYS WHERE path='%q'",
		"SELECT COUNT(*)=1 FROM PLAY_HISTORY WHERE path='%q'",
		"SELECT COUNT(*)=1 FROM PLAYBACK_QUEUE WHERE path='%q'",
		"SELECT COUNT(*)=1 FROM PINS WHERE kind=0 AND value='%q'",
		"SELECT COUNT(*)=1 FROM M3U_Mine WHERE path='%q' AND present=1",
	};
	for (size_t i = 0; i < sizeof(EVERY) / sizeof(EVERY[0]); i++) {
		char *sql = sqlite3_mprintf(EVERY[i], at(name));
		bool ok = number(sql) == 1;
		if (!ok) {
			fprintf(stderr, "not there: %s\n", sql);
		}
		sqlite3_free(sql);
		if (!ok) {
			return false;
		}
	}
	return true;
}

static void clean(void) {
	static const char *const TABLES[] = {"FAVOURITES", "PLAY_COUNTS", "LISTENING_DAYS", "PLAY_HISTORY", "PLAYBACK_QUEUE",
										 "PLAYBACK_STATE", "PINS", "M3U_Mine"};
	for (size_t i = 0; i < sizeof(TABLES) / sizeof(TABLES[0]); i++) {
		char sql[64];
		snprintf(sql, sizeof(sql), "DELETE FROM %s", TABLES[i]);
		assert(exec(sql));
	}
}

// ---------------------------------------------------------------------------

static bool reads(const char *name, const char *text) {
	char got[2000];
	FILE *f = fopen(at(name), "rb");
	size_t n = f ? fread(got, 1, sizeof(got) - 1, f) : 0;
	got[n] = '\0';
	if (f) {
		fclose(f);
	}
	if (strcmp(got, on_card(text)) != 0) {
		fprintf(stderr, "%s reads:\n%s\nand not:\n%s\n", name, got, on_card(text));
	}
	return f && strcmp(got, on_card(text)) == 0;
}

// The .m3u files: from the Playlist folder, from the folders over the songs and
// from the folder that moves; every line in the manner it had.
static void check_m3u(void) {
	static const char *const FOLDERS[] = {"m", "m/x", "m/x/in", "m/xy", "Playlist"};
	for (int i = 0; i < 5; i++) {
		folder(FOLDERS[i]);
	}
	static const char *const FILES[] = {"m/x/1.mp3", "m/x/in/2.mp3", "m/xy/1.mp3", "m/3.mp3", "m/x/#4.mp3"};
	for (int i = 0; i < 5; i++) {
		put(FILES[i], "x");
	}
	put("Playlist/far.m3u", "\xEF\xBB\xBF" "../m/x/1.mp3\r\n#EXTINF:1,x/1.mp3\r\n  ../m/xy/1.mp3\r\n");
	char far[900];
	snprintf(far, sizeof(far), "%s/m/x/in/2.mp3\na:\\M\\X\\1.mp3\n..\\m\\x\\1.mp3\n%s/m/x/gone.mp3\n%s/m/xy/1.mp3", card, card, card);
	put("Playlist/abs.m3u8", far);
	put("m/near.m3u", "x/1.mp3\nx/#4.mp3\n3.mp3\nx/in/2.mp3\n");
	put("m/x/own.m3u", "1.mp3\nin/2.mp3\n../3.mp3\n../xy/1.mp3\n");
	put("m/x/in/up.m3u", "../1.mp3\n");
	assert(chmod(at("m/x/in/up.m3u"), 0444) == 0); // not to be written: it is right as it is

	folder("m/deep");
	assert(moved("m/x", "m/deep/100%_"));
	assert(reads("Playlist/far.m3u",
				 "\xEF\xBB\xBF" "../m/deep/100%_/1.mp3\r\n#EXTINF:1,x/1.mp3\r\n  ../m/xy/1.mp3\r\n"));
	assert(reads("Playlist/abs.m3u8", "@/m/deep/100%_/in/2.mp3\na:\\m\\deep\\100%_\\1.mp3\n"
									  "..\\m\\deep\\100%_\\1.mp3\n@/m/x/gone.mp3\n@/m/xy/1.mp3"));
	assert(reads("m/near.m3u", "deep/100%_/1.mp3\ndeep/100%_/#4.mp3\n3.mp3\ndeep/100%_/in/2.mp3\n"));
	assert(reads("m/deep/100%_/own.m3u", "1.mp3\nin/2.mp3\n../../3.mp3\n../../xy/1.mp3\n"));
	assert(reads("m/deep/100%_/in/up.m3u", "../1.mp3\n"));

	// A playlist on its own leaves its songs, and finds them from there.
	assert(moved("m/near.m3u", "m/deep/100%_/near.m3u"));
	assert(reads("m/deep/100%_/near.m3u", "1.mp3\n./#4.mp3\n../../3.mp3\nin/2.mp3\n"));
	// A song gets another name.
	assert(moved("m/deep/100%_/1.mp3", "m/deep/100%_/one.mp3"));
	assert(reads("m/deep/100%_/near.m3u", "one.mp3\n./#4.mp3\n../../3.mp3\nin/2.mp3\n"));
	assert(!on_it("m/deep/100%_/near.m3u.tmp"));
}

// What cannot be written down does not move, and what was left once is made up
// for before the next.
static void check_refused(void) {
	folder("ref");
	put("ref/1.mp3", "x");
	run(SCAN_UPDATE);
	mark(at("ref/1.mp3"));
	run_sql("CREATE TEMP TRIGGER full BEFORE INSERT ON PENDING_MOVES BEGIN SELECT RAISE(ABORT,'full'); END");
	assert(!moved("ref", "ref2") && on_it("ref/1.mp3") && marked("ref/1.mp3"));
	run_sql("DROP TRIGGER full");
	run_sql("CREATE TEMP TRIGGER full BEFORE UPDATE ON PLAY_COUNTS BEGIN SELECT RAISE(ABORT,'full'); END");
	assert(moved("ref", "ref2") && on_it("ref2/1.mp3"));
	assert(count("SELECT plays FROM PLAY_COUNTS WHERE path='@/ref/1.mp3'") == 7); // all or nothing
	assert(number("SELECT COUNT(*) FROM PENDING_MOVES") == 1);
	run_sql("DROP TRIGGER full");
	assert(moved("ref2", "ref3") && marked("ref3/1.mp3"));
	check_settled("after one that could not be written down");
	clean();
}

// Notes that did not come from this player: dropped, and nothing touched.
static void check_foreign(void) {
	char out[600], inner[600], upper[600], long_one[1200];
	snprintf(out, sizeof(out), "%.*s/out", (int)(strrchr(card, '/') - card), card);
	snprintf(inner, sizeof(inner), "%s/a", out);
	snprintf(upper, sizeof(upper), "%s/A", out);
	assert(mkdir(out, 0777) == 0);
	char aside[610];
	snprintf(aside, sizeof(aside), "%s~", inner);
	assert(mkdir(aside, 0777) == 0);
	assert(library_move_note(inner, upper) > 0); // it would be finished as one of capitals

	folder("fine");
	memset(long_one, 'x', sizeof(long_one));
	long_one[sizeof(long_one) - 1] = '\0';
	memcpy(long_one, at("fine/"), strlen(at("fine/")));
	run_sql("INSERT INTO FAVOURITES VALUES('@/ghost/1.mp3','n','a',5)");
	const char *const ENDS[] = {"/../out", "/fine/../fine", "/./fine", "//fine", "/fine/", "/fine/.", "/fine/..", "", "/"};
	for (size_t i = 0; i < sizeof(ENDS) / sizeof(ENDS[0]); i++) {
		char bad[600];
		snprintf(bad, sizeof(bad), "%s%s", card, ENDS[i]);
		assert(library_move_note(at("ghost"), bad) > 0 && library_move_note(bad, at("fine")) > 0);
	}
	assert(library_move_note(at("ghost"), out) > 0 && library_move_note(at("ghost"), "fine") > 0);
	assert(library_move_note(at("ghost"), long_one) > 0 && library_move_note(at("ghost"), "") > 0);
	run_sql("INSERT INTO PENDING_MOVES(source,target) VALUES('@/ghost',NULL)");
	int told = others_told;
	pathmove_finish();
	assert(number("SELECT COUNT(*) FROM PENDING_MOVES") == 0 && others_told == told);
	assert(access(aside, F_OK) == 0 && access(upper, F_OK) != 0);
	assert(count("SELECT COUNT(*) FROM FAVOURITES WHERE path='@/ghost/1.mp3'") == 1);
	// Names that only look like it are names.
	assert(path_spelled_out(at("..a/.b/c.."), card) && path_spelled_out(at("..."), card));
	clean();
}

// What has the temporary name is not written through.
static void check_temporary(void) {
	char kept[600];
	snprintf(kept, sizeof(kept), "%.*s/kept", (int)(strrchr(card, '/') - card), card);
	FILE *f = fopen(kept, "w");
	assert(f && fputs("mine", f) >= 0 && fclose(f) == 0);
	folder("tmp");
	put("tmp/1.wav", "xxxx");
	put("tmp/1.cue", "FILE \"1.wav\" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n");
	put("tmp/l.m3u", "1.wav\n");
	assert(symlink(kept, at("tmp/1.cue.tmp")) == 0 && symlink(kept, at("tmp/l.m3u.tmp")) == 0);
	assert(moved("tmp/1.wav", "tmp/2.wav"));
	assert(reads("tmp/l.m3u", "2.wav\n"));
	assert(reads("tmp/1.cue", "FILE \"2.wav\" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n"));
	char text[10] = "";
	f = fopen(kept, "r");
	assert(f && fread(text, 1, sizeof(text) - 1, f) == 4 && fclose(f) == 0 && strcmp(text, "mine") == 0);
	struct stat st;
	assert(lstat(at("tmp/l.m3u"), &st) == 0 && S_ISREG(st.st_mode) && !on_it("tmp/l.m3u.tmp") && !on_it("tmp/1.cue.tmp"));
	put("tmp/l.m3u.tmp", "a longer rest of one that was cut short");
	assert(moved("tmp/2.wav", "tmp/3.wav") && reads("tmp/l.m3u", "3.wav\n"));
}

// The .lrc beside a song goes with it, over nothing.
static void check_lyrics(void) {
	folder("ly");
	folder("ly/in");
	put("ly/a.mp3", "x");
	put("ly/a.lrc", "words of a");
	put("ly/ab.lrc", "words of ab");
	put("ly/note.txt", "x");
	put("ly/note.lrc", "no song's");
	assert(moved("ly/a.mp3", "ly/b.x.mp3") && !on_it("ly/a.lrc") && reads("ly/b.x.lrc", "words of a"));
	assert(moved("ly/b.x.mp3", "ly/in/c.mp3") && !on_it("ly/b.x.lrc") && reads("ly/in/c.lrc", "words of a"));
	assert(reads("ly/ab.lrc", "words of ab"));
	put("ly/taken.lrc", "other words");
	assert(moved("ly/in/c.mp3", "ly/taken.mp3"));
	assert(reads("ly/taken.lrc", "other words") && reads("ly/in/c.lrc", "words of a"));
	assert(moved("ly/note.txt", "ly/in/note.txt") && on_it("ly/note.lrc"));
}

static void check_names(void) {
	// "/a/b" is not "/a/bc", and "%" and "_" are letters.
	static const char *const FOLDERS[] = {"a", "a/b", "a/bc", "a/b0", "a/100%_x", "a/100zzyx"};
	for (int i = 0; i < 6; i++) {
		folder(FOLDERS[i]);
	}
	static const char *const FILES[] = {"a/b/1.mp3",	   "a/bc/1.mp3",	  "a/b0/1.mp3",
										"a/100%_x/1.mp3", "a/100zzyx/1.mp3", "a/b.mp3"};
	for (int i = 0; i < 6; i++) {
		put(FILES[i], "x");
	}
	run(SCAN_FULL);
	assert(number("SELECT COUNT(*) FROM MEDIA_TABLE") == 6);
	for (int i = 0; i < 6; i++) {
		mark(at(FILES[i]));
	}
	// An entry written with other capitals, as from a computer.
	run_sql("INSERT INTO M3U_Mine(idx,path,present) VALUES(90,'@/A/B/1.MP3',1)");
	run_sql("UPDATE MEDIA_TABLE SET ctime=1234");

	assert(moved("a/b", "a/new"));
	assert(marked("a/new/1.mp3") && marked("a/bc/1.mp3") && marked("a/b0/1.mp3") && marked("a/b.mp3"));
	assert(count("SELECT COUNT(*) FROM M3U_Mine WHERE path='@/a/new/1.MP3'") == 1);
	run_sql("DELETE FROM M3U_Mine WHERE idx=90");
	assert(count("SELECT path='@/a/b.mp3' FROM PLAYBACK_STATE") == 1);
	assert(moved("a/100%_x", "a/50%_'y"));
	assert(marked("a/50%_'y/1.mp3") && marked("a/100zzyx/1.mp3"));
	assert(moved("a/b.mp3", "a/new/2.mp3"));
	assert(marked("a/new/2.mp3") && marked("a/new/1.mp3"));
	assert(count("SELECT path='@/a/new/2.mp3' AND position=12.5 FROM PLAYBACK_STATE") == 1);
	// A file without a title goes by its name.
	assert(count("SELECT name='2' FROM MEDIA_TABLE WHERE path='@/a/new/2.mp3'") == 1);
	assert(number("SELECT COUNT(*) FROM MEDIA_TABLE WHERE ctime=1234") == 6);
	check_settled("names");
	assert(number("SELECT COUNT(*) FROM MEDIA_TABLE WHERE ctime=1234") == 6);

	// Only the capitals.
	assert(moved("a/new", "a/New") && marked("a/New/1.mp3") && marked("a/New/2.mp3"));
	assert(moved("a/New/1.mp3", "a/New/1.MP3") && marked("a/New/1.MP3"));
	assert(count("SELECT COUNT(*) FROM MEDIA_TABLE WHERE path='@/a/New/1.MP3' COLLATE BINARY") == 1);
	assert(!on_it("a/new~") && !on_it("a/New~"));
	check_settled("capitals");
	assert(moved("a/New/1.MP3", "a/New/1.mp3"));

	// Something there already: nothing happens. Nor with nothing to move.
	assert(!moved("a/bc", "a/b0") && !moved("a/bc/1.mp3", "a/b0/1.mp3") && !moved("a/nothing", "a/other"));
	assert(!moved("a/bc", "nowhere/bc"));
	assert(on_it("a/bc/1.mp3") && marked("a/bc/1.mp3") && marked("a/b0/1.mp3"));
	check_settled("refused");
	clean();
}

// What is written down for the new path is from a file that went before, or
// from a scan that saw both.
static void check_target_rows(void) {
	run_sql("INSERT INTO PLAY_COUNTS VALUES('@/a/bc/1.mp3',7,100),('@/a/was/1.mp3',3,200)");
	run_sql("INSERT INTO LISTENING_DAYS(path,day,seconds,plays) VALUES('@/a/bc/1.mp3','2026-01-02',10,1),"
			"('@/a/was/1.mp3','2026-01-02',5,1),('@/a/was/1.mp3','2026-01-04',4,1)");
	run_sql("INSERT INTO FAVOURITES VALUES('@/a/bc/1.mp3','n','',5),('@/a/was/1.mp3','n','',6)");
	run_sql("INSERT INTO PINS(kind,value) VALUES(0,'@/a/bc/1.mp3'),(0,'@/a/was/1.mp3')");
	run_sql("INSERT INTO MEDIA_TABLE(id,path,cue_id,name,album) VALUES(999,'@/a/was/1.mp3',0,'old','Gone')");
	run_sql("INSERT INTO ALBUM_GROUP_TABLE VALUES('Gone','x','')");
	run_sql("INSERT INTO FOLDER_TABLE(path) VALUES('@/a/was')");
	assert(moved("a/bc", "a/was"));
	assert(count("SELECT plays=10 AND last_played=200 FROM PLAY_COUNTS WHERE path='@/a/was/1.mp3'") == 1);
	assert(number("SELECT SUM(seconds) FROM LISTENING_DAYS") == 19 && number("SELECT COUNT(*) FROM LISTENING_DAYS") == 2);
	assert(number("SELECT CAST(seconds AS INT) FROM LISTENING_TOTALS WHERE day='*'") == 19);
	assert(number("SELECT plays FROM LISTENING_TOTALS WHERE day='*'") == 10);
	assert(number("SELECT COUNT(*) FROM FAVOURITES") == 1 && number("SELECT COUNT(*) FROM PINS") == 1);
	assert(count("SELECT COUNT(*) FROM MEDIA_TABLE WHERE path='@/a/was/1.mp3' AND name<>'old'") == 1);
	assert(number("SELECT COUNT(*) FROM ALBUM_GROUP_TABLE WHERE album='Gone'") == 0);
	assert(number("SELECT total FROM BROWSE_TOTALS WHERE kind=0") == number("SELECT COUNT(*) FROM MEDIA_TABLE"));
	check_settled("rows at the target");
	clean();
}

// Albums without an artist are told apart by their folder.
static void check_albums(void) {
	folder("rec");
	folder("rec/two");
	put("rec/01 One [Record].mp3", "x");
	put("rec/02 Two [Record].mp3", "x");
	put("rec/two/01 One [Record].mp3", "x");
	run(SCAN_UPDATE);
	char old[300];
	sqlite3_stmt *stmt = NULL;
	assert(sqlite3_prepare_v2(db, on_card("SELECT album||char(31)||album_key FROM MEDIA_TABLE WHERE path LIKE '@/rec/01%'"),
							  -1, &stmt, NULL) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW);
	snprintf(old, sizeof(old), "%s", (const char *)sqlite3_column_text(stmt, 0));
	sqlite3_finalize(stmt);
	assert(library_pin_add(LIBRARY_PIN_ALBUM, old, "Record"));
	library_queue_save_album(old);
	library_index_spec_t spec = {.valid = true, .kind = LIBRARY_LIST_TRACKS, .filter = LIBRARY_FILTER_ALBUM};
	snprintf(spec.value, sizeof(spec.value), "%s", old);
	library_queue_save_query(&spec, 1, NULL, NULL, 0);
	library_mix_t mix = {.filter = LIBRARY_FILTER_ALBUM};
	snprintf(mix.value, sizeof(mix.value), "%s", old);
	library_queue_save_mix(&mix);
	library_stats_record(stats_session, at("rec/01 One [Record].mp3"), "2026-01-05", 10, 1);

	// One song of it leaves: the album stays what it was, the song's day follows.
	assert(moved("rec/02 Two [Record].mp3", "a/02 Two [Record].mp3"));
	assert(number("SELECT COUNT(*) FROM ALBUM_GROUP_TABLE WHERE album='Record'") == 3);
	char value[300];
	snprintf(value, sizeof(value), "%s", old);
	assert(!library_album_followed(value, sizeof(value)));

	char from[600];
	snprintf(from, sizeof(from), "%s", at("rec"));
	assert(pathmove(from, at("Records"), NULL) == PATHMOVE_DONE);
	snprintf(value, sizeof(value), "%s", old);
	assert(library_album_followed(value, sizeof(value)) && strcmp(value, old) != 0);
	library_follow(NULL, NULL);
	char *sql = sqlite3_mprintf("SELECT (SELECT value=%Q FROM PINS WHERE kind=1) + (SELECT album=%Q FROM PLAYBACK_QUEUE_ALBUM)"
								" + (SELECT value=%Q FROM PLAYBACK_QUEUE_QUERY) + (SELECT value=%Q FROM PLAYBACK_QUEUE_MIX)"
								" + (SELECT album_value=%Q FROM LISTENING_DAYS)",
								value, value, value, value, value);
	assert(number(sql) == 5);
	sqlite3_free(sql);
	assert(count("SELECT COUNT(*) FROM MEDIA_TABLE WHERE album='Record' AND album_key<>albumkey(album_artist,path)") == 0);
	assert(number("SELECT COUNT(*) FROM ALBUM_GROUP_TABLE WHERE album='Record'") == 3);
	library_pin_t pins[LIBRARY_PINS_MAX];
	assert(library_pins(pins) == 1 && !pins[0].missing);
	// A title from the tags is not the file's name.
	assert(moved("Records/01 One [Record].mp3", "Records/09 One [Record].mp3"));
	assert(count("SELECT name='One' FROM MEDIA_TABLE WHERE path LIKE '@/Records/09%'") == 1);
	check_settled("albums");
	run_sql("DELETE FROM PINS");
	run_sql("DELETE FROM PLAYBACK_QUEUE_MIX");
	run_sql("DELETE FROM LISTENING_DAYS");
}

static void check_smart(void) {
	folder("Jazz");
	folder("Jazz/live");
	folder("Rock");
	folder("Rock/Live");
	put("Jazz/live/1.mp3", "x");
	put("Rock/Live/1.mp3", "x");
	run(SCAN_UPDATE);
	library_smart_t jazz = {.name = "J"}, live = {.name = "L"};
	snprintf(jazz.sets[LIBRARY_SMART_FOLDER], sizeof(jazz.sets[0]), "jazz");
	snprintf(live.sets[LIBRARY_SMART_FOLDER], sizeof(live.sets[0]), "live");
	assert(library_smart_save(&jazz) && library_smart_save(&live));
	assert(library_smart_count(&jazz) == 1 && library_smart_count(&live) == 2);
	assert(moved("Jazz", "50% Blues"));
	assert(library_smart_get(jazz.id, &jazz) && library_smart_count(&jazz) == 1);
	assert(!strcmp(jazz.sets[LIBRARY_SMART_FOLDER], "50% Blues"));
	// A rule that others answer to as well stays as it was written.
	assert(moved("Rock/Live", "Rock/Stage"));
	assert(library_smart_get(live.id, &live) && !strcmp(live.sets[LIBRARY_SMART_FOLDER], "live"));
	check_settled("smart lists");
}

static void check_cue(void) {
	folder("disc");
	put("disc/side.wav", "xxxx");
	put("disc/side.cue", "\xef\xbb\xbfTITLE \"R\"\r\nFILE \"Side.wav\" WAVE\r\n  TRACK 01 AUDIO\r\n    INDEX 01 00:00:00\r\n"
						 "  TRACK 02 AUDIO\r\n    INDEX 01 01:00:00\r\n");
	run(SCAN_UPDATE);
	assert(count("SELECT COUNT(*) FROM MEDIA_TABLE WHERE path LIKE '@/disc/side.cue?track=%'") == 2);
	mark(at("disc/side.cue?track=2"));
	assert(moved("disc", "disco") && marked("disco/side.cue?track=2"));
	check_settled("a sheet's folder");
	assert(moved("disco/side.cue", "disco/other.cue") && marked("disco/other.cue?track=2"));
	check_settled("a sheet");
	// The audio by another name: the sheet is told.
	assert(moved("disco/side.wav", "disco/100% new.wav"));
	char text[300] = "";
	FILE *f = fopen(at("disco/other.cue"), "rb");
	assert(f && fread(text, 1, sizeof(text) - 1, f) > 0 && fclose(f) == 0);
	assert(strstr(text, "\xef\xbb\xbfTITLE \"R\"\r\nFILE \"100% new.wav\" WAVE\r\n  TRACK 01"));
	assert(marked("disco/other.cue?track=2"));
	check_settled("a sheet's audio");
	run(SCAN_FULL);
	assert(count("SELECT COUNT(*) FROM MEDIA_TABLE WHERE path LIKE '@/disco/%'") == 2);
	clean();
}

// A power cut before the rename, after it, and in the middle of one of capitals.
static void check_power(void) {
	folder("p");
	put("p/1.mp3", "x");
	put("p/2.mp3", "x");
	run(SCAN_UPDATE);
	mark(at("p/1.mp3"));
	char db_path[500];
	snprintf(db_path, sizeof(db_path), "%s", at(".local/library.db"));

	assert(library_move_note(at("p"), at("q")));
	library_close();
	assert(library_open(db_path));
	pathmove_finish();
	assert(marked("p/1.mp3") && number("SELECT COUNT(*) FROM PENDING_MOVES") == 0);

	assert(library_move_note(at("p"), at("q")) && rename(at("p"), at("q")) == 0);
	library_close();
	assert(library_open(db_path));
	int told = others_told;
	pathmove_finish();
	assert(marked("q/1.mp3") && others_told == told + 1);
	pathmove_finish();
	assert(marked("q/1.mp3") && others_told == told + 1);

	assert(library_move_note(at("q"), at("Q")) && rename(at("q"), at("q~")) == 0);
	pathmove_finish();
	assert(on_it("Q/1.mp3") && !on_it("q~") && marked("Q/1.mp3"));
	// Not renamed after all.
	assert(library_move_note(at("Q"), at("q")));
	pathmove_finish();
	assert(marked("Q/1.mp3"));
	check_settled("after a power cut");

	// The writing down fails, or no library is open: the card is right, and what
	// was kept follows the next time.
	run_sql("CREATE TRIGGER fails BEFORE UPDATE ON FAVOURITES BEGIN SELECT RAISE(ABORT,'no'); END");
	assert(moved("Q", "r") && on_it("r/1.mp3"));
	assert(marked("Q/1.mp3") && number("SELECT COUNT(*) FROM PENDING_MOVES") == 1);
	run_sql("DROP TRIGGER fails");
	pathmove_finish();
	assert(marked("r/1.mp3"));
	check_settled("after a failed write");

	// The library took it and another did not: done again, the songs stay in it.
	others_fail = true;
	assert(moved("r", "t") && marked("t/1.mp3"));
	others_fail = false;
	assert(number("SELECT COUNT(*) FROM PENDING_MOVES") == 1);
	pathmove_finish();
	assert(count("SELECT COUNT(*) FROM MEDIA_TABLE WHERE path LIKE '@/t/%'") == 2 && marked("t/1.mp3"));
	assert(moved("t", "r"));
	check_settled("after it was written down twice");
	library_close();
	assert(moved("r", "s") && on_it("s/1.mp3") && moved("s", "r"));
	assert(library_open(db_path));
	clean();
}

static char slow_from[600], slow_to[600];
static void *mover(void *arg) {
	(void)arg;
	assert(pathmove(slow_from, slow_to, NULL) == PATHMOVE_DONE);
	return NULL;
}

// The scan stands in a file while a folder is renamed.
static void check_during_scan(scan_mode_t mode, const char *from, const char *to) {
	int tracks = number("SELECT COUNT(*) FROM MEDIA_TABLE");
	mark(at("r/1.mp3"));
	if (mode == SCAN_UPDATE) {
		folder("fresh");
		put("fresh/1.mp3", "x");
		put("fresh/2.mp3", "x");
		tracks += 2;
	}
	scan_reached = false;
	scan_slow = true;
	assert(scan_launch(card, mode));
	while (!scan_reached) {
		usleep(1000);
	}
	snprintf(slow_from, sizeof(slow_from), "%s", at(from));
	snprintf(slow_to, sizeof(slow_to), "%s", at(to));
	pthread_t thread;
	assert(pthread_create(&thread, NULL, mover, NULL) == 0);
	while (!scan_hold) {
		usleep(1000);
	}
	usleep(20 * 1000);
	assert(on_it(from)); // not under the scan's feet
	scan_slow = false;
	pthread_join(thread, NULL);
	library_follow(NULL, NULL);
	wait_scan();
	assert(!scan_cancel && !scan_incomplete);
	assert(number("SELECT COUNT(*) FROM MEDIA_TABLE") == tracks);
	assert(number("SELECT COUNT(*) FROM MEDIA_TABLE") == number("SELECT COUNT(DISTINCT path) FROM MEDIA_TABLE"));
	char now[600];
	snprintf(now, sizeof(now), "%s", at("r/1.mp3"));
	path_moved(now, sizeof(now), slow_from, slow_to);
	assert(marked(now + strlen(card) + 1));
	assert(organized_as_set());
	check_settled("during a scan");
	clean();
}

// Who still has the old path writes to the new one.
static void check_late(void) {
	char from[600], to[600];
	snprintf(from, sizeof(from), "%s", at("r"));
	snprintf(to, sizeof(to), "%s", at("late"));
	assert(pathmove(from, to, NULL) == PATHMOVE_DONE);
	const char *old = at("r/1.mp3");
	library_note_play(old);
	library_history_add(old, "n", "a", 1);
	library_stats_record(stats_session, old, "2026-02-01", 5, 1);
	library_playback_state_save(old, 3);
	library_queue_save(&old, 1, 0, true);
	assert(library_fav_toggle(old, "n", "a") && library_fav_contains(old));
	assert(count("SELECT (SELECT plays FROM PLAY_COUNTS WHERE path='@/late/1.mp3')"
				 "+(SELECT COUNT(*) FROM PLAY_HISTORY WHERE path='@/late/1.mp3')"
				 "+(SELECT COUNT(*) FROM LISTENING_DAYS WHERE path='@/late/1.mp3')"
				 "+(SELECT COUNT(*) FROM PLAYBACK_STATE WHERE path='@/late/1.mp3')"
				 "+(SELECT COUNT(*) FROM PLAYBACK_QUEUE WHERE path='@/late/1.mp3')"
				 "+(SELECT COUNT(*) FROM FAVOURITES WHERE path='@/late/1.mp3')") == 6);
	library_follow(NULL, NULL);
	char path[600];
	snprintf(path, sizeof(path), "%s", old);
	assert(!library_followed(path, sizeof(path)));
	clean();
}

// The chosen folders are kept by name.
static void check_chosen(void) {
	const char *names[] = {"late", "Rock"};
	library_scan_folders_set(names, 2);
	assert(moved("late", "chosen"));
	int n = 0;
	char **now = library_scan_folders(&n);
	assert(n == 2 && !strcmp(now[0], "chosen") && !strcmp(now[1], "Rock"));
	library_scan_folders_free(now, n);
	library_scan_folders_set(NULL, 0);
	assert(moved("chosen", "a/chosen"));
	check_settled("chosen folders");
}

static void check_many(void) {
	enum { MANY = 6000 };
	folder("big");
	folder("big/in");
	assert(exec("BEGIN"));
	for (int i = 0; i < MANY; i++) {
		char *sql = sqlite3_mprintf(
			"INSERT INTO MEDIA_TABLE(id,path,cue_id,name,sortkey,album,album_artist,album_key) VALUES(%d,'%q/big/in/%d/%d.mp3',"
			"0,'n%d',sortkey('n%d'),'A%d','',albumkey('','%q/big/in/%d/x'));"
			"INSERT INTO PLAY_COUNTS VALUES('%q/big/in/%d/%d.mp3',%d,1);"
			"INSERT INTO LISTENING_DAYS(path,day,seconds,plays) VALUES('%q/big/in/%d/%d.mp3','2026-01-01',1,1);",
			100000 + i, card, i / 12, i, i, i, i / 12, card, i / 12, card, i / 12, i, i + 1, card, i / 12, i);
		assert(exec(sql));
		sqlite3_free(sql);
	}
	assert(exec("INSERT INTO ALBUM_GROUP_TABLE SELECT DISTINCT album,album_key,'' FROM MEDIA_TABLE WHERE id>=100000") &&
		   exec("COMMIT"));
	uint32_t started = now_ms();
	assert(moved("big/in", "big/%out_"));
	printf("%d songs moved in %u ms\n", MANY, now_ms() - started);
	assert(count("SELECT COUNT(*) FROM MEDIA_TABLE WHERE path LIKE '@/big/\\%out\\_/%' ESCAPE '\\'") == MANY);
	assert(count("SELECT SUM(plays) FROM PLAY_COUNTS WHERE path LIKE '@/big/\\%out\\_/%' ESCAPE '\\'") ==
		   MANY * (MANY + 1) / 2);
	assert(number("SELECT COUNT(*) FROM MEDIA_TABLE m WHERE id>=100000 AND (album_key<>albumkey(album_artist,path) OR NOT"
				  " EXISTS(SELECT 1 FROM ALBUM_GROUP_TABLE g WHERE g.album=m.album AND g.album_key=m.album_key))") == 0);
	assert(number("SELECT COUNT(*) FROM ALBUM_GROUP_TABLE WHERE album GLOB 'A[0-9]*'") == MANY / 12);
}

// ---------------------------------------------------------------------------
// Renamed or moved by somebody else: a computer over USB, the app on the phone.
// The scan finds one name gone and another new.
// ---------------------------------------------------------------------------

static void outside(const char *from, const char *to) {
	char a[600];
	snprintf(a, sizeof(a), "%s", at(from));
	assert(rename(a, at(to)) == 0);
}

// As it is for the player: what the scan found goes to the files of the card, and
// of the songs in the queue both names to the interface.
static int in_queue;
static void tell(library_update_event_t event, int added, int removed, int updated) {
	(void)added, (void)removed, (void)updated;
	if (event == LIBRARY_UPDATE_MOVED) {
		char *moves = pathmove_found();
		in_queue = 0;
		for (const char *p = moves; p && *p; p += strlen(p) + 1) {
			in_queue++;
		}
		free(moves);
	}
}

static void write_time(const char *name, time_t when) {
	struct timeval times[2] = {{.tv_sec = when}, {.tv_sec = when}};
	assert(utimes(at(name), times) == 0);
}

static void song(const char *name, const char *text) {
	put(name, text);
	write_time(name, 1700000000);
}

// Nothing has gone anywhere: all of it is where it was, whether the song is
// there at the moment or not.
static bool stays(const char *name) {
	char *sql = sqlite3_mprintf("SELECT (SELECT COUNT(*) FROM FAVOURITES WHERE path=%Q)+(SELECT COUNT(*) FROM FAVOURITES)"
								"+(SELECT plays=7 FROM PLAY_COUNTS WHERE path=%Q)+(SELECT COUNT(*) FROM M3U_Mine WHERE path=%Q)",
								at(name), at(name), at(name));
	bool ok = number(sql) == 4;
	sqlite3_free(sql);
	return ok;
}

static void check_outside(scan_mode_t mode) {
	static const char *const FOLDERS[] = {"usb", "usb/in", "usb/to"};
	for (size_t i = 0; i < 3; i++) {
		folder(FOLDERS[i]);
	}
	song("usb/in/01 One [Usb].mp3", "one");
	song("usb/in/02 Two [Usb].mp3", "two2");
	song("usb/in/03 Same [Usb].mp3", "same5");
	song("usb/to/03 Same [Usb].mp3", "same5");
	song("usb/in/plain.mp3", "plain, no tags");
	run(mode);

	// Renamed, and the playlist file that names it.
	mark(at("usb/in/01 One [Usb].mp3"));
	put("Playlist/usb.m3u", "#EXTM3U\n../usb/in/01 One [Usb].mp3\n../usb/in/02 Two [Usb].mp3\n");
	outside("usb/in/01 One [Usb].mp3", "usb/in/11 One [Usb].mp3");
	run(mode);
	assert(marked("usb/in/11 One [Usb].mp3"));
	assert(count("SELECT COUNT(*) FROM FAVOURITES") == 1 && count("SELECT COUNT(*) FROM M3U_Mine") == 1);
	assert(reads("Playlist/usb.m3u", "#EXTM3U\n../usb/in/11 One [Usb].mp3\n../usb/in/02 Two [Usb].mp3\n"));
	assert(unlink(at("Playlist/usb.m3u")) == 0);

	// Into another folder, tags or none; a play counted there already is added.
	mark(at("usb/in/plain.mp3"));
	outside("usb/in/11 One [Usb].mp3", "usb/to/11 One [Usb].mp3");
	outside("usb/in/plain.mp3", "usb/to/plain.mp3");
	run_sql("INSERT INTO PLAY_COUNTS VALUES('@/usb/to/plain.mp3',1,50)");
	run(mode);
	assert(in_queue == 2 * 2);
	assert(marked("usb/to/11 One [Usb].mp3"));
	assert(count("SELECT plays=8 AND last_played=100 FROM PLAY_COUNTS WHERE path='@/usb/to/plain.mp3'") == 1);
	assert(count("SELECT COUNT(*) FROM PLAY_COUNTS") == 2);
	clean();

	// Without tags and under another name: that is a guess.
	mark(at("usb/to/plain.mp3"));
	outside("usb/to/plain.mp3", "usb/to/other.mp3");
	run(mode);
	assert(stays("usb/to/plain.mp3"));
	outside("usb/to/other.mp3", "usb/to/plain.mp3");
	run(mode);
	assert(stays("usb/to/plain.mp3"));
	clean();

	// Two of one song: which of them it was nobody can say.
	mark(at("usb/in/03 Same [Usb].mp3"));
	outside("usb/in/03 Same [Usb].mp3", "usb/in/04 Same [Usb].mp3");
	run(mode);
	assert(stays("usb/in/03 Same [Usb].mp3"));
	// One deleted, the other where it was all along.
	assert(unlink(at("usb/in/04 Same [Usb].mp3")) == 0);
	run(mode);
	assert(stays("usb/in/03 Same [Usb].mp3"));
	outside("usb/to/03 Same [Usb].mp3", "usb/in/03 Same [Usb].mp3");
	run(mode);
	assert(stays("usb/in/03 Same [Usb].mp3"));
	// A copy beside the one that stays, and two copies of one that goes.
	song("usb/to/05 Same [Usb].mp3", "same5");
	run(mode);
	assert(stays("usb/in/03 Same [Usb].mp3"));
	assert(unlink(at("usb/to/05 Same [Usb].mp3")) == 0);
	run(mode);
	outside("usb/in/03 Same [Usb].mp3", "usb/to/06 Same [Usb].mp3");
	song("usb/to/07 Same [Usb].mp3", "same5");
	run(mode);
	assert(stays("usb/in/03 Same [Usb].mp3"));
	clean();

	// Another size, another time, another title: another song.
	static const struct {
		const char *name, *text;
		time_t when;
	} OTHERS[] = {{"usb/to/08 Two [Usb].mp3", "two22", 1700000000},
				  {"usb/to/08 Two [Usb].mp3", "two2", 1700000100},
				  {"usb/to/08 Too [Usb].mp3", "two2", 1700000000},
				  {"usb/to/08 Two [Usc].mp3", "two2", 1700000000}};
	for (size_t i = 0; i < sizeof(OTHERS) / sizeof(OTHERS[0]); i++) {
		mark(at("usb/in/02 Two [Usb].mp3"));
		assert(unlink(at("usb/in/02 Two [Usb].mp3")) == 0);
		put(OTHERS[i].name, OTHERS[i].text);
		write_time(OTHERS[i].name, OTHERS[i].when);
		run(mode);
		assert(stays("usb/in/02 Two [Usb].mp3"));
		assert(unlink(at(OTHERS[i].name)) == 0);
		song("usb/in/02 Two [Usb].mp3", "two2");
		run(mode);
		assert(stays("usb/in/02 Two [Usb].mp3"));
		clean();
	}

	// A folder, with an album that is known by its folder: its pin, its days.
	mark(at("usb/to/11 One [Usb].mp3"));
	run_sql("INSERT INTO PINS(kind,value) SELECT 1,album||char(31)||album_key FROM MEDIA_TABLE WHERE path='@/usb/to/11 One [Usb].mp3'");
	outside("usb/to", "usb/went");
	run(mode);
	assert(marked("usb/went/11 One [Usb].mp3"));
	assert(count("SELECT COUNT(*) FROM PINS p JOIN MEDIA_TABLE m ON p.value=m.album||char(31)||m.album_key"
				 " WHERE p.kind=1 AND m.path='@/usb/went/11 One [Usb].mp3'") == 1);
	assert(count("SELECT COUNT(*) FROM LISTENING_DAYS d JOIN MEDIA_TABLE m ON d.album_value=m.album||char(31)||m.album_key"
				 " WHERE d.path='@/usb/went/11 One [Usb].mp3' AND m.path=d.path") == 1);
	clean();

	// The tracks of a sheet.
	put("usb/went/disc.cue", "FILE \"disc.wav\" WAVE\n  TRACK 01 AUDIO\n    TITLE \"A\"\n    INDEX 01 00:00:00\n"
							 "  TRACK 02 AUDIO\n    TITLE \"B\"\n    INDEX 01 01:00:00\n");
	put("usb/went/disc.wav", "x");
	run(mode);
	mark(at("usb/went/disc.cue?track=2"));
	outside("usb/went", "usb/to");
	run(mode);
	assert(marked("usb/to/disc.cue?track=2"));
	assert(unlink(at("usb/to/disc.cue")) == 0 && unlink(at("usb/to/disc.wav")) == 0);
	run(mode);
	clean();

	// A folder that cannot be read is not gone, and nothing is concluded from
	// what was not seen.
	if (geteuid() != 0) {
		mark(at("usb/in/02 Two [Usb].mp3"));
		song("usb/to/02 Two [Usb].mp3", "two2");
		assert(chmod(at("usb/in"), 0) == 0);
		run(mode);
		assert(chmod(at("usb/in"), 0700) == 0);
		assert(marked("usb/in/02 Two [Usb].mp3"));
		run(mode);
		assert(marked("usb/in/02 Two [Usb].mp3"));
		assert(unlink(at("usb/to/02 Two [Usb].mp3")) == 0);
		run(mode);
		clean();
	}

	// A scan that was stopped, and the next one to the end.
	mark(at("usb/in/02 Two [Usb].mp3"));
	outside("usb/in/02 Two [Usb].mp3", "usb/to/02 Two [Usb].mp3");
	scan_reached = false;
	scan_slow = true;
	assert(scan_launch(card, mode));
	while (!scan_reached) {
		usleep(1000);
	}
	library_scan_stop();
	scan_slow = false;
	wait_scan();
	assert(stays("usb/in/02 Two [Usb].mp3"));
	run(SCAN_UPDATE);
	assert(marked("usb/to/02 Two [Usb].mp3"));
	clean();

	// A folder that is not among the chosen ones any more has gone nowhere.
	mark(at("usb/to/02 Two [Usb].mp3"));
	folder("usb2");
	song("usb2/02 Two [Usb].mp3", "two2");
	const char *names[] = {"usb2"};
	library_scan_folders_set(names, 1);
	run(mode);
	library_scan_folders_set(NULL, 0);
	assert(marked("usb/to/02 Two [Usb].mp3"));
	run(mode);
	assert(marked("usb/to/02 Two [Usb].mp3"));
	clean();

	assert(number("SELECT COUNT(*) FROM LEFT_SONGS") == 0);
	check_settled("moved outside");
	assert(filetree_remove(at("usb")) && filetree_remove(at("usb2")));
	run(mode);
}

// Everything is in one folder, and that has another name.
static void check_outside_all(scan_mode_t mode) {
	char other[500];
	snprintf(other, sizeof(other), "%s2", card);
	assert(mkdir(other, 0777) == 0);
	char kept[500];
	snprintf(kept, sizeof(kept), "%s", card);
	snprintf(card, sizeof(card), "%s", other);
	library_close();
	folder(".local");
	folder("Music");
	song("Music/01 One [All].mp3", "one");
	song("Music/02 Two [All].mp3", "two2");
	library_set_card_root(card);
	assert(library_open(at(".local/library.db")));
	library_playlist_writer_t *w = library_playlist_write_begin("Mine");
	assert(w && library_playlist_write_end(w, true));
	run(SCAN_FULL);
	mark(at("Music/01 One [All].mp3"));
	outside("Music", "Musik");
	run(mode);
	assert(marked("Musik/01 One [All].mp3"));
	assert(number("SELECT COUNT(*) FROM MEDIA_TABLE") == 2);

	// The card shows nothing: nothing has gone anywhere.
	outside("Musik", ".away");
	run(mode);
	outside(".away", "Musik");
	run(mode);
	assert(stays("Musik/01 One [All].mp3"));
	library_close();
	assert(filetree_remove(card));
	snprintf(card, sizeof(card), "%s", kept);
	library_set_card_root(card);
	assert(library_open(at(".local/library.db")));
}

static void check_outside_many(void) {
	enum { MANY = 5000 };
	clean();
	folder("lot");
	for (int i = 0; i < MANY; i++) {
		char name[80], text[40];
		if (i % 12 == 0) {
			snprintf(name, sizeof(name), "lot/%d", i / 12);
			folder(name);
		}
		snprintf(name, sizeof(name), "lot/%d/%02d Song %d [Lot %d].mp3", i / 12, i % 12, i, i / 12);
		snprintf(text, sizeof(text), "%d", i);
		song(name, text);
	}
	run(SCAN_FULL);
	assert(exec("INSERT INTO PLAY_COUNTS SELECT path,rowid,1 FROM MEDIA_TABLE WHERE path LIKE '%/lot/%'") &&
		   exec("INSERT INTO M3U_Mine(idx,path,present) SELECT rowid,path,1 FROM MEDIA_TABLE WHERE path LIKE '%/lot/%'"));
	for (int i = 0; i < 3; i++) {
		uint32_t started = now_ms();
		run(SCAN_FULL);
		printf("%d songs scanned in %u ms, nothing moved\n", MANY, now_ms() - started);
	}
	outside("lot", "lot2");
	uint32_t started = now_ms();
	run(SCAN_FULL);
	printf("%d songs scanned in %u ms, all moved\n", MANY, now_ms() - started);
	assert(count("SELECT COUNT(*) FROM PLAY_COUNTS WHERE path LIKE '@/lot2/%'") == MANY && in_queue == 0);
	assert(count("SELECT COUNT(*) FROM M3U_Mine WHERE path LIKE '@/lot2/%' AND present=1") == MANY);
	outside("lot2", "lot");
	started = now_ms();
	run(SCAN_UPDATE);
	printf("%d songs updated in %u ms, all moved\n", MANY, now_ms() - started);
	assert(count("SELECT COUNT(*) FROM PLAY_COUNTS WHERE path LIKE '@/lot/%'") == MANY);
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(card, sizeof(card), "%s/card", argv[1]);
	snprintf(config_file, sizeof(config_file), "%s/config.ini", argv[1]);
	folder("");
	folder(".local");
	library_set_card_root(card);
	assert(library_open(at(".local/library.db")));
	playlists_init(card);
	library_playlist_writer_t *w = library_playlist_write_begin("Mine");
	assert(w && library_playlist_write_end(w, true));
	check_names();
	check_target_rows();
	check_albums();
	check_smart();
	check_cue();
	check_power();
	check_during_scan(SCAN_UPDATE, "r", "r2");
	assert(moved("r2", "r"));
	check_during_scan(SCAN_FULL, "r", "r2");
	assert(moved("r2", "r"));
	check_during_scan(SCAN_FULL, "Rock", "Rock3");
	assert(moved("Rock3", "Rock"));
	check_late();
	check_chosen();
	check_m3u();
	check_foreign();
	check_temporary();
	check_lyrics();
	check_refused();
	library_set_update_listener(tell);
	check_outside(SCAN_UPDATE);
	check_outside(SCAN_FULL);
	check_outside_all(SCAN_UPDATE);
	check_outside_all(SCAN_FULL);
	check_outside_many();
	check_many();
	library_close();
	puts("pathsmoved ok");
	return 0;
}
