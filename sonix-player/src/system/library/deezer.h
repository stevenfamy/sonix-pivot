#ifndef DEEZER_H
#define DEEZER_H

#include <stdbool.h>
#include <stddef.h>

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

// A name down to what tells it from another: no case, accents, spaces, signs or
// leading "the". Two spellings of one artist come out the same.
void deezer_name_key(const char *name, char *out, size_t size);

#endif
