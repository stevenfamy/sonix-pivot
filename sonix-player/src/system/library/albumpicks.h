#ifndef ALBUMPICKS_H
#define ALBUMPICKS_H

#include <stdbool.h>

#include "src/system/library/library.h"

// Four albums at a time to go back to, out of those not played for the longest
// time or never (library_forgotten_albums()), drawn like cards: none comes again
// until all of them have been. Kept until the player is switched off.

#define ALBUMPICKS 4

typedef struct {
	library_pin_t album; // as in LIBRARY_PIN_ALBUM; no value for an empty place
	char artist[256];
} albumpick_t;

// Deals four others, or only puts something in the empty places and in those
// whose album has gone. Returns how many there are then, from the first place
// on. `all` is set when the library has no more than these. From one thread at a
// time, and not on the interface thread.
int albumpicks_deal(albumpick_t hand[ALBUMPICKS], bool others, bool *all);

#endif
