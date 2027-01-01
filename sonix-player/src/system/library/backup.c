#include "backup.h"

#include "src/system/core/config.h"
#include "src/system/core/sha256.h"
#include "src/system/core/utils.h"
#include "src/system/db/sqlite3.h"
#include "src/system/library/filetree.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

// The folder holds the two settings files, everything else in one database, and
// a list of these with their sizes and sums. It is read back from a card that
// may have been anywhere: whatever is in it is checked against what is written
// here, and nothing of it is ever used in the place of a file of the player's.

// Raised when a player of today could no longer read what is written.
#define FORMAT 1

#define PATH_LEN 1024
#define TEXT_LEN 4096			// of one value
#define BODY_LEN (64 * 1024)	// of one preset
#define PRESETS_MAX 500			// of each kind
#define PLAYLISTS_MAX 2000
#define PLAYLIST_NAME_LEN 240	// a table's name with room for its quotes, see library.c
#define CHUNK_ROWS 500

// ---------------------------------------------------------------------------
// Which settings go
// ---------------------------------------------------------------------------

// Only what is named here. Whatever is added to the settings later stays out
// until somebody has thought about it: Wi-Fi, Bluetooth, sign-ins, the clock, the
// cable, the logs and the developer options are not here on purpose. An equaliser
// for each output is: the addresses in it are what finds the headphones again.
static const char *const SECTIONS[] = {
	"audio", "audiobook", "balance", "bit_perfect_hold", "crossfeed", "eq", "eq_outputs", "gearboy", "home",
	"keyboard", "keys", "library", "metronome", "more", "mseb", "music", "other", "peq", "player", "podcast",
	"power", "quickpanel", "radio", "screen", "soundfield", "streaming", "ui", "visualiser",
};

// Of those, what belongs to one device or to the moment.
static const char *const KEYS_LEFT_OUT[] = {
	"audio/buffer_time_ms", "library/log_database", "player/volume", "player/volume_balanced", "player/volume_usb",
	"podcast/api_base", "podcast/apple_base", "power/axp_charge_current", "power/bluetooth_off",
	"power/radio_park_seconds", "power/standby_mem_max_instant", "radio/api_host", "screen/brightness",
	"streaming/keys_file", "ui/bootlogo_file",
};

// The numbers whose readers take them as they are. The others are kept within
// their limits where they are read.
static const struct {
	const char *key;
	int min, max;
} RANGES[] = {
	{"player/playback_mode", 0, 4}, {"audio/replaygain_last", 0, 3}, {"audio/dsd_gain_last", 0, 6},
	{"ebook/font_size", 14, 50},	{"ebook/line_space", 0, 16},	 {"ebook/margin", 8, 40},
	{"ebook/word_space", 0, 6},		{"ebook/theme", 0, 2},			 {"ebook/turn", 0, 2},
};

#define COUNT(list) (sizeof(list) / sizeof((list)[0]))

static bool in_list(const char *const *list, size_t count, const char *word) {
	for (size_t i = 0; i < count; i++) {
		if (strcmp(list[i], word) == 0) {
			return true;
		}
	}
	return false;
}

static bool in_range(const char *name, const char *value) {
	for (size_t i = 0; i < COUNT(RANGES); i++) {
		if (strcmp(RANGES[i].key, name) == 0) {
			char *end;
			long number = strtol(value, &end, 10);
			return end == value || (number >= RANGES[i].min && number <= RANGES[i].max);
		}
	}
	return true;
}

static bool setting_goes(const char *section, const char *key, const char *value) {
	char name[80];
	snprintf(name, sizeof(name), "%s/%s", section, key);
	if (!in_list(SECTIONS, COUNT(SECTIONS), section) || in_list(KEYS_LEFT_OUT, COUNT(KEYS_LEFT_OUT), name)) {
		return false;
	}
	// The name of a file in the firmware, and not a way to one elsewhere.
	if (strcmp(name, "ui/language") == 0 && (strchr(value, '/') || value[0] == '.')) {
		return false;
	}
	return in_range(name, value);
}

static bool ebook_setting_goes(const char *section, const char *key, const char *value) {
	char name[80];
	snprintf(name, sizeof(name), "%s/%s", section, key);
	return (strcmp(section, "ebook") == 0 || strcmp(section, "bookmarks") == 0) && in_range(name, value);
}

// ---------------------------------------------------------------------------
// Which rows go
// ---------------------------------------------------------------------------

typedef struct {
	const char *file;	 // the database on the card, "<card>/.local/<file>.db"
	const char *name;	 // the table in it
	const char *saved;	 // and in the backup
	const char *columns; // the first `keys` of them tell one row from another
	// One letter for each: text, a whole number or any number; a capital one is
	// never NULL. 'B' is a text as long as a preset may be.
	const char *types;
	int keys;
	const char *where;	  // the rows that go, all when NULL
	const char *clear;	  // instead of emptying the table before it is put back
	const char *conflict; // what a row does that is there already
	const char *make;	  // for a table the player makes when it first needs it
} table_t;

static const table_t TABLES[] = {
	{"library", "FAVOURITES", "FAVOURITES", "path,name,artist,added_at", "Ttti", 1},
	{"library", "PLAY_COUNTS", "PLAY_COUNTS", "path,plays,last_played", "TIi", 1},
	{"library", "LISTENING_DAYS", "LISTENING_DAYS",
	 "path,day,name,artist,album,album_value,album_artist,seconds,plays", "TTtttttri", 2},
	{"library", "PLAY_HISTORY", "PLAY_HISTORY", "id,path,name,artist,played_at", "ITtti", 1},
	{"library", "PINS", "PINS", "id,kind,value,name", "IItt", 1},
	{"library", "SMART_LISTS", "SMART_LISTS",
	 "id,name,genres,artists,decades,favourite,quality,played,added,ord,max,folder", "Ittttiiiiiit", 1},
	// A scan reads the rest of a book again, and keeps its place.
	{"audiobooks", "AUDIOBOOK_TABLE", "AUDIOBOOK_TABLE",
	 "path,name,last_played,resume_file,resume_pos,added,folder", "Ttitrii", 1,
	 .where = "(last_played>0 OR resume_pos>0)", .clear = "last_played=0,resume_file=NULL,resume_pos=NULL",
	 .conflict = "ON CONFLICT(path) DO UPDATE SET last_played=excluded.last_played,"
				 "resume_file=excluded.resume_file,resume_pos=excluded.resume_pos"},
	{"audiobooks", "AUDIOBOOK_FINISHED", "AUDIOBOOK_FINISHED", "path,finished_at", "Ti", 1},
	{"audiobooks", "AUDIOBOOK_BOOKMARKS", "AUDIOBOOK_BOOKMARKS", "id,book,file,pos,label,created", "ITTrti", 1},
	{"radio", "FAVOURITES", "RADIO_FAVOURITES",
	 "uuid,name,url,favicon,codec,bitrate,country,tags,country_name,latitude,longitude,region,added",
	 "Tttttitttrrti", 1},
	{"radio", "RECENT", "RADIO_RECENT",
	 "uuid,name,url,favicon,codec,bitrate,country,tags,country_name,latitude,longitude,region,played",
	 "Tttttitttrrti", 1},
	{"podcast", "PODCAST_SUBS", "PODCAST_SUBS", "id,title,author,image,followed_at,url,episodes", "Itttiti", 1},
	{"podcast", "PODCAST_RSS", "PODCAST_RSS", "id,url", "It", 1},
	{"podcast", "PODCAST_EPISODES", "PODCAST_EPISODES",
	 "key,path,title,show,image,feed_id,episode_id,position,duration,played,touched", "Tttttiirrii", 1,
	 .make = "key TEXT PRIMARY KEY,path TEXT,title TEXT,show TEXT,image TEXT,feed_id INTEGER DEFAULT 0,"
			 "episode_id INTEGER DEFAULT 0,position REAL DEFAULT 0,duration REAL DEFAULT 0,"
			 "played INTEGER DEFAULT 0,touched INTEGER DEFAULT 0"},
};

static const char *const DATABASES[] = {"library", "audiobooks", "radio", "podcast"};

// A playlist is a table of its own in library.db, called after it.
#define PLAYLIST_PREFIX "M3U_"
static const table_t PLAYLIST = {
	"library", NULL, NULL, "idx,path,title,artist,seconds,present,mount", "ITttiii", 1,
	.make = "idx INTEGER PRIMARY KEY,path TEXT,title TEXT,artist TEXT,seconds INT,present INT,mount INT"};

// Small files go as rows: the presets, and the two lists beside the settings.
static const table_t FILES = {NULL, "FILES", "FILES", "name,body", "TB", 1};

static const struct {
	const char *kind, *folder, *extension;
} PRESETS[] = {
	{"eq", ".local/eq", ".ini"},
	{"MSEB", ".local/MSEB", ".ini"},
	{"PEQ", "PEQ", ".txt"},
};
static const char *const LISTS[] = {"scan_folders.txt", "artist_exceptions.txt"};

// ---------------------------------------------------------------------------
// SQLite
// ---------------------------------------------------------------------------

// With sqlite3_mprintf's own %w, which is how a name goes between quotes.
static bool sql(sqlite3 *db, const char *format, ...) {
	va_list args;
	va_start(args, format);
	char *text = sqlite3_vmprintf(format, args);
	va_end(args);
	bool ok = text && sqlite3_exec(db, text, NULL, NULL, NULL) == SQLITE_OK;
	if (!ok) {
		fprintf(stderr, "backup: %s (%s)\n", sqlite3_errmsg(db), text ? text : "no memory");
	}
	sqlite3_free(text);
	return ok;
}

static sqlite3 *db_open(const char *path, int flags) {
	sqlite3 *db = NULL;
	if (sqlite3_open_v2(path, &db, flags, NULL) != SQLITE_OK) {
		fprintf(stderr, "backup: cannot open %s: %s\n", path, sqlite3_errmsg(db));
		sqlite3_close(db);
		return NULL;
	}
	sqlite3_busy_timeout(db, 5000);
	sqlite3_limit(db, SQLITE_LIMIT_LENGTH, 1024 * 1024);
	return db;
}

// A real table: not a view, and not one made up by a module.
static bool has_table(sqlite3 *db, const char *schema, const char *name) {
	sqlite3_stmt *stmt = NULL;
	char *text = sqlite3_mprintf("SELECT 1 FROM \"%w\".sqlite_master WHERE type='table' AND rootpage>0"
								 " AND name=%Q COLLATE NOCASE", schema, name);
	bool found = text && sqlite3_prepare_v2(db, text, -1, &stmt, NULL) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW;
	sqlite3_finalize(stmt);
	sqlite3_free(text);
	return found;
}

static bool has_column(sqlite3 *db, const char *schema, const char *table, const char *column) {
	return sqlite3_table_column_metadata(db, schema, table, column, NULL, NULL, NULL, NULL, NULL) == SQLITE_OK;
}

static bool value_fits(sqlite3_stmt *stmt, int column, char type) {
	const int kind = sqlite3_column_type(stmt, column);
	if (kind == SQLITE_NULL) {
		return !isupper((unsigned char)type);
	}
	switch (tolower((unsigned char)type)) {
	case 'i':
		return kind == SQLITE_INTEGER;
	case 'r':
		return kind == SQLITE_INTEGER || (kind == SQLITE_FLOAT && isfinite(sqlite3_column_double(stmt, column)));
	default: {
		const char *text = kind == SQLITE_TEXT ? (const char *)sqlite3_column_text(stmt, column) : NULL;
		size_t bytes = (size_t)sqlite3_column_bytes(stmt, column);
		return text && bytes <= (type == 'B' ? BODY_LEN : TEXT_LEN) && strlen(text) == bytes;
	}
	}
}

// Copies the columns of `t` that both sides have, every value looked at on the
// way. Into the backup (`saving`) the table is made and a row that does not fit is
// left out; out of it such a row stops the whole of it.
//
// A few hundred rows at a time, so that the player waits for its own database no
// longer than that takes.
static bool copy_table(const table_t *t, sqlite3 *from, const char *from_name, sqlite3 *to, const char *to_schema,
					   const char *to_name, bool saving) {
	char columns[256] = "", keys[64] = "", marks[64] = "", types[32] = "";
	int count = 0, left_out = 0;
	const char *c = t->columns;
	for (int i = 0; t->types[i]; i++) {
		char column[32];
		int len = (int)strcspn(c, ",");
		snprintf(column, sizeof(column), "%.*s", len, c);
		c += len + (c[len] == ',');
		if (!has_column(from, "main", from_name, column) || (!saving && !has_column(to, to_schema, to_name, column))) {
			// One from before the column was there; without its key it is nothing.
			if (isupper((unsigned char)t->types[i])) {
				fprintf(stderr, "backup: %s has no %s\n", from_name, column);
				return false;
			}
			continue;
		}
		const char *comma = count ? "," : "";
		snprintf(columns + strlen(columns), sizeof(columns) - strlen(columns), "%s%s", comma, column);
		snprintf(marks + strlen(marks), sizeof(marks) - strlen(marks), "%s?", comma);
		if (i < t->keys) {
			snprintf(keys + strlen(keys), sizeof(keys) - strlen(keys), "%s%s", comma, column);
		}
		types[count++] = t->types[i];
	}

	if (saving && !sql(to, "CREATE TABLE \"%w\"(%s,UNIQUE(%s))", to_name, columns, keys)) {
		return false;
	}

	char *read_text = sqlite3_mprintf("SELECT rowid,%s FROM \"%w\" WHERE rowid>?1%s%s ORDER BY rowid LIMIT %d", columns,
									  from_name, saving && t->where ? " AND " : "", saving && t->where ? t->where : "",
									  CHUNK_ROWS);
	// A row the player replaced meanwhile comes by twice, the second time as it is.
	char *write_text = sqlite3_mprintf("INSERT%s INTO \"%w\".\"%w\"(%s) VALUES(%s) %s", saving ? " OR REPLACE" : "",
									   to_schema, to_name, columns, marks, !saving && t->conflict ? t->conflict : "");
	sqlite3_stmt *read = NULL, *write = NULL;
	bool ok = read_text && write_text && sqlite3_prepare_v2(from, read_text, -1, &read, NULL) == SQLITE_OK &&
			  sqlite3_prepare_v2(to, write_text, -1, &write, NULL) == SQLITE_OK;
	sqlite3_int64 last = INT64_MIN;
	for (int rows = CHUNK_ROWS; ok && rows == CHUNK_ROWS;) {
		rows = 0;
		sqlite3_bind_int64(read, 1, last);
		int rc;
		while (ok && (rc = sqlite3_step(read)) == SQLITE_ROW) {
			rows++;
			last = sqlite3_column_int64(read, 0);
			bool fits = true;
			for (int i = 0; i < count; i++) {
				fits = fits && value_fits(read, i + 1, types[i]);
				sqlite3_bind_value(write, i + 1, sqlite3_column_value(read, i + 1));
			}
			if (!fits) {
				left_out++;
				ok = saving;
				continue;
			}
			ok = sqlite3_step(write) == SQLITE_DONE;
			sqlite3_reset(write);
		}
		ok = ok && rc == SQLITE_DONE;
		sqlite3_reset(read);
	}
	if (!ok) {
		fprintf(stderr, "backup: %s: %s / %s\n", from_name, sqlite3_errmsg(from), sqlite3_errmsg(to));
	}
	if (left_out) {
		fprintf(stderr, "backup: %s: %d rows are not what they should be\n", from_name, left_out);
	}
	sqlite3_finalize(read);
	sqlite3_finalize(write);
	sqlite3_free(read_text);
	sqlite3_free(write_text);
	return ok;
}

// Every table of a playlist, by name. To be freed with playlists_free().
static bool playlists_list(sqlite3 *db, char ***names_out, int *count_out) {
	char **names = calloc(PLAYLISTS_MAX, sizeof(*names));
	int count = 0;
	sqlite3_stmt *stmt = NULL;
	bool ok = names && sqlite3_prepare_v2(db, "SELECT name FROM main.sqlite_master WHERE type='table' AND rootpage>0"
											  " AND name LIKE 'M3U\\_%' ESCAPE '\\' ORDER BY rowid",
										  -1, &stmt, NULL) == SQLITE_OK;
	int rc = SQLITE_DONE;
	while (ok && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
		const char *name = (const char *)sqlite3_column_text(stmt, 0);
		ok = name && count < PLAYLISTS_MAX && (names[count] = strdup(name)) != NULL;
		count += ok;
	}
	ok = ok && rc == SQLITE_DONE;
	sqlite3_finalize(stmt);
	*names_out = names;
	*count_out = count;
	return ok;
}

static void playlists_free(char **names, int count) {
	for (int i = 0; names && i < count; i++) {
		free(names[i]);
	}
	free(names);
}

static bool playlist_name_fits(const char *name) {
	size_t len = strlen(name);
	if (len <= strlen(PLAYLIST_PREFIX) || len > PLAYLIST_NAME_LEN) {
		return false;
	}
	for (const char *c = name; *c; c++) {
		if ((unsigned char)*c < 0x20) {
			return false;
		}
	}
	return true;
}

// ---------------------------------------------------------------------------
// The small files
// ---------------------------------------------------------------------------

// Where the file called `name` in the backup belongs, or false when it is none
// of the player's.
static bool small_file_path(const char *card, const char *name, char *out, size_t size) {
	const char *slash = strchr(name, '/');
	if (!slash) {
		const char *settings = config_path();
		const char *end = settings ? strrchr(settings, '/') : NULL;
		return in_list(LISTS, COUNT(LISTS), name) && settings &&
			   (size_t)snprintf(out, size, "%.*s%s", end ? (int)(end - settings) + 1 : 0, settings, name) < size;
	}
	const char *file = slash + 1;
	const char *dot = strrchr(file, '.');
	if (file[0] == '.' || !dot || strlen(file) > 104) {
		return false;
	}
	for (const char *c = file; *c; c++) {
		if ((unsigned char)*c < 0x20 || strchr("/\\:*?\"<>|", *c)) {
			return false;
		}
	}
	for (size_t i = 0; i < COUNT(PRESETS); i++) {
		if (strlen(PRESETS[i].kind) == (size_t)(slash - name) && strncmp(PRESETS[i].kind, name, slash - name) == 0 &&
			strcasecmp(dot, PRESETS[i].extension) == 0) {
			return (size_t)snprintf(out, size, "%s/%s/%s", card, PRESETS[i].folder, file) < size;
		}
	}
	return false;
}

// One file as a row. One that is not there, too long or not a text is no error.
static bool small_file_save(sqlite3_stmt *write, const char *card, const char *name) {
	char path[PATH_LEN];
	struct stat st;
	if (!small_file_path(card, name, path, sizeof(path)) || lstat(path, &st) != 0 || !S_ISREG(st.st_mode) ||
		st.st_size > BODY_LEN) {
		return true;
	}
	char *body = malloc(BODY_LEN + 1);
	FILE *f = body ? fopen(path, "r") : NULL;
	size_t len = f ? fread(body, 1, BODY_LEN, f) : 0;
	bool ok = f && !ferror(f);
	if (f) {
		fclose(f);
	}
	if (ok && !memchr(body, '\0', len)) {
		sqlite3_bind_text(write, 1, name, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(write, 2, body, (int)len, SQLITE_TRANSIENT);
		ok = sqlite3_step(write) == SQLITE_DONE;
		sqlite3_reset(write);
	}
	free(body);
	return ok;
}

static bool small_files_save(const char *card, sqlite3 *to) {
	sqlite3_stmt *write = NULL;
	bool ok = sql(to, "CREATE TABLE FILES(name TEXT PRIMARY KEY,body TEXT)") &&
			  sqlite3_prepare_v2(to, "INSERT INTO FILES(name,body) VALUES(?,?)", -1, &write, NULL) == SQLITE_OK;
	for (size_t i = 0; ok && i < COUNT(LISTS); i++) {
		ok = small_file_save(write, card, LISTS[i]);
	}
	for (size_t i = 0; ok && i < COUNT(PRESETS); i++) {
		char path[PATH_LEN];
		snprintf(path, sizeof(path), "%s/%s", card, PRESETS[i].folder);
		DIR *dir = opendir(path);
		struct dirent *e;
		for (int n = 0; ok && dir && n < PRESETS_MAX && (e = readdir(dir)) != NULL; n++) {
			char name[300];
			snprintf(name, sizeof(name), "%s/%s", PRESETS[i].kind, e->d_name);
			ok = small_file_save(write, card, name);
		}
		if (dir) {
			closedir(dir);
		}
	}
	sqlite3_finalize(write);
	return ok;
}

static bool small_file_write(const char *path, const char *body) {
	char dir[PATH_LEN];
	snprintf(dir, sizeof(dir), "%s", path);
	*strrchr(dir, '/') = '\0';
	mkdir(dir, 0777);
	FILE *f = file_create_new(path);
	bool ok = f && fputs(body, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
	return f && fclose(f) == 0 && ok;
}

// Whether a folder of the player's on the card is one, or not there yet: a link
// in its place would lead a restore elsewhere.
static bool card_folders_real(const char *card) {
	char path[PATH_LEN];
	struct stat st;
	snprintf(path, sizeof(path), "%s/.local", card);
	bool real = lstat(path, &st) != 0 || S_ISDIR(st.st_mode);
	for (size_t i = 0; i < COUNT(PRESETS); i++) {
		snprintf(path, sizeof(path), "%s/%s", card, PRESETS[i].folder);
		real = real && (lstat(path, &st) != 0 || S_ISDIR(st.st_mode));
	}
	return real;
}

typedef enum { SMALL_WRITE, SMALL_TAKE, SMALL_DROP } small_step_t;

// In two steps, so that only names change once the databases are written:
// beside the files that are there first, then over them.
static bool small_files_restore(const char *card, sqlite3 *from, small_step_t step) {
	if (!has_table(from, "main", FILES.name)) {
		return true;
	}
	sqlite3_stmt *read = NULL;
	bool ok = sqlite3_prepare_v2(from, "SELECT name,body FROM FILES", -1, &read, NULL) == SQLITE_OK;
	bool there[COUNT(LISTS)] = {false};
	int rc = SQLITE_ERROR;
	while (ok && (rc = sqlite3_step(read)) == SQLITE_ROW) {
		char path[PATH_LEN], beside[PATH_LEN + 8];
		if (!value_fits(read, 0, 'T') || !value_fits(read, 1, 'B')) {
			ok = false;
			break;
		}
		const char *name = (const char *)sqlite3_column_text(read, 0);
		if (!small_file_path(card, name, path, sizeof(path))) {
			fprintf(stderr, "backup: no place for a file in it\n");
			continue;
		}
		for (size_t i = 0; i < COUNT(LISTS); i++) {
			there[i] = there[i] || strcmp(LISTS[i], name) == 0;
		}
		snprintf(beside, sizeof(beside), "%s.tmp", path);
		if (step == SMALL_WRITE) {
			ok = small_file_write(beside, (const char *)sqlite3_column_text(read, 1));
		} else if (step == SMALL_DROP) {
			unlink(beside);
		} else if (rename(beside, path) != 0) {
			fprintf(stderr, "backup: cannot replace %s\n", path);
		}
	}
	sqlite3_finalize(read);

	// Without its file a list is the one the player comes with.
	for (size_t i = 0; step == SMALL_TAKE && i < COUNT(LISTS); i++) {
		char path[PATH_LEN];
		if (!there[i] && small_file_path(card, LISTS[i], path, sizeof(path))) {
			unlink(path);
		}
	}
	return ok && rc == SQLITE_DONE;
}

// ---------------------------------------------------------------------------
// The folder and its list
// ---------------------------------------------------------------------------

enum { FILE_SETTINGS, FILE_EBOOKS, FILE_DATA, FILE_COUNT };

static const struct {
	const char *name;
	uint64_t most; // bytes
} PARTS[FILE_COUNT] = {
	{"settings.ini", 256 * 1024},
	{"ebooks.ini", 256 * 1024},
	{"data.db", 64 * 1024 * 1024},
};

#define LIST_NAME "backup.txt"
#define LIST_LEN 4096

typedef struct {
	int64_t made;
	struct {
		uint64_t bytes;
		char sum[SHA256_HEX_LEN]; // "" for a file the backup does not have
	} parts[FILE_COUNT];
} list_t;

static void folder_path(const char *card, const char *suffix, char out[PATH_LEN]) {
	snprintf(out, PATH_LEN, "%.900s/" BACKUP_FOLDER "%s", card, suffix);
}

static void part_path(const char *folder, const char *name, char out[PATH_LEN]) {
	snprintf(out, PATH_LEN, "%.980s/%s", folder, name);
}

static bool sync_path(const char *path) {
	int fd = open(path, O_RDONLY);
	bool ok = fd >= 0 && fsync(fd) == 0;
	if (fd >= 0) {
		close(fd);
	}
	return ok;
}

static bool file_sum(const char *path, uint64_t most, uint64_t *bytes, char sum[SHA256_HEX_LEN]) {
	struct stat st;
	if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || (uint64_t)st.st_size > most) {
		return false;
	}
	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}
	sha256_ctx ctx;
	sha256_init(&ctx);
	*bytes = 0;
	char buf[8192];
	size_t n;
	while (*bytes <= most && (n = fread(buf, 1, sizeof(buf), f)) > 0) {
		sha256_update(&ctx, buf, n);
		*bytes += n;
	}
	bool ok = !ferror(f) && *bytes <= most;
	fclose(f);
	sha256_final_hex(&ctx, sum);
	return ok;
}

static void text_sum(const char *text, size_t len, char sum[SHA256_HEX_LEN]) {
	sha256_ctx ctx;
	sha256_init(&ctx);
	sha256_update(&ctx, text, len);
	sha256_final_hex(&ctx, sum);
}

static bool list_write(const char *folder, const char *version) {
	char text[LIST_LEN], path[PATH_LEN], sum[SHA256_HEX_LEN];
	int len = snprintf(text, sizeof(text), "Made by Sonix Pivot. A backup whose files were changed is not put back.\n"
					   "format %d\nmade %" PRId64 "\nplayer %.60s\n", FORMAT, (int64_t)time(NULL), version ? version : "");
	for (int i = 0; i < FILE_COUNT; i++) {
		uint64_t bytes;
		part_path(folder, PARTS[i].name, path);
		if (!file_sum(path, PARTS[i].most, &bytes, sum)) {
			fprintf(stderr, "backup: %s cannot be read back\n", path);
			return false;
		}
		len += snprintf(text + len, sizeof(text) - len, "file %s %" PRIu64 " %s\n", PARTS[i].name, bytes, sum);
	}
	// Its own sum last: a list that was cut off has none.
	text_sum(text, (size_t)len, sum);
	snprintf(text + len, sizeof(text) - len, "end %s\n", sum);
	part_path(folder, LIST_NAME, path);
	return small_file_write(path, text);
}

static backup_result_t list_read(const char *folder, list_t *out) {
	memset(out, 0, sizeof(*out));
	char path[PATH_LEN], text[LIST_LEN];
	struct stat st;
	if (stat(folder, &st) != 0) {
		return BACKUP_NONE;
	}
	part_path(folder, LIST_NAME, path);
	if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
		return BACKUP_DAMAGED;
	}
	FILE *f = fopen(path, "r");
	size_t len = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
	if (f) {
		fclose(f);
	}
	text[len] = '\0';

	int format = 0;
	const char *at = strstr(text, "\nformat ");
	if (!at || sscanf(at, "\nformat %d\n", &format) != 1 || format < 1) {
		return BACKUP_DAMAGED;
	}
	if (format > FORMAT) {
		return BACKUP_NEWER;
	}
	char sum[SHA256_HEX_LEN], said[SHA256_HEX_LEN] = "";
	const char *end = strstr(text, "\nend ");
	if (!end || sscanf(end, "\nend %64[0-9a-f]", said) != 1) {
		return BACKUP_DAMAGED;
	}
	text_sum(text, (size_t)(end + 1 - text), sum);
	if (strcmp(sum, said) != 0) {
		return BACKUP_DAMAGED;
	}

	for (const char *line = text; line < end; line = strchr(line, '\n') + 1) {
		char name[32];
		uint64_t bytes;
		sscanf(line, "made %" SCNd64, &out->made);
		if (sscanf(line, "file %31s %" SCNu64 " %64[0-9a-f]", name, &bytes, said) != 3) {
			continue;
		}
		for (int i = 0; i < FILE_COUNT; i++) {
			if (strcmp(PARTS[i].name, name) == 0 && bytes <= PARTS[i].most) {
				out->parts[i].bytes = bytes;
				memcpy(out->parts[i].sum, said, sizeof(said));
			}
		}
	}
	return BACKUP_OK;
}

// Whether all is there as the list says and the database is sound.
static backup_result_t folder_check(const char *folder, list_t *list) {
	backup_result_t result = list_read(folder, list);
	if (result != BACKUP_OK) {
		return result;
	}
	char path[PATH_LEN], sum[SHA256_HEX_LEN];
	for (int i = 0; i < FILE_COUNT; i++) {
		uint64_t bytes;
		part_path(folder, PARTS[i].name, path);
		if (list->parts[i].sum[0] && (!file_sum(path, PARTS[i].most, &bytes, sum) || bytes != list->parts[i].bytes ||
									  strcmp(sum, list->parts[i].sum) != 0)) {
			fprintf(stderr, "backup: %s is not as it was written\n", path);
			return BACKUP_DAMAGED;
		}
	}
	return BACKUP_OK;
}

// The backup's database, for reading, or NULL when it is not sound.
static sqlite3 *data_open(const char *folder) {
	char path[PATH_LEN];
	struct stat st;
	// What SQLite would take for the rest of the file, and nobody has a sum of.
	static const char *const BESIDE[] = {"data.db-journal", "data.db-wal"};
	for (size_t i = 0; i < COUNT(BESIDE); i++) {
		part_path(folder, BESIDE[i], path);
		if (lstat(path, &st) == 0) {
			return NULL;
		}
	}
	part_path(folder, PARTS[FILE_DATA].name, path);
	sqlite3 *db = db_open(path, SQLITE_OPEN_READONLY);
	if (!db) {
		return NULL;
	}
	sqlite3_db_config(db, SQLITE_DBCONFIG_DEFENSIVE, 1, NULL);
	sqlite3_stmt *stmt = NULL;
	bool ok = sql(db, "PRAGMA trusted_schema=OFF; PRAGMA cell_size_check=ON") &&
			  sqlite3_prepare_v2(db, "PRAGMA integrity_check(1)", -1, &stmt, NULL) == SQLITE_OK &&
			  sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_text(stmt, 0) &&
			  strcmp((const char *)sqlite3_column_text(stmt, 0), "ok") == 0;
	sqlite3_finalize(stmt);
	if (!ok) {
		fprintf(stderr, "backup: its database is damaged\n");
		sqlite3_close(db);
		return NULL;
	}
	return db;
}

// The folder to read: a player switched off between the two renames of
// backup_make() left the one before it under its second name.
static void folder_find(const char *card, char out[PATH_LEN]) {
	char old[PATH_LEN];
	list_t list;
	folder_path(card, "", out);
	folder_path(card, ".old", old);
	backup_result_t found = list_read(out, &list);
	if ((found == BACKUP_NONE || found == BACKUP_DAMAGED) && list_read(old, &list) == BACKUP_OK) {
		folder_path(card, ".old", out);
	}
}

backup_result_t backup_info(const char *card, backup_info_t *out) {
	char folder[PATH_LEN];
	list_t list;
	folder_find(card, folder);
	backup_result_t result = list_read(folder, &list);
	out->made = list.made;
	out->bytes = 0;
	for (int i = 0; i < FILE_COUNT; i++) {
		out->bytes += list.parts[i].bytes;
	}
	return result;
}

// ---------------------------------------------------------------------------
// Making one
// ---------------------------------------------------------------------------

static bool data_save_from(const char *card, const char *file, sqlite3 *to) {
	char path[PATH_LEN];
	struct stat st;
	snprintf(path, sizeof(path), "%.900s/.local/%s.db", card, file);
	if (stat(path, &st) != 0) {
		return true; // nothing of the kind on this card yet
	}
	sqlite3 *from = db_open(path, SQLITE_OPEN_READONLY);
	if (!from) {
		return false;
	}
	bool ok = true;
	for (size_t i = 0; ok && i < COUNT(TABLES); i++) {
		const table_t *t = &TABLES[i];
		if (strcmp(t->file, file) == 0 && has_table(from, "main", t->name)) {
			ok = copy_table(t, from, t->name, to, "main", t->saved, true);
		}
	}
	if (ok && strcmp(file, PLAYLIST.file) == 0) {
		char **names = NULL;
		int count = 0;
		ok = playlists_list(from, &names, &count);
		for (int i = 0; ok && i < count; i++) {
			if (playlist_name_fits(names[i])) {
				ok = copy_table(&PLAYLIST, from, names[i], to, "main", names[i], true);
			}
		}
		playlists_free(names, count);
	}
	sqlite3_close(from);
	return ok;
}

static bool data_save(const char *card, const char *path) {
	sqlite3 *to = db_open(path, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
	// Nothing to go back to in a file that is thrown away when it fails.
	bool ok = to && sql(to, "PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF; BEGIN");
	for (size_t i = 0; ok && i < COUNT(DATABASES); i++) {
		ok = data_save_from(card, DATABASES[i], to);
	}
	ok = ok && small_files_save(card, to) && sql(to, "COMMIT");
	return sqlite3_close(to) == SQLITE_OK && ok && sync_path(path);
}

static bool folder_write(const char *card, const char *folder, const char *version) {
	char path[PATH_LEN];
	if (mkdir(folder, 0777) != 0) {
		return false;
	}
	part_path(folder, PARTS[FILE_SETTINGS].name, path);
	if (!config_store_export(config_main_store(), path, setting_goes)) {
		return false;
	}
	part_path(folder, PARTS[FILE_EBOOKS].name, path);
	if (!config_store_export(config_ebook_store(), path, ebook_setting_goes)) {
		return false;
	}
	part_path(folder, PARTS[FILE_DATA].name, path);
	if (!data_save(card, path) || !list_write(folder, version)) {
		return false;
	}
	sync_path(folder); // which not every file system of a card can do
	return true;
}

static bool card_full(const char *card) {
	struct statvfs fs;
	return statvfs(card, &fs) == 0 && (uint64_t)fs.f_bavail * fs.f_frsize < 256 * 1024;
}

backup_result_t backup_make(const char *card, const char *player_version) {
	char folder[PATH_LEN], fresh[PATH_LEN], old[PATH_LEN];
	folder_path(card, "", folder);
	folder_path(card, ".new", fresh);
	folder_path(card, ".old", old);
	struct stat st;

	if (stat(fresh, &st) == 0) {
		filetree_remove(fresh); // one that was never finished
	}
	list_t list;
	sqlite3 *data = NULL;
	bool ok = folder_write(card, fresh, player_version) && folder_check(fresh, &list) == BACKUP_OK &&
			  (data = data_open(fresh)) != NULL;
	sqlite3_close(data);
	if (ok) {
		// From here on one whole backup is there at any moment, under one of the
		// two names folder_find() looks for.
		bool had = stat(folder, &st) == 0;
		if (had) {
			if (stat(old, &st) == 0) {
				filetree_remove(old);
			}
			ok = rename(folder, old) == 0;
		}
		if (ok && rename(fresh, folder) != 0) {
			ok = false;
			if (had) {
				rename(old, folder);
			}
		}
		sync_path(card);
	}
	if (!ok) {
		bool full = card_full(card);
		filetree_remove(fresh);
		fprintf(stderr, "backup: not made%s\n", full ? ", the card is full" : "");
		return full ? BACKUP_FULL : BACKUP_FAILED;
	}
	if (stat(old, &st) == 0) {
		filetree_remove(old);
	}
	return BACKUP_OK;
}

// ---------------------------------------------------------------------------
// Putting it back
// ---------------------------------------------------------------------------

static bool playlists_restore(sqlite3 *from, sqlite3 *live) {
	char **names = NULL;
	int count = 0;
	bool ok = playlists_list(live, &names, &count);
	for (int i = 0; ok && i < count; i++) {
		ok = sql(live, "DROP TABLE main.\"%w\"", names[i]);
	}
	playlists_free(names, count);
	names = NULL;
	count = 0;
	ok = ok && playlists_list(from, &names, &count);
	for (int i = 0; ok && i < count; i++) {
		ok = playlist_name_fits(names[i]) && sql(live, "CREATE TABLE main.\"%w\"(%s)", names[i], PLAYLIST.make) &&
			 copy_table(&PLAYLIST, from, names[i], live, "main", names[i], false);
	}
	playlists_free(names, count);
	return ok;
}

// All of it within the one transaction that is open on `live`.
static bool data_restore(sqlite3 *from, sqlite3 *live) {
	bool ok = true;
	for (size_t i = 0; ok && i < COUNT(TABLES); i++) {
		const table_t *t = &TABLES[i];
		const char *schema = strcmp(t->file, DATABASES[0]) == 0 ? "main" : t->file;
		// Not in a backup from before there was such a table: what is there stays.
		if (!has_table(from, "main", t->saved)) {
			continue;
		}
		if (t->make) {
			ok = sql(live, "CREATE TABLE IF NOT EXISTS \"%w\".\"%w\"(%s)", schema, t->name, t->make);
		}
		ok = ok && (t->clear ? sql(live, "UPDATE \"%w\".\"%w\" SET %s", schema, t->name, t->clear)
							 : sql(live, "DELETE FROM \"%w\".\"%w\"", schema, t->name)) &&
			 copy_table(t, from, t->saved, live, schema, t->name, false);
	}
	return ok && playlists_restore(from, live);
}

// The card's four databases as one, so that they change together or not at all.
static sqlite3 *live_open(const char *card) {
	char path[PATH_LEN];
	snprintf(path, sizeof(path), "%.900s/.local/%s.db", card, DATABASES[0]);
	sqlite3 *live = db_open(path, SQLITE_OPEN_READWRITE);
	for (size_t i = 1; live && i < COUNT(DATABASES); i++) {
		snprintf(path, sizeof(path), "%.900s/.local/%s.db", card, DATABASES[i]);
		if (!sql(live, "ATTACH %Q AS \"%w\"", path, DATABASES[i])) {
			sqlite3_close(live);
			return NULL;
		}
	}
	return live;
}

typedef struct {
	config_store_t *store;
	config_goes_t goes;
	int part;
	char undo[PATH_LEN];
	bool changed;
} settings_t;

static bool settings_restore(settings_t *s, const char *folder, const list_t *list) {
	char path[PATH_LEN];
	const char *own = config_store_path(s->store);
	if (!list->parts[s->part].sum[0] || !own) {
		return true;
	}
	snprintf(s->undo, sizeof(s->undo), "%s.undo", own);
	part_path(folder, PARTS[s->part].name, path);
	s->changed = config_store_export(s->store, s->undo, s->goes) && config_store_replace(s->store, path, s->goes);
	return s->changed;
}

static void settings_done(settings_t *s, bool keep) {
	if (s->changed && !keep && !config_store_replace(s->store, s->undo, s->goes)) {
		fprintf(stderr, "backup: the settings from before could not be written\n");
	}
	if (s->undo[0]) {
		unlink(s->undo);
	}
}

backup_result_t backup_restore(const char *card) {
	char folder[PATH_LEN];
	list_t list;
	folder_find(card, folder);
	backup_result_t result = folder_check(folder, &list);
	if (result != BACKUP_OK) {
		return result;
	}
	sqlite3 *from = NULL;
	if (list.parts[FILE_DATA].sum[0] && !(from = data_open(folder))) {
		return BACKUP_DAMAGED;
	}

	if (!card_folders_real(card)) {
		fprintf(stderr, "backup: a folder of the player's on the card is a link\n");
		sqlite3_close(from);
		return BACKUP_FAILED;
	}

	settings_t settings[] = {
		{config_main_store(), setting_goes, FILE_SETTINGS, "", false},
		{config_ebook_store(), ebook_setting_goes, FILE_EBOOKS, "", false},
	};
	sqlite3 *live = from ? live_open(card) : NULL;
	bool ok = !from || (live && sql(live, "BEGIN IMMEDIATE") && data_restore(from, live) &&
						small_files_restore(card, from, SMALL_WRITE));
	for (size_t i = 0; ok && i < COUNT(settings); i++) {
		ok = settings_restore(&settings[i], folder, &list);
	}
	ok = ok && (!from || sql(live, "COMMIT"));
	if (!ok && live && !sqlite3_get_autocommit(live)) {
		sql(live, "ROLLBACK");
	}
	sqlite3_close(live);
	for (size_t i = 0; i < COUNT(settings); i++) {
		settings_done(&settings[i], ok);
	}
	if (from) {
		small_files_restore(card, from, ok ? SMALL_TAKE : SMALL_DROP);
	}
	sqlite3_close(from);
	return ok ? BACKUP_OK : BACKUP_FAILED;
}
