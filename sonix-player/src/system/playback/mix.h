#ifndef MIX_H
#define MIX_H

#include "src/system/library/library.h"

#include <stdbool.h>

// "Start a mix": a queue that begins with one song and goes on for as long as it
// is listened to, with songs that go with the song, album or artist it was
// started from. Which queue is one is the queue's to say (playlist_mix()), so it
// ends with the queue. All of this is the interface thread's; only the library
// is read on another.

// `value` is a path for LIBRARY_FILTER_NONE, else what the filter takes; an
// album or artist begins with a song of its own. `name` is what the queue page
// calls it. `playing` when it is the song that plays, which then plays on.
// False, and nothing has changed, when there is nothing to begin with.
bool mix_start(library_filter_t filter, const char *value, const char *name, bool playing);

// Keeps songs ahead of the one that plays. From the player's poll. True when
// some have just come. With "similar songs" for the end of the queue
// (playlist_queue_end()), any queue becomes a mix while its last song is
// `playing`, from that song, once there are songs for it.
bool mix_poll(bool playing);

// At the end of the queue already: waits for the songs instead.
void mix_fill_now(void);

#endif // MIX_H
