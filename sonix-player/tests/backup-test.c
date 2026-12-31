// The user's data out to the card and back. The backup comes off a card, so one
// that is damaged, cut off, made elsewhere or odd in any way must change nothing;
// and whatever goes wrong on the way, in making one or in putting it back, leaves
// what was there before.
#include <assert.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>

#include "src/system/db/sqlite3.h"

#include "src/system/core/config.c"

// The card is pulled, and the player's own storage is not: from the `gone_after`th of these calls on, each one fails.
static int calls, gone_after;
static int gone(void) { return ++calls >= gone_after && gone_after; }
#define rename(a, b) (gone() ? -1 : rename(a, b))
#define fsync(fd) (gone() ? -1 : fsync(fd))
#define mkdir(p, m) (gone() ? -1 : mkdir(p, m))
#define sqlite3_step(s) (gone() ? SQLITE_IOERR : sqlite3_step(s))
#define sqlite3_exec(d, t, c, u, e) (gone() ? SQLITE_IOERR : sqlite3_exec(d, t, c, u, e))
#include "src/system/library/backup.c"
#undef rename
#undef fsync
#undef mkdir
#undef sqlite3_step
#undef sqlite3_exec

static char card[400], player[400], folder[500];

static void run(const char *format, ...) {
	char command[2000];
	va_list args;
	va_start(args, format);
	vsnprintf(command, sizeof(command), format, args);
	va_end(args);
	assert(system(command) == 0);
}

static void put(const char *path, const char *text) {
	FILE *f = fopen(path, "w");
	assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

static void in_db(const char *path, const char *text) {
	sqlite3 *db;
	char *error = NULL;
	assert(sqlite3_open(path, &db) == SQLITE_OK);
	if (sqlite3_exec(db, text, NULL, NULL, &error) != SQLITE_OK) {
		printf("%s\n%s\n", error, text);
		assert(false);
	}
	assert(sqlite3_close(db) == SQLITE_OK);
}

static void live(const char *file, const char *text) {
	char path[600];
	snprintf(path, sizeof(path), "%s/.local/%s.db", card, file);
	in_db(path, text);
}

// A card and settings with nothing of the user's yet: the player's own tables.
static void fresh(void) {
	run("rm -rf '%s' '%s'; mkdir -p '%s/.local' '%s'", card, player, card, player);
	live("library",
		 "CREATE TABLE MEDIA_TABLE(path TEXT);"
		 "CREATE TABLE FAVOURITES(path TEXT PRIMARY KEY, name TEXT, artist TEXT, added_at INT);"
		 "CREATE TABLE PLAY_COUNTS(path TEXT PRIMARY KEY, plays INT NOT NULL, last_played INT);"
		 "CREATE TABLE LISTENING_DAYS(path TEXT, day TEXT, name TEXT, artist TEXT, album TEXT, album_value TEXT,"
		 " album_artist TEXT, seconds REAL, plays INT, PRIMARY KEY(path,day));"
		 "CREATE TABLE PLAY_HISTORY(id INTEGER PRIMARY KEY AUTOINCREMENT, path TEXT NOT NULL, name TEXT,"
		 " artist TEXT, played_at INT);"
		 "CREATE TABLE PINS(id INTEGER PRIMARY KEY, kind INT, value TEXT, name TEXT, UNIQUE(kind, value));"
		 "CREATE TABLE SMART_LISTS(id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT, genres TEXT, artists TEXT,"
		 " decades TEXT, favourite INT, quality INT, played INT, added INT, ord INT, max INT, folder TEXT);"
		 "CREATE TABLE TOTALS(plays INT); INSERT INTO TOTALS VALUES(0);"
		 "CREATE TRIGGER plays_add AFTER INSERT ON PLAY_COUNTS BEGIN UPDATE TOTALS SET plays=plays+NEW.plays; END;"
		 "CREATE TRIGGER plays_remove AFTER DELETE ON PLAY_COUNTS BEGIN UPDATE TOTALS SET plays=plays-OLD.plays; END;");
	live("audiobooks",
		 "CREATE TABLE AUDIOBOOK_TABLE(path TEXT PRIMARY KEY, name TEXT COLLATE NOCASE, size INT, mtime INT,"
		 " last_played INT DEFAULT 0, resume_file TEXT, resume_pos REAL, author TEXT DEFAULT '', series TEXT DEFAULT '',"
		 " series_part REAL, added INT DEFAULT 0, folder INT DEFAULT 0, summary TEXT);"
		 "CREATE TABLE AUDIOBOOK_FINISHED(path TEXT PRIMARY KEY, finished_at INT DEFAULT 0);"
		 "CREATE TABLE AUDIOBOOK_BOOKMARKS(id INTEGER PRIMARY KEY, book TEXT, file TEXT, pos REAL,"
		 " label TEXT DEFAULT '', created INT DEFAULT 0);");
	live("radio",
		 "CREATE TABLE FAVOURITES(uuid TEXT PRIMARY KEY, name TEXT, url TEXT, favicon TEXT, codec TEXT, bitrate INTEGER,"
		 " country TEXT, tags TEXT, country_name TEXT, latitude REAL, longitude REAL, region TEXT, added INTEGER);"
		 "CREATE TABLE RECENT(uuid TEXT PRIMARY KEY, name TEXT, url TEXT, favicon TEXT, codec TEXT, bitrate INTEGER,"
		 " country TEXT, tags TEXT, country_name TEXT, latitude REAL, longitude REAL, region TEXT, played INTEGER);");
	live("podcast",
		 "CREATE TABLE PODCAST_SUBS(id INTEGER PRIMARY KEY, title TEXT, author TEXT, image TEXT,"
		 " followed_at INTEGER DEFAULT 0, url TEXT, episodes INTEGER DEFAULT 0);"
		 "CREATE TABLE PODCAST_RSS(id INTEGER PRIMARY KEY, url TEXT);");
	char path[600];
	snprintf(path, sizeof(path), "%s/config.ini", player);
	config_store_init(config_main_store(), path);
	config_set("ui", "language", "English");
	config_set("wireless", "wifi", "1");
	config_set("clock", "zone", "Asia/Jakarta");
	assert(config_save());
	snprintf(path, sizeof(path), "%s/ebook.ini", player);
	config_store_init(config_ebook_store(), path);
	config_store_set(config_ebook_store(), "ebook", "font_size", "20");
	assert(config_store_save(config_ebook_store()));
}

// What somebody has after a year. 1200 songs, which is more than one CHUNK_ROWS.
static void lived_in(void) {
	fresh();
	live("library",
		 "INSERT INTO MEDIA_TABLE VALUES('/sd/a.flac');"
		 "INSERT INTO FAVOURITES VALUES('/sd/a.flac','A \"quoted\" name','Björk',5),('/sd/gone.flac',NULL,NULL,6);"
		 "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<1200)"
		 " INSERT INTO PLAY_COUNTS SELECT '/sd/'||i,i,i*10 FROM n;"
		 "INSERT INTO LISTENING_DAYS SELECT path,'2026-12-30','n','a','b','v','aa',12.5,plays FROM PLAY_COUNTS;"
		 "INSERT INTO PLAY_HISTORY VALUES(7,'/sd/a.flac','A','B',99);"
		 "INSERT INTO PINS VALUES(3,1,'rock','Rock');"
		 "INSERT INTO SMART_LISTS VALUES(4,'mine','','','',1,0,0,0,0,50,NULL);"
		 "CREATE TABLE \"M3U_road \"\"66\"\"\"(idx INTEGER PRIMARY KEY, path TEXT, title TEXT, artist TEXT,"
		 " seconds INT, present INT, mount INT);"
		 "INSERT INTO \"M3U_road \"\"66\"\"\" VALUES(0,'/sd/a.flac','A','B',200,1,1),(1,'/sd/b.flac','B','B',201,1,1);");
	live("audiobooks",
		 "INSERT INTO AUDIOBOOK_TABLE(path,name,size,mtime,last_played,resume_file,resume_pos,summary) VALUES"
		 "('/sd/Audiobooks/x.m4b','X',10,11,12,NULL,99.5,'long'),('/sd/Audiobooks/unread.m4b','U',1,1,0,NULL,NULL,'');"
		 "INSERT INTO AUDIOBOOK_FINISHED VALUES('/sd/Audiobooks/y.m4b',44);"
		 "INSERT INTO AUDIOBOOK_BOOKMARKS VALUES(1,'/sd/Audiobooks/x.m4b','/sd/Audiobooks/x.m4b',5.5,'here',1);");
	live("radio", "INSERT INTO FAVOURITES(uuid,name,url,latitude,added) VALUES('u1','One','http://one',1.5,1);"
				  "INSERT INTO RECENT(uuid,name,url,played) VALUES('u2','Two','http://two',2);");
	live("podcast",
		 "INSERT INTO PODCAST_SUBS VALUES(-9,'P','A','http://i',1,'http://feed',3);"
		 "INSERT INTO PODCAST_RSS VALUES(-9,'http://feed');"
		 "CREATE TABLE PODCAST_EPISODES(key TEXT PRIMARY KEY, path TEXT, title TEXT, show TEXT, image TEXT,"
		 " feed_id INTEGER DEFAULT 0, episode_id INTEGER DEFAULT 0, position REAL DEFAULT 0, duration REAL DEFAULT 0,"
		 " played INTEGER DEFAULT 0, touched INTEGER DEFAULT 0);"
		 "INSERT INTO PODCAST_EPISODES VALUES('k','Podcasts/e.mp3','E','P','',-9,77,33.5,1800,0,5);");
	run("mkdir -p '%s/.local/eq' '%s/PEQ' '%s/.local/covers' && echo t0=15 >'%s/.local/eq/Mine.ini'"
		" && echo 'Preamp: -3 dB' >'%s/PEQ/Buds.TXT' && echo x >'%s/PEQ/photo.jpg' && echo /sd/Music >'%s/scan_folders.txt'"
		" && echo secret-session >'%s/lastfm.session' && echo secret-key >'%s/streamkeys'",
		card, card, card, card, card, card, player, player, player);

	config_set("ui", "accent", "teal");
	config_set("ui", "language", "Deutsch");
	config_set("eq", "band0", "15");
	config_set("streaming", "tiles", "a,b");
	config_set("streaming", "keys_file", "/secret/keys");
	config_set("wireless", "bt_name", "secret-name");
	config_set("lastfm", "enabled", "1");
	config_set("clock", "rtc_drift_ppm", "secret-drift");
	config_set("system", "adb", "1");
	config_set("somethingnew", "password", "secret-new");
	config_set("player", "volume", "33");
	config_set("library", "log_database", "1");
	assert(config_save());
	config_store_set(config_ebook_store(), "ebook", "pos_1234", "5 600");
	config_store_set(config_ebook_store(), "bookmarks", "b_1234_0", "5 700 A line");
	assert(config_store_save(config_ebook_store()));
}

static int dump_row(void *file, int count, char **values, char **names) {
	for (int i = 0; i < count; i++) {
		fprintf(file, "%s=%s|", names[i], values[i] ? values[i] : "NULL");
	}
	fputc('\n', file);
	return 0;
}

static int by_name(const void *a, const void *b) {
	const config_entry_t *x = a, *y = b;
	int order = strcmp(x->section, y->section);
	return order ? order : strcmp(x->key, y->key);
}

// Everything the player has, as one text: allocated.
static char *state(void) {
	static const char *const FILES_[] = {"library", "audiobooks", "radio", "podcast"};
	char *text = NULL;
	size_t size;
	FILE *f = open_memstream(&text, &size);
	for (int i = 0; i < 4; i++) {
		char path[600];
		snprintf(path, sizeof(path), "%s/.local/%s.db", card, FILES_[i]);
		sqlite3 *db;
		sqlite3_stmt *stmt;
		assert(sqlite3_open(path, &db) == SQLITE_OK);
		assert(sqlite3_prepare_v2(db, "SELECT name,sql FROM sqlite_master WHERE type='table' ORDER BY name", -1, &stmt, NULL) == 0);
		while (sqlite3_step(stmt) == SQLITE_ROW) {
			fprintf(f, "== %s %s\n", FILES_[i], sqlite3_column_text(stmt, 0));
			char *all = sqlite3_mprintf("SELECT * FROM \"%w\" ORDER BY 1", sqlite3_column_text(stmt, 0));
			assert(sqlite3_exec(db, all, dump_row, f, NULL) == SQLITE_OK);
			sqlite3_free(all);
		}
		sqlite3_finalize(stmt);
		sqlite3_close(db);
	}
	char command[2000], line[500];
	snprintf(command, sizeof(command), "cd '%s' && for f in $(ls -d .local/eq/* PEQ/* 2>/dev/null; ls %s/*); do echo \"$f\";"
			 " case $f in *.ini) awk '/^.[a-z]*.$/{s=$0;next} /=/{print s $0}' \"$f\" | sort;; *) cat \"$f\";; esac; done",
			 card, player);
	FILE *p = popen(command, "r");
	while (fgets(line, sizeof(line), p)) {
		fputs(line, f);
	}
	pclose(p);
	static config_entry_t sorted[CONFIG_MAX_ENTRIES];
	memcpy(sorted, g_main.entries, sizeof(sorted));
	qsort(sorted, g_main.count, sizeof(sorted[0]), by_name);
	for (int i = 0; i < g_main.count; i++) {
		fprintf(f, "mem %s/%s=%s\n", sorted[i].section, sorted[i].key, sorted[i].value);
	}
	fclose(f);
	return text;
}

static void unchanged(const char *what, const char *before) {
	char *after = state();
	if (strcmp(after, before) != 0) {
		printf("changed: %s\n", what);
		fflush(stdout);
		char path[600];
		snprintf(path, sizeof(path), "%s/a", player);
		put(path, before);
		snprintf(path, sizeof(path), "%s/b", player);
		put(path, after);
		run("diff '%s/a' '%s/b' | head -20", player, player);
		assert(false);
	}
	free(after);
}

static bool has(const char *text, const char *part) { return strstr(text, part) != NULL; }

// Writes the list of files again after the test changed one: what somebody can
// do who knows how, and what a damaged card cannot.
static void seal(void) { assert(list_write(folder, "test")); }

static void in_backup(const char *text) {
	char path[600];
	snprintf(path, sizeof(path), "%s/data.db", folder);
	in_db(path, text);
}

static void round_trip(void) {
	backup_info_t info;
	lived_in();
	assert(backup_info(card, &info) == BACKUP_NONE);
	assert(backup_restore(card) == BACKUP_NONE);
	assert(backup_make(card, "2.1") == BACKUP_OK);
	assert(backup_info(card, &info) == BACKUP_OK && info.made > 1700000000 && info.bytes > 1000);
	char *before = state();

	// Nothing secret, nothing of the device, under any name in any file.
	run("! grep -ra -e secret -e wireless -e lastfm -e clock -e jpg -e log_database -e 'volume = 33' -e adb '%s'", folder);
	run("grep -q Deutsch '%s/settings.ini' && grep -q 'b_1234_0' '%s/ebooks.ini'", folder, folder);
	run("test \"$(ls '%s' | tr '\\n' ' ')\" = 'backup.txt data.db ebooks.ini settings.ini '", folder);
	run("test \"$(ls -A '%s' | grep -c Sonix)\" = 1", card);

	// Back onto the same player: all as it was, but the moment the table of
	// the audiobooks lost nothing a scan has made.
	assert(backup_restore(card) == BACKUP_OK);
	unchanged("back on the same player", before);
	free(before);

	// Onto another one that has been used in between.
	run("mv '%s' '%s.keep'", folder, player);
	fresh();
	run("mv '%s.keep' '%s'", player, folder);
	live("library", "INSERT INTO FAVOURITES VALUES('/sd/new.flac','N','N',1); INSERT INTO PLAY_COUNTS VALUES('/sd/1',50,1);"
					"INSERT INTO PINS VALUES(9,1,'rock','other'); CREATE TABLE \"M3U_Other\"(idx INTEGER PRIMARY KEY, path TEXT);");
	live("audiobooks", "INSERT INTO AUDIOBOOK_TABLE(path,name,size,mtime,resume_pos,summary) VALUES('/sd/Audiobooks/x.m4b','X2',20,21,7,'S'),"
					   "('/sd/Audiobooks/z.m4b','Z',1,1,8,'')");
	run("echo /sd/Else >'%s/scan_folders.txt'; echo AC/DC >'%s/artist_exceptions.txt'; mkdir -p '%s/.local/eq'; echo t0=1 >'%s/.local/eq/Own.ini'",
		player, player, card, card);
	config_set("ui", "text_size", "2");
	config_set("wireless", "bt_name", "this one");
	assert(backup_restore(card) == BACKUP_OK);
	char *after = state();
	assert(has(after, "path=/sd/a.flac|name=A \"quoted\" name|artist=Björk|added_at=5|") && has(after, "/sd/gone.flac|name=NULL"));
	assert(!has(after, "new.flac") && has(after, "plays=720600|") && has(after, "path=/sd/1200|plays=1200|last_played=12000"));
	assert(has(after, "id=3|kind=1|value=rock|name=Rock") && has(after, "M3U_road \"66\"") && !has(after, "M3U_Other"));
	assert(has(after, "name=X2|size=20|mtime=21|last_played=12|resume_file=NULL|resume_pos=99.5|") && has(after, "summary=S|"));
	assert(has(after, "name=Z|size=1|mtime=1|last_played=0|resume_file=NULL|resume_pos=NULL|"));
	assert(has(after, "id=-9|title=P|") && has(after, "position=33.5|") && has(after, "uuid=u1|") && has(after, "uuid=u2|"));
	assert(has(after, "Mine.ini\nt0=15") && has(after, "Own.ini\nt0=1\n") && has(after, "Buds.TXT\nPreamp") && has(after, "/sd/Music"));
	assert(!has(after, "/sd/Else") && !has(after, "AC/DC") && !has(after, ".undo") && !has(after, ".tmp"));
	assert(has(after, "mem ui/language=Deutsch") && has(after, "mem ui/accent=teal") && !has(after, "text_size"));
	assert(has(after, "bt_name=this one") && has(after, "clock/zone=Asia/Jakarta") && has(after, "[ebook]pos_1234 = 5 600"));
	free(after);
}

// Each of these is refused, and nothing has changed.
static void refused(const char *what, backup_result_t want, const char *before) {
	backup_result_t got = backup_restore(card);
	if (got != want) {
		printf("%s: %d and not %d\n", what, got, want);
		assert(false);
	}
	unchanged(what, before);
	run("rm -rf '%s' && cp -R '%s.good' '%s'", folder, player, folder);
}

static void odd_backups(void) {
	lived_in();
	assert(backup_make(card, "2.1") == BACKUP_OK);
	run("rm -rf '%s.good' && cp -R '%s' '%s.good'", player, folder, player);
	// The player has gone on since.
	live("library", "INSERT INTO FAVOURITES VALUES('/sd/since.flac','S','S',7); UPDATE PLAY_COUNTS SET last_played=1");
	config_set("ui", "accent", "red");
	assert(config_save());
	char *now = state();

	static const char *const NAMES[] = {"settings.ini", "ebooks.ini", "data.db", "backup.txt"};
	for (int i = 0; i < 4; i++) {
		run("rm '%s/%s'", folder, NAMES[i]);
		refused("a file missing", BACKUP_DAMAGED, now);
		run("f='%s/%s'; n=$(wc -c <\"$f\"); head -c $((n * 2 / 3)) \"$f\" >\"$f.x\"; mv \"$f.x\" \"$f\"", folder, NAMES[i]);
		refused("a file cut off", BACKUP_DAMAGED, now);
		run("f='%s/%s'; printf Z | dd of=\"$f\" bs=1 seek=90 conv=notrunc 2>/dev/null", folder, NAMES[i]);
		refused("a file with another byte", BACKUP_DAMAGED, now);
		run("f='%s/%s'; mv \"$f\" \"$f.x\"; ln -s \"$f.x\" \"$f\"", folder, NAMES[i]);
		refused("a link", BACKUP_DAMAGED, now);
	}
	// Broken inside, with a list that fits it.
	run("f='%s/data.db'; dd if=/dev/urandom of=\"$f\" bs=1024 seek=20 count=40 conv=notrunc 2>/dev/null", folder);
	seal();
	refused("a broken database", BACKUP_DAMAGED, now);
	run("echo nonsense >'%s/data.db'", folder);
	seal();
	refused("no database at all", BACKUP_DAMAGED, now);
	run("cp '%s/data.db' '%s/data.db-journal'", folder, folder);
	refused("a journal beside it", BACKUP_DAMAGED, now);

	// Values that are not what they should be.
	static const char *const VALUES[] = {
		"UPDATE FAVOURITES SET name=hex(zeroblob(3000)) WHERE added_at=6",
		"UPDATE FAVOURITES SET artist=x'00010203' WHERE added_at=6",
		"UPDATE FAVOURITES SET artist='a'||char(0)||'b' WHERE added_at=6",
		"UPDATE FAVOURITES SET added_at='soon' WHERE added_at=6",
		"UPDATE FAVOURITES SET path=NULL WHERE added_at=6",
		"UPDATE PLAY_COUNTS SET plays=1.5 WHERE path='/sd/1100'",
		"UPDATE AUDIOBOOK_BOOKMARKS SET pos=9e999",
		"INSERT INTO FILES VALUES('eq/long.ini',hex(zeroblob(40000)))",
		"CREATE TABLE \"M3U_a\nb\"(idx INTEGER PRIMARY KEY, path TEXT)",
		"CREATE TABLE M3U_strange(other TEXT)",
		"ALTER TABLE FAVOURITES RENAME COLUMN path TO way",
	};
	for (size_t i = 0; i < sizeof(VALUES) / sizeof(VALUES[0]); i++) {
		in_backup(VALUES[i]);
		seal();
		refused(VALUES[i], BACKUP_FAILED, now);
	}

	// One from a player that writes them differently.
	run("f='%s/backup.txt'; sed 's/^format 1$/format 2/' \"$f\" >\"$f.x\"; mv \"$f.x\" \"$f\"", folder);
	backup_info_t info;
	assert(backup_info(card, &info) == BACKUP_NEWER);
	refused("a newer format", BACKUP_NEWER, now);
	free(now);

	// A link on the card in the place of a folder or of the file written beside.
	run("mkdir -p '%s/elsewhere'; rm -rf '%s/.local/eq'; ln -s '%s/elsewhere' '%s/.local/eq'", player, card, player, card);
	now = state();
	refused("a folder that is a link", BACKUP_FAILED, now);
	free(now);
	run("rm '%s/.local/eq'; mkdir '%s/.local/eq'; ln -s '%s/elsewhere/x' '%s/.local/eq/Mine.ini.tmp'", card, card, player, card);
	assert(backup_restore(card) == BACKUP_OK);
	run("grep -q t0=15 '%s/.local/eq/Mine.ini' && test -z \"$(ls -A '%s/elsewhere')\"", card, player);

	// What a newer player added is left out and the rest is taken; names that
	// lead anywhere else do nothing; a view is not a table.
	in_backup("CREATE TABLE NEWS(x TEXT); INSERT INTO NEWS VALUES('n');"
			  "ALTER TABLE FAVOURITES ADD COLUMN stars INT; UPDATE FAVOURITES SET stars=5;"
			  "CREATE TRIGGER t AFTER INSERT ON FAVOURITES BEGIN DELETE FROM FAVOURITES; END;"
			  "DROP TABLE PINS; CREATE VIEW PINS AS SELECT 1 AS id,2 AS kind,'v' AS value,'n' AS name;"
			  "INSERT INTO FILES VALUES('../../evil.ini','x'),('eq/../../evil.ini','x'),('eq/.evil.ini','x'),"
			  "('lastfm.session','evil'),('config.ini','evil'),('PEQ/evil.sh','x'),('MSEB/Fine.ini','v0=1')");
	run("printf '[wireless]\\nbt_name = evil\\n[ui]\\nlanguage = ../../evil\\naccent = blue\\n[player]\\nplayback_mode = 77\\n"
		"[audio]\\nblend = 1\\n[system]\\nadb = 0\\n' >'%s/settings.ini'", folder);
	seal();
	assert(backup_restore(card) == BACKUP_OK);
	char *after = state();
	run("test -z \"$(find '%s' '%s' -name '*evil*')\" && test -f '%s/.local/MSEB/Fine.ini'", card, player, card);
	assert(!has(after, "NEWS") && !has(after, "stars") && !has(after, "since.flac") && has(after, "/sd/a.flac"));
	assert(!has(after, "evil") && !has(after, "playback_mode") && has(after, "secret-session") && has(after, "value=rock"));
	assert(has(after, "ui/accent=blue") && has(after, "audio/blend=1") && has(after, "bt_name=secret-name") && has(after, "adb=1"));
	free(after);

	// One from an older player, without what came later.
	run("rm -rf '%s' && cp -R '%s.good' '%s'", folder, player, folder);
	in_backup("ALTER TABLE SMART_LISTS DROP COLUMN folder; DROP TABLE PINS; DROP TABLE FILES; DROP TABLE PODCAST_EPISODES;"
			  "DROP TABLE \"M3U_road \"\"66\"\"\"");
	seal();
	run("f='%s/backup.txt'; test -f \"$f\"", folder);
	live("library", "UPDATE PINS SET name='kept'; DELETE FROM SMART_LISTS");
	assert(backup_restore(card) == BACKUP_OK);
	after = state();
	assert(has(after, "name=kept") && has(after, "name=mine|") && has(after, "position=33.5|") && has(after, "Mine.ini"));
	free(after);
}

// The card pulled at every single step, once each.
static void interrupted(void) {
	backup_info_t info;
	lived_in();
	live("library", "DELETE FROM PLAY_COUNTS WHERE plays>12; DELETE FROM LISTENING_DAYS WHERE plays>12");
	assert(backup_make(card, "2.1") == BACKUP_OK);
	config_set("ui", "accent", "red");
	assert(config_save());
	live("library", "INSERT INTO FAVOURITES VALUES('/sd/since.flac','S','S',7)");
	char *now = state();
	run("rm -rf '%s.good' && cp -R '%s' '%s.good'", player, folder, player);

	backup_result_t result = BACKUP_FAILED;
	int step = 1;
	for (; result != BACKUP_OK; step++) {
		calls = 0;
		gone_after = step;
		result = backup_make(card, "2.1");
		gone_after = 0;
		unchanged("a backup that was interrupted", now);
		list_t list;
		char found[PATH_LEN];
		folder_find(card, found);
		assert(folder_check(found, &list) == BACKUP_OK && backup_info(card, &info) == BACKUP_OK);
		assert(step < 5000);
	}
	printf("backup interrupted at %d steps\n", step - 2);
	assert(step > 20);
	run("rm -rf '%s'* && cp -R '%s.good' '%s'", card[0] ? folder : "/nowhere", player, folder);

	result = BACKUP_FAILED;
	for (step = 1; result != BACKUP_OK; step++) {
		calls = 0;
		gone_after = step;
		result = backup_restore(card);
		gone_after = 0;
		if (result != BACKUP_OK) {
			// A pulled card has the unfinished files on it still; they are nobody's.
			run("find '%s' '%s' \\( -name '*.tmp' -o -name '*.undo' \\) -delete", card, player);
			unchanged("a restore that was interrupted", now);
		}
		assert(step < 5000);
	}
	printf("restore interrupted at %d steps\n", step - 2);
	assert(step > 50);
	free(now);
	now = state();
	assert(!has(now, "since.flac") && has(now, "[ui]accent = teal"));
	free(now);

	// Between the two renames there is only the one before, and it is found.
	run("mv '%s' '%s.old'", folder, folder);
	assert(backup_info(card, &info) == BACKUP_OK && backup_restore(card) == BACKUP_OK);
	assert(backup_make(card, "2.1") == BACKUP_OK);
	run("test -d '%s' && ! test -e '%s.old' && ! test -e '%s.new'", folder, folder, folder);
}

// No room: no file may grow past a size, which is how a write fails then too.
static void full_card(void) {
	lived_in();
	assert(backup_make(card, "2.1") == BACKUP_OK);
	backup_info_t info, still;
	assert(backup_info(card, &info) == BACKUP_OK);
	signal(SIGXFSZ, SIG_IGN);
	struct rlimit all, little;
	getrlimit(RLIMIT_FSIZE, &all);
	char *now = state();
	for (rlim_t room = 0; room < 200 * 1024; room = room * 3 + 100) {
		little = all;
		little.rlim_cur = room;
		setrlimit(RLIMIT_FSIZE, &little);
		backup_result_t made = backup_make(card, "2.1");
		setrlimit(RLIMIT_FSIZE, &all);
		assert(made == BACKUP_FAILED || made == BACKUP_FULL);
		assert(backup_info(card, &still) == BACKUP_OK && still.made == info.made && still.bytes == info.bytes);
		run("! test -e '%s.new'", folder);
		unchanged("a backup on a full card", now);
	}
	free(now);

	// Putting it back needs room as well.
	run("mv '%s' '%s.keep'", folder, player);
	fresh();
	run("mv '%s.keep' '%s'", player, folder);
	now = state();
	for (rlim_t room = 0; room < 100 * 1024; room = room * 3 + 100) {
		little = all;
		little.rlim_cur = room;
		setrlimit(RLIMIT_FSIZE, &little);
		backup_result_t put_back = backup_restore(card);
		setrlimit(RLIMIT_FSIZE, &all);
		assert(put_back == BACKUP_FAILED);
		unchanged("a restore on a full card", now);
	}
	free(now);
	assert(backup_restore(card) == BACKUP_OK);
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(card, sizeof(card), "%s/card", argv[1]);
	snprintf(player, sizeof(player), "%s/player", argv[1]);
	snprintf(folder, sizeof(folder), "%s/" BACKUP_FOLDER, card);
	for (size_t i = 0; i < COUNT(TABLES); i++) {
		size_t columns = 1;
		for (const char *c = TABLES[i].columns; *c; c++) {
			columns += *c == ',';
		}
		assert(strlen(TABLES[i].types) == columns);
	}
	round_trip();
	odd_backups();
	interrupted();
	full_card();
	puts("ok");
	return 0;
}
