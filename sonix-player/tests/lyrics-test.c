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
	assert(lyrics_line_at(&timed, 11000) == 0 && lyrics_line_last(&timed, 0) == 0);
	is(&timed, 0, false, ""); // before the singing: room, and no words
	is(&timed, 9999, false, "");
	is(&timed, 10000, false, "First");
	is(&timed, 12499, false, "First");
	is(&timed, 13000, false, ""); // a pause between verses
	is(&timed, 15000, false, "v1: Second");
	is(&timed, 900000, true, "Second"); // the last one stays
	lyrics_free(&timed);

	// Two languages: both lines carry the same time, and one may have no words.
	lyrics_t pair = load(argv[1], "lrc",
						 "[00:10.00]Hola\n[00:10.00]Hello\n[00:12.00]\n[00:12.00]Bye\n[00:14.00]v1:\n[00:14.00]End\n");
	assert(pair.synced && pair.count == 6);
	assert(lyrics_line_at(&pair, 9999) == -1);
	assert(lyrics_line_at(&pair, 10000) == 0 && lyrics_line_last(&pair, 0) == 1);
	assert(lyrics_line_at(&pair, 12500) == 2 && lyrics_line_last(&pair, 2) == 3);
	assert(lyrics_line_at(&pair, 900000) == 4 && lyrics_line_last(&pair, 4) == 5);
	is(&pair, 11000, false, "Hola");
	is(&pair, 12500, false, "Bye");
	is(&pair, 14000, true, "End"); // only the singer's mark is not words
	lyrics_free(&pair);

	// An offset longer than the first lines' times: they stay apart.
	lyrics_t early = load(argv[1], "lrc", "[offset:5000]\n[00:01.00]One\n[00:02.00]Two\n[00:08.00]Three\n");
	assert(early.synced && early.count == 3);
	assert(lyrics_line_at(&early, 0) == 1 && lyrics_line_last(&early, 1) == 1);
	is(&early, 0, false, "Two");
	is(&early, 3000, false, "Three");
	lyrics_free(&early);

	lyrics_t plain = load(argv[1], "txt", "First\nSecond\n");
	assert(!plain.synced && plain.count >= 2);
	is(&plain, 10000, false, NULL); // nothing says when
	lyrics_free(&plain);

	// The tracks of one sheet each have their own file.
	char third[600], fourth[600], saved[700];
	snprintf(third, sizeof third, "%s/album.cue?track=3", argv[1]);
	snprintf(fourth, sizeof fourth, "%s/album.cue?track=4", argv[1]);
	assert(lyrics_path_for(third, "lrc", saved, sizeof saved));
	assert(strcmp(strrchr(saved, '/'), "/album - 03.lrc") == 0);
	FILE *f = fopen(saved, "w");
	assert(f);
	fputs("[00:01.00]Third\n", f);
	fclose(f);
	lyrics_t track;
	assert(lyrics_beside(third, "") && !lyrics_beside(fourth, ""));
	assert(lyrics_load(third, "", &track) && track.count == 1);
	lyrics_free(&track);
	assert(!lyrics_load(fourth, "", &track));
	unlink(saved);
	assert(lyrics_path_for("/a/song.x.flac", "lrc", saved, sizeof saved) && strcmp(saved, "/a/song.x.lrc") == 0);

	lyrics_t none = {0};
	is(&none, 0, false, NULL);
	puts("lyrics ok");
	return 0;
}
