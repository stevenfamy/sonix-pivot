// What a row of the audiobook lists carries, that an author's books and the
// books in progress are the right ones, and that no scan loses where a book was
// left.
#undef NDEBUG
#include <assert.h>
#include "src/system/library/audiobookdb.c"

// The scan's helpers from other files, which no list asks for.
bool has_extension(const char *n, const char *e) {
	size_t ln = strlen(n), le = strlen(e);
	return ln > le && strcasecmp(n + ln - le, e) == 0;
}
void file_identity_read(const char *p, file_identity_t *out) { (void)p, memset(out, 0, sizeof(*out)); }
bool file_identity_changed(const char *p, const file_identity_t *was) { return (void)p, (void)was, false; }
void thread_be_background(const char *n) { (void)n; }
bool vorbischap_present(const char *p) { return (void)p, false; }
bool id3chap_present(const char *p) { return (void)p, false; }
mp4_file_t *mp4_open(const char *p) { return (void)p, NULL; }
void mp4_close(mp4_file_t *m) { (void)m; }
int mp4_chapter_count(const mp4_file_t *m) { return (void)m, 0; }
// Each book read may stop the scan, or save a position the way the player does.
static int cancel_after; // books, 0 for never
static const char *save_book;
void metadata_read(const char *p, song_metadata_t *out) {
	(void)p, memset(out, 0, sizeof(*out));
	if (save_book) {
		audiobookdb_save_position(save_book, save_book, 77);
	}
	if (cancel_after && --cancel_after == 0) {
		audiobookdb_scan_stop();
	}
}
char *metadata_read_with_description(const char *p, song_metadata_t *out) { return metadata_read(p, out), NULL; }
bool playlist_is_junk_name(const char *n) { return (void)n, false; }
static const char *late_from, *late_to; // a move the player has not all heard of
bool library_followed(char *path, size_t size) { return late_from && path_moved(path, size, late_from, late_to); }
int library_collate_listorder(void *unused, int la, const void *a, int lb, const void *b) {
	(void)unused;
	int order = memcmp(a, b, (size_t)(la < lb ? la : lb));
	return order ? order : la - lb;
}

static char got[512];

static bool take_row(const char *name, const char *author, const char *path, void *user) {
	(void)user;
	size_t used = strlen(got);
	snprintf(got + used, sizeof(got) - used, "%s|%s|%s;", name, author, path);
	return true;
}

static void check(audiobook_list_t kind, const char *value, audiobook_order_t order, const char *expected) {
	audiobookdb_index_t *ix = audiobookdb_index_open(kind, value, order, false);
	got[0] = '\0';
	int count = audiobookdb_index_window(ix, 0, 10, take_row, NULL);
	assert(count == audiobookdb_index_count(ix));
	if (strcmp(got, expected)) {
		fprintf(stderr, "expected %s\n     got %s\n", expected, got);
		abort();
	}
	audiobookdb_index_close(ix);
}

static char root[] = "/tmp/audiobookdb-test.XXXXXX";

static void book_file(const char *name, bool there) {
	char path[256];
	snprintf(path, sizeof(path), "%s/%s", root, name);
	if (!there) {
		unlink(path);
		return;
	}
	FILE *f = fopen(path, "w");
	assert(f);
	fclose(f);
}

static double position(const char *name) {
	char path[256], file[512];
	double seconds = 0;
	snprintf(path, sizeof(path), "%s/%s", root, name);
	return audiobookdb_get_position(path, file, sizeof(file), &seconds) ? seconds : -1;
}

static void scan(int stop_after) {
	cancel_after = stop_after;
	assert(audiobookdb_scan_start(root));
	while (audiobookdb_scan_running()) {
		usleep(1000);
	}
	cancel_after = 0;
}

static void check_scans(void) {
	assert(mkdtemp(root));
	exec("DELETE FROM AUDIOBOOK_TABLE");
	char path[3][256];
	const char *names[] = {"a.mp3", "b.mp3", "c.mp3"};
	for (int i = 0; i < 3; i++) {
		book_file(names[i], true);
		snprintf(path[i], sizeof(path[i]), "%s/%s", root, names[i]);
	}
	scan(0);
	assert(audiobookdb_count() == 3);
	for (int i = 0; i < 3; i++) {
		audiobookdb_save_position(path[i], path[i], 100 + i);
	}

	// Stopped at the first book: the others are still listed, and where they
	// were left. The same again, for what the first one left behind.
	for (int n = 0; n < 2; n++) {
		scan(1);
		assert(audiobookdb_count() == 3);
		assert(position("a.mp3") == 100 && position("b.mp3") == 101 && position("c.mp3") == 102);
	}

	// Played on while it runs: the newer place stays, both for a book already
	// read again and for one still to come.
	save_book = path[1];
	scan(0);
	save_book = NULL;
	assert(position("a.mp3") == 100 && position("b.mp3") == 77 && position("c.mp3") == 102);

	// A book whose file is gone leaves the list, but only at the end of a whole
	// scan.
	book_file("b.mp3", false);
	scan(1);
	assert(audiobookdb_count() == 3);
	scan(0);
	assert(audiobookdb_count() == 2 && position("b.mp3") == -1 && position("c.mp3") == 102);

	// A folder that is there and cannot be read says nothing about its books.
	if (getuid() != 0) {
		assert(chmod(root, 0) == 0);
		scan(0);
		assert(chmod(root, 0700) == 0);
		assert(audiobookdb_count() == 2 && position("c.mp3") == 102);
	}

	// One file in a folder is a book of its own; beside a second it is a part.
	char sub[256], part[256];
	snprintf(sub, sizeof(sub), "%s/sub", root);
	snprintf(part, sizeof(part), "%s/x.mp3", sub);
	mkdir(sub, 0700);
	book_file("sub/x.mp3", true);
	scan(0);
	assert(audiobookdb_count() == 3 && !audiobookdb_is_folder_book(sub));
	book_file("sub/y.mp3", true);
	scan(0);
	char book[512];
	assert(audiobookdb_count() == 3 && audiobookdb_is_folder_book(sub));
	assert(audiobookdb_book_for_file(part, book, sizeof(book)) && strcmp(book, sub) == 0);
	book_file("sub/y.mp3", false);
	scan(0);
	assert(audiobookdb_count() == 3 && !audiobookdb_is_folder_book(sub));
	assert(audiobookdb_book_for_file(part, book, sizeof(book)) && strcmp(book, part) == 0);

	book_file("sub/x.mp3", false);
	rmdir(sub);
	book_file("a.mp3", false);
	book_file("c.mp3", false);
	rmdir(root);
}

static int rows(const char *sql) {
	sqlite3_stmt *stmt = NULL;
	assert(sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW);
	int n = sqlite3_column_int(stmt, 0);
	sqlite3_finalize(stmt);
	return n;
}

// A folder of books gets another name: a book of one file, one of a folder with
// its parts, one of an album in it, and beside them a name that only begins alike.
static void check_moved(void) {
	exec("DELETE FROM AUDIOBOOK_TABLE");
	exec("INSERT INTO AUDIOBOOK_TABLE(path,name,last_played,resume_file,resume_pos) VALUES"
		 "('/s/B_%/one.m4b','One',5,'/s/B_%/one.m4b',90),('/s/B_%/two','Two',6,'/s/B_%/two/2.mp3',40),"
		 "('/s/B_%/two/\x1f' || 'Al','Three',7,'/s/B_%/two/3.mp3',30),('/s/B_%2/x.m4b','Other',8,'/s/B_%2/x.m4b',20),"
		 "('/s/Bxx/x.m4b','Else',8,'/s/Bxx/x.m4b',10),('/t/one.m4b','Stale',1,NULL,0)");
	exec("INSERT INTO AUDIOBOOK_PARTS(path,book) VALUES('/s/B_%/two/2.mp3','/s/B_%/two')");
	exec("INSERT INTO AUDIOBOOK_FINISHED(path) VALUES('/s/B_%/one.m4b'),('/s/B_%2/x.m4b')");
	exec("INSERT INTO AUDIOBOOK_BOOKMARKS(book,file) VALUES('/s/B_%/two','/s/B_%/two/2.mp3')");
	double at = 0;
	char file[512];
	// Between the rename and the writing down: the row is at the old path still.
	late_from = "/s/B_%", late_to = "/t";
	audiobookdb_save_position("/s/B_%/two", "/s/B_%/two/2.mp3", 44);
	late_from = NULL;
	assert(audiobookdb_paths_moved("/S/b_%", "/t"));
	assert(audiobookdb_get_position("/t/one.m4b", file, sizeof(file), &at) && at == 90 && !strcmp(file, "/t/one.m4b"));
	assert(audiobookdb_get_position("/t/two", file, sizeof(file), &at) && at == 44 && !strcmp(file, "/t/two/2.mp3"));
	assert(audiobookdb_get_position("/t/two/\x1f" "Al", file, sizeof(file), &at) && at == 30);
	assert(audiobookdb_get_position("/s/B_%2/x.m4b", file, sizeof(file), &at) && at == 20);
	assert(audiobookdb_get_position("/s/Bxx/x.m4b", file, sizeof(file), &at) && at == 10);
	assert(rows("SELECT COUNT(*) FROM AUDIOBOOK_TABLE") == 5); // the stale one made way
	assert(rows("SELECT COUNT(*) FROM AUDIOBOOK_PARTS WHERE path='/t/two/2.mp3' AND book='/t/two'") == 1);
	assert(rows("SELECT COUNT(*) FROM AUDIOBOOK_FINISHED WHERE path IN ('/t/one.m4b','/s/B_%2/x.m4b')") == 2);
	assert(rows("SELECT COUNT(*) FROM AUDIOBOOK_BOOKMARKS WHERE book='/t/two' AND file='/t/two/2.mp3'") == 1);
	// A place noted by whoever still has the old name.
	late_from = "/s/B_%", late_to = "/t";
	audiobookdb_save_position("/s/B_%/one.m4b", "/s/B_%/one.m4b", 95);
	late_from = NULL;
	assert(audiobookdb_get_position("/t/one.m4b", file, sizeof(file), &at) && at == 95 && !strcmp(file, "/t/one.m4b"));
}

int main(void) {
	assert(audiobookdb_open(":memory:"));
	exec("INSERT INTO AUDIOBOOK_TABLE(path,name,author,series,series_part,last_played,resume_file,resume_pos) VALUES"
		 "('/b','Second','Ann','Tales',2,5,'/b',90),('/a','First','Ann','Tales',1,0,NULL,0),('/c','Third','',NULL,NULL,0,NULL,0)");
	check(AUDIOBOOK_LIST_ALL, NULL, AUDIOBOOK_ORDER_NAME, "First|Ann|/a;Second|Ann|/b;Third||/c;");
	check(AUDIOBOOK_LIST_SERIES, "Tales", AUDIOBOOK_ORDER_SERIES, "1. First|Ann|/a;2. Second|Ann|/b;");
	check(AUDIOBOOK_LIST_CONTINUE, NULL, AUDIOBOOK_ORDER_PLAYED, "Second|Ann|/b;");
	check(AUDIOBOOK_LIST_AUTHOR, "", AUDIOBOOK_ORDER_NAME, "Third||/c;");
	check_scans();
	check_moved();
	puts("audiobookdb: ok");
	return 0;
}
