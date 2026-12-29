// Which words of a song show at a moment of it.
#include <assert.h>
#include <unistd.h>

#include "src/system/library/lyrics.c"

char *metadata_read_lyrics(const char *path) { (void)path; return NULL; }

static void is(const lyrics_t *lyrics, int32_t ms, bool strip, const char *want) {
	const char *got = lyrics_text_at(lyrics, ms, strip);
	if (!got || !want ? got != want : strcmp(got, want) != 0) {
		fprintf(stderr, "at %d ms: got %s, want %s\n", (int)ms, got ? got : "nothing", want ? want : "nothing");
		abort();
	}
}

static lyrics_t load(const char *dir, const char *ext, const char *text) {
	char path[512];
	snprintf(path, sizeof path, "%s/song.%s", dir, ext);
	FILE *f = fopen(path, "w");
	assert(f);
	fputs(text, f);
	fclose(f);
	snprintf(path, sizeof path, "%s/song.flac", dir);
	lyrics_t lyrics;
	lyrics_load(path, "", &lyrics);
	snprintf(path, sizeof path, "%s/song.%s", dir, ext);
	unlink(path);
	return lyrics;
}

int main(int argc, char **argv) {
	assert(argc == 2);
	lyrics_t timed = load(argv[1], "lrc", "[00:10.00]First\n[00:12.50]\n[00:15.00]v1: Second\n");
	assert(timed.synced && timed.count == 3);
	is(&timed, 0, false, ""); // before the singing: room, and no words
	is(&timed, 9999, false, "");
	is(&timed, 10000, false, "First");
	is(&timed, 12499, false, "First");
	is(&timed, 13000, false, ""); // a pause between verses
	is(&timed, 15000, false, "v1: Second");
	is(&timed, 900000, true, "Second"); // the last one stays
	lyrics_free(&timed);

	lyrics_t plain = load(argv[1], "txt", "First\nSecond\n");
	assert(!plain.synced && plain.count >= 2);
	is(&plain, 10000, false, NULL); // nothing says when
	lyrics_free(&plain);

	lyrics_t none = {0};
	is(&none, 0, false, NULL);
	puts("lyrics ok");
	return 0;
}
