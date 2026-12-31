// Playlists and favourites against a real library file: changed while a scan
// has its transaction open, changed by what a row is and not by where it was,
// and hidden with the files that are deleted.
#include <assert.h>
#include "src/system/library/library.c"

static char card[400];

static int number(const char *sql) {
	sqlite3_stmt *stmt = NULL;
	assert(sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW);
	int n = sqlite3_column_int(stmt, 0);
	sqlite3_finalize(stmt);
	return n;
}

static bool join_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)path;
	(void)artist;
	strcat(user, name);
	return true;
}

// The one-letter titles the list shows.
static const char *shown(const char *playlist) {
	static char names[256];
	names[0] = '\0';
	library_index_t *ix =
		library_index_open(LIBRARY_LIST_PLAYLIST, LIBRARY_FILTER_NONE, playlist, LIBRARY_ORDER_DEFAULT, false);
	library_index_window(ix, 0, 100, join_cb, names);
	library_index_close(ix);
	return names;
}

static library_playlist_row_t row(char letter) {
	library_playlist_row_t r = {.seconds = 7, .present = true};
	snprintf(r.path, sizeof(r.path), "%s/%c.flac", card, letter);
	snprintf(r.title, sizeof(r.title), "%c", letter);
	return r;
}

static void make(const char *name, const char *letters) {
	library_playlist_drop(name);
	library_playlist_writer_t *w = library_playlist_write_begin(name);
	for (; *letters; letters++) {
		library_playlist_row_t r = row(*letters);
		assert(library_playlist_write_row(w, &r));
	}
	assert(library_playlist_write_end(w, true));
}

static void put(const char *path) {
	FILE *f = fopen(path, "w");
	assert(f);
	fclose(f);
}

// What the scan has written and not committed is still its own to commit, and
// nothing else has ended its transaction.
static void check_during_scan(void) {
	make("Mine", "ABCDE");
	assert(exec("BEGIN") && exec("INSERT INTO GENRE_TABLE(genre) VALUES('half a scan')"));

	const library_fav_row_t stars[] = {{"/m/1", "1", ""}, {"/m/2", "2", ""}};
	const char *const paths[] = {"/m/1"};
	assert(library_fav_add_many(stars, 2) == 2 && !sqlite3_get_autocommit(db));
	assert(library_fav_remove_many(paths, 1) == 1 && !sqlite3_get_autocommit(db));
	assert(library_playlist_move("Mine", 0, 2) && !sqlite3_get_autocommit(db));
	assert(!strcmp(shown("Mine"), "BCADE"));
	library_index_t *ix = library_index_open(LIBRARY_LIST_PLAYLIST, LIBRARY_FILTER_NONE, "Mine", 0, false);
	int id = library_index_rowid(ix, 1);
	library_index_close(ix);
	library_playlist_row_t c = row('C');
	const char *const gone[] = {c.path};
	assert(library_playlist_remove_rows("Mine", &id, gone, 1) == 1 && !sqlite3_get_autocommit(db));
	library_queue_save(paths, 1, 0, true);
	assert(!sqlite3_get_autocommit(db));
	make("Imported", "XY");
	assert(library_playlist_rename("Imported", "Other") && !sqlite3_get_autocommit(db));
	library_forget_deleted(paths, 1);
	assert(!sqlite3_get_autocommit(db));

	assert(exec("COMMIT"));
	assert(number("SELECT COUNT(*) FROM GENRE_TABLE") == 1 && number("SELECT COUNT(*) FROM FAVOURITES") == 1);
	assert(!strcmp(shown("Mine"), "BADE") && !strcmp(shown("Other"), "XY"));
}

static void check_writer(void) {
	// Whatever happens between two rows is not the writer's to end or undo.
	library_playlist_writer_t *w = library_playlist_write_begin("New");
	library_playlist_row_t r = row('A');
	assert(library_playlist_write_row(w, &r));
	assert(exec("BEGIN")); // a scan can start
	const library_fav_row_t star = {"/m/3", "3", ""};
	assert(library_fav_add_many(&star, 1) == 1);
	assert(library_playlist_write_row(w, &r) && !library_playlist_write_end(w, false));
	assert(exec("COMMIT"));
	assert(library_fav_contains("/m/3") && !library_playlist_exists("New"));

	// A long one, and one with nothing in it.
	w = library_playlist_write_begin("New");
	for (int i = 0; i < 3000; i++) {
		assert(library_playlist_write_row(w, &r));
	}
	assert(library_playlist_write_end(w, true) && library_playlist_count("New") == 3000);
	library_playlist_row_t back;
	assert(library_playlist_page("New", 2999, 1, &back) == 1);
	assert(!strcmp(back.path, r.path) && !strcmp(back.title, "A") && !back.artist[0] && back.seconds == 7 && back.present);
	make("Empty", "");
	assert(library_playlist_exists("Empty") && library_playlist_count("Empty") == 0);
}

static void check_remove(void) {
	make("Mine", "ABACD");
	library_index_t *ix = library_index_open(LIBRARY_LIST_PLAYLIST, LIBRARY_FILTER_NONE, "Mine", 0, false);
	int ids[] = {library_index_rowid(ix, 2), library_index_rowid(ix, 3)};
	assert(library_index_rowid(ix, 5) == -1 && library_index_rowid(ix, -1) == -1);
	library_index_close(ix);
	library_playlist_row_t a = row('A'), c = row('C'), d = row('D');
	const char *const paths[] = {a.path, c.path};

	// The first row is hidden meanwhile: everything stands one place higher.
	assert(exec("UPDATE \"M3U_Mine\" SET present=0 WHERE idx=1"));
	bump_generation(GEN_PLAYLISTS);
	assert(!strcmp(shown("Mine"), "BACD"));
	assert(library_playlist_remove_rows("Mine", ids, paths, 2) == 2);
	assert(!strcmp(shown("Mine"), "BD"));

	// Its number now with another track: that one stays.
	assert(library_playlist_remove_path("Mine", d.path) && library_playlist_append("Mine", &a));
	int last = number("SELECT MAX(idx) FROM \"M3U_Mine\"");
	const char *const was[] = {d.path};
	assert(library_playlist_remove_rows("Mine", &last, was, 1) == 0);
	assert(!strcmp(shown("Mine"), "BA"));
}

static void check_names(void) {
	make("Rock", "AB");
	assert(library_playlist_exists("rock") && !library_playlist_create("ROCK"));
	assert(library_playlist_rename("Rock", "rock") && !strcmp(shown("rock"), "AB"));
	char **names;
	int count = library_playlist_names(&names), found = 0;
	for (int i = 0; i < count; i++) {
		found += !strcmp(names[i], "rock");
		assert(strcmp(names[i], "Rock"));
	}
	library_playlist_names_free(names, count);
	assert(found == 1);
	make("Jazz", "C");
	assert(!library_playlist_rename("Jazz", "ROCK") && !strcmp(shown("Rock"), "AB"));
}

static void check_deleted(void) {
	char sql[1400], path[512];
	for (const char *l = "ABC"; *l; l++) {
		snprintf(path, sizeof(path), "%s/%c.flac", card, *l);
		put(path);
		snprintf(sql, sizeof(sql), "INSERT INTO MEDIA_TABLE(id,path,name) VALUES(%d,'%s','%c')", *l, path, *l);
		assert(exec(sql));
		snprintf(sql, sizeof(sql), "INSERT INTO FAVOURITES(path) VALUES('%s')", path);
		assert(exec(sql));
	}
	make("Mine", "ABCB");
	library_playlist_row_t a = row('A'), b = row('B'), c = row('C');
	const char *const asked[] = {b.path, c.path};
	assert(unlink(b.path) == 0); // and C would not go
	assert(library_forget_deleted(asked, 2) == 1);
	assert(!strcmp(shown("Mine"), "AC"));
	assert(!library_fav_contains(b.path) && library_fav_contains(c.path));
	assert(number("SELECT COUNT(*) FROM \"M3U_Mine\"") == 4); // hidden, not lost

	// A file that cannot be asked about is not a deleted one.
	snprintf(path, sizeof(path), "%s/loop", card);
	assert(symlink("loop", path) == 0);
	snprintf(sql, sizeof(sql), "INSERT INTO MEDIA_TABLE(id,path,name) VALUES(9,'%s','L')", path);
	assert(exec(sql));
	const char *const loop[] = {path};
	assert(library_forget_deleted(loop, 1) == 0);
	(void)a;
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(card, sizeof(card), "%s", argv[1]);
	char file[512];
	snprintf(file, sizeof(file), "%s/library.db", card);
	assert(db_open_file(file));
	check_during_scan();
	check_writer();
	check_remove();
	check_names();
	check_deleted();
	assert(sqlite3_get_autocommit(db));
	puts("playlistrows ok");
	return 0;
}
