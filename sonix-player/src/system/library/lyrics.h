#ifndef LYRICS_H
#define LYRICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The words of a track, for the player's lyrics view.
//
// Looked for in this order, the first found wins:
//
//   1. "<file name>.lrc" beside the track, then "<title>.lrc";
//   2. the lyrics the file carries (metadata_read_lyrics());
//   3. "<file name>.txt", then "<title>.txt".
//
// The text may be LRC, with [mm:ss.xx] stamps and an [offset:] tag, in which
// case the lines are timed and sorted by time; otherwise every line is kept as
// it is, untimed. A file on the card may be UTF-8 (with or without a BOM),
// UTF-16 with a BOM, or Latin-1.

typedef struct {
	int32_t ms;		  // when the line is sung, below zero when [offset:] puts it before
					  // the start; -1 when the lyrics are not timed
	const char *text; // may be empty: a pause between verses
} lyrics_line_t;

typedef struct {
	lyrics_line_t *lines;
	int count;
	bool synced;
	char *arena; // the text every line points into
} lyrics_t;

// Reads the lyrics of `path`. `title` is the track's title, for the files
// named after it; NULL or empty to look only by file name. False, with `out`
// empty, when there are none. Reads the card: not on the interface thread.
bool lyrics_load(const char *path, const char *title, lyrics_t *out);

// Whether there is a file with them beside the track, 1 or 3 above, without
// reading it.
bool lyrics_beside(const char *path, const char *title);

// "<dir>/<file name without its extension>.<ext>", the first of those files. The
// tracks of a CUE sheet are one file, so theirs carry the track: "album - 03.lrc".
bool lyrics_path_for(const char *path, const char *ext, char *out, size_t size);

void lyrics_free(lyrics_t *lyrics);

// The line being sung at `ms` into the track: the last one whose time has
// come. -1 before the first line, and for untimed lyrics. Lyrics in two
// languages give both lines the same time: this is the first of them, and
// lyrics_line_last() the last.
int lyrics_line_at(const lyrics_t *lyrics, int32_t ms);
int lyrics_line_last(const lyrics_t *lyrics, int line);

// Its words, the first of its lines that has any: "" before the first line and in a pause between verses, NULL for
// lyrics that are not timed. `strip_prefix` takes the singer's "v1:" off.
const char *lyrics_text_at(const lyrics_t *lyrics, int32_t ms, bool strip_prefix);
const char *lyrics_words(const char *text, bool strip_prefix);

#endif /* LYRICS_H */
