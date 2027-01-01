#ifndef ARTISTBIO_H
#define ARTISTBIO_H

#include <stdbool.h>

#include "src/system/library/deezer.h"

// A few sentences about an artist, from Wikipedia, and where they are from and
// since when, from MusicBrainz. What was found is kept on the card, in
// .local/bios. Only the artist's name goes out, and then what the services
// themselves call the artist. Blocks: never on the interface thread.
//
// MusicBrainz finds the artist by name, as strictly as deezer.h does. Where it
// knows several of that name, their albums are compared with those on the card;
// when that does not tell which of them it is, none is taken.

typedef struct {
	// Each may be empty.
	char text[4900];   // as plain text, with a line break between paragraphs
	char summary[200]; // "English rock band"
	char title[200];   // of the article
	char site[8];	   // and the language it is in: "en"
	char place[160];   // "Aberdeen, United States"
	char from[8], to[8]; // years: of a group its own, of a person those of birth and death
	bool person;
} artistbio_t;

// The language Wikipedia is asked in for the interface language `name`
// (lang_current()).
const char *artistbio_language(const char *name);

// What is kept of `artist` on the card at `root`. False for nothing. `fresh` is
// whether that will do: it is not to be asked about again yet. Nothing found is
// kept too, as an empty one.
bool artistbio_kept(const char *root, const char *artist, const char *language, artistbio_t *out, bool *fresh);

// Asks, and keeps the answer. `albums` are the titles there are on the card.
// DEEZER_NOT_FOUND for an artist who is unknown, or one of several;
// DEEZER_NETWORK for no answer, and then nothing is kept. `wait` as for Deezer.
deezer_result_t artistbio_ask(const char *root, const char *artist, const char *language, char *const *albums,
							  int album_count, artistbio_t *out, deezer_wait_t wait, void *user);

#endif
