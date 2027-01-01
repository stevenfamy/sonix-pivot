#ifndef ALBUMCOVER_H
#define ALBUMCOVER_H

#include <stdbool.h>

#include "src/system/library/deezer.h"

// The cover of an album that has none, from Deezer, for all of them at once
// (fetchall.h). It is saved as cover.jpg in the folder of the songs, in each of
// them for an album over several (CD1, CD2), where every other player looks as
// well. Only in a folder that holds no song of another album, never in the root
// of the card, and never over a file that is there. Both block: not on the
// interface thread.

// Whether Deezer is worth asking about `album`, a value of the library's albums,
// credited to `artist`: one of its folders can take a cover, and no picture is
// seen in it or in its first song.
bool albumcover_missing(const char *album, const char *artist);

typedef enum {
	ALBUMCOVER_SAVED,
	ALBUMCOVER_IN_SONGS, // another of its songs carries one
	ALBUMCOVER_NOT_FOUND,
	ALBUMCOVER_NETWORK, // no answer
	ALBUMCOVER_MISSED,	// not this time: no picture came, or it could not be written
} albumcover_result_t;

// Fetches and saves one, and has the pages show it. `wait` as in deezer.h.
albumcover_result_t albumcover_download(const char *album, const char *artist, deezer_wait_t wait, void *user);

#endif
