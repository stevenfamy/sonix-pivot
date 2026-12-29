// What a row of the audiobook lists carries, and that an author's books and the
// books in progress are the right ones.
#undef NDEBUG
#include <assert.h>
#include "src/system/library/audiobookdb.c"

// The scan's helpers from other files, which no list asks for.
bool has_extension(const char *n, const char *e) { return (void)n, (void)e, false; }
void file_identity_read(const char *p, file_identity_t *out) { (void)p, memset(out, 0, sizeof(*out)); }
bool file_identity_changed(const char *p, const file_identity_t *was) { return (void)p, (void)was, false; }
void thread_be_background(const char *n) { (void)n; }
bool vorbischap_present(const char *p) { return (void)p, false; }
bool id3chap_present(const char *p) { return (void)p, false; }
mp4_file_t *mp4_open(const char *p) { return (void)p, NULL; }
void mp4_close(mp4_file_t *m) { (void)m; }
int mp4_chapter_count(const mp4_file_t *m) { return (void)m, 0; }
void metadata_read(const char *p, song_metadata_t *out) { (void)p, memset(out, 0, sizeof(*out)); }
char *metadata_read_with_description(const char *p, song_metadata_t *out) { return metadata_read(p, out), NULL; }
bool playlist_is_junk_name(const char *n) { return (void)n, false; }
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

int main(void) {
	assert(audiobookdb_open(":memory:"));
	exec("INSERT INTO AUDIOBOOK_TABLE(path,name,author,series,series_part,last_played,resume_file,resume_pos) VALUES"
		 "('/b','Second','Ann','Tales',2,5,'/b',90),('/a','First','Ann','Tales',1,0,NULL,0),('/c','Third','',NULL,NULL,0,NULL,0)");
	check(AUDIOBOOK_LIST_ALL, NULL, AUDIOBOOK_ORDER_NAME, "First|Ann|/a;Second|Ann|/b;Third||/c;");
	check(AUDIOBOOK_LIST_SERIES, "Tales", AUDIOBOOK_ORDER_SERIES, "1. First|Ann|/a;2. Second|Ann|/b;");
	check(AUDIOBOOK_LIST_CONTINUE, NULL, AUDIOBOOK_ORDER_PLAYED, "Second|Ann|/b;");
	check(AUDIOBOOK_LIST_AUTHOR, "", AUDIOBOOK_ORDER_NAME, "Third||/c;");
	puts("audiobookdb: ok");
	return 0;
}
