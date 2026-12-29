#ifndef THEAUDIODB_H
#define THEAUDIODB_H

#include "src/system/library/deezer.h"

// Photos of artists from TheAudioDB, a music database its users keep, which has
// several of most artists. Only the artist's name is sent. Blocks on the network:
// never on the interface thread.

// Those of `artist` into `list`, and how many; -1 when there was no answer. Only
// an artist of that very name counts, or known by it.
int audiodb_artist_pictures(const char *artist, artist_picture_t *list, int max);

#endif
