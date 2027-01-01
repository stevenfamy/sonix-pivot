#ifndef DEEZER_H
#define DEEZER_H

#include <stdbool.h>
#include <stddef.h>

#include "src/system/core/json.h"

// Photos of artists from Deezer's public search, which needs no account. Only
// the artist's name is sent. Blocks on the network: never on the interface
// thread.
//
// Deezer files many Japanese, Chinese and Korean artists under a Latin name, so
// for one in another script MusicBrainz, a free encyclopedia of music, is asked
// what else the artist is called.

typedef enum {
	DEEZER_OK,
	DEEZER_NOT_FOUND, // an answer: no such artist, or one with no photo
	DEEZER_NETWORK,	  // no answer: worth asking again another time
	DEEZER_ASK_AGAIN, // the same, but only MusicBrainz failed: Deezer answers
} deezer_result_t;

// The address of a square photo of `artist`, 1000 pixels a side; empty unless
// DEEZER_OK. Only an artist of that very name counts, or of another that
// MusicBrainz has for them, as deezer_name_key() reads it: the search also
// answers with whoever sounds alike.
//
// MusicBrainz is often too busy to answer. `wait` is called before each new try:
// it takes its few seconds and returns true, or false to give up, as it does
// when NULL.
typedef bool (*deezer_wait_t)(void *user);
deezer_result_t deezer_artist_picture(const char *artist, char *url, size_t size, deezer_wait_t wait, void *user);

// One of the photos an artist could have: where it is, where a small one of it
// is, and the name it was found under.
typedef struct {
	char url[256], preview[256], name[128];
} artist_picture_t;

// The photos of all the artists called that, best known first, into `list`;
// `count` is how many. More than one means namesakes: Deezer has a single photo
// of each artist.
deezer_result_t deezer_artist_pictures(const char *artist, artist_picture_t *list, int max, int *count, deezer_wait_t wait,
									   void *user);

// The address of the front cover of `album` by `artist`, a square JPEG of 1000
// pixels a side; empty unless DEEZER_OK. Both must be the same by
// deezer_name_key(), but for words about the edition or the disc in the title,
// "(Deluxe Edition)", "[2011 Remaster]" or "CD 2", which either side may lack.
// `songs` is how many the album has, which tells its editions apart. Where that
// does not settle it -- three albums called like their band, a "Greatest Hits"
// of 1981 and one of 2009 -- there is no answer rather than a guess. An `artist`
// of NULL is a record by several: only one with as many songs will do.
// Otherwise as deezer_artist_picture(); only the two names are sent.
deezer_result_t deezer_album_cover(const char *artist, const char *album, int songs, char *url, size_t size,
								   deezer_wait_t wait, void *user);

// A name down to what tells it from another: no case, accents, spaces, signs or
// leading "the". Two spellings of one artist come out the same.
void deezer_name_key(const char *name, char *out, size_t size);

// ---------------------------------------------------------------------------
// MusicBrainz, for artistbio.c as well
// ---------------------------------------------------------------------------

// What it answers to a question, or to the one for artists called `name`, no more
// than `count`. To be freed; NULL for no answer. No more than one question a
// second goes out, whoever asks.
char *musicbrainz_ask(const char *address, size_t limit, deezer_wait_t wait, void *user);
char *musicbrainz_find(const char *name, int count, deezer_wait_t wait, void *user);

// Whether it has `key`, from deezer_name_key(), among the names of one of the
// artists in its answer.
bool musicbrainz_goes_by(const json_doc_t *doc, int artist, const char *key);

#endif
