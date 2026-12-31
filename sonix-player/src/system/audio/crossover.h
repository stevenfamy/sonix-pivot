#ifndef CROSSOVER_H
#define CROSSOVER_H

#include "src/system/audio/replaygain.h"
#include "src/system/decode/decode.h"

#include <stdbool.h>
#include <stdint.h>

// ---------------------------------------------------------------------------
// "DJ blend": blend.h with real songs.
//
// While a song plays, a thread below the interface listens to its end and to
// the start of the next and plans how the one goes over into the other, and
// opens the second song where it comes in. When playback gets there it reads
// both through the blend. Halfway the first song is over as far as the player is concerned: the
// queue moves on, and the next song carries on with the crossover it is handed,
// on the output that stayed open (gapless, in audio.c).
//
// That output has the first song's sample rate, and it stays that way: a song of
// another rate is converted to it, to its end. Not two in a row, or an album in
// high resolution would never be heard as it is: a converted song only goes over
// into one of the output's own rate, and fades otherwise.
// ---------------------------------------------------------------------------

// Plans the way from `out` to `in`, or forgets the plan with NULL and closes its
// files (any thread may, the rest is the interface's). Returns at once; asked
// again for the same two it does nothing. `runs_on`: the song after `in` follows
// it on the same record. `gain` is the ReplayGain `in` will be played with
// (replaygain_mode_now()).
void crossover_want(const char *out, const char *in, bool runs_on, replaygain_mode_t gain);

// The rest is the playback thread's.

// The frame of `path` where a planned crossover begins, or -1. Only to a song
// that can sound together with this one, on an output of `bits`. Planning waits
// for the first time this is asked, which tells the rate of the output.
int64_t crossover_due(const char *path, int rate, int bits);

typedef struct crossover crossover_t;

// Begins it, with `out` standing at that frame. NULL if the plan has gone
// meanwhile.
crossover_t *crossover_begin(const char *path, decoder_t *out, int out_gain_q15);

// Both songs, stereo, with their ReplayGain applied; 16 or 32 bits. 0 when the
// first has gone: the second is then read as any other.
uint64_t crossover_read(crossover_t *c, void *dst, uint64_t frames, int bits);

bool crossover_halfway(const crossover_t *c);

// The song that comes, and the frame of it that is next.
const char *crossover_next(const crossover_t *c);
decoder_t *crossover_decoder(crossover_t *c);
int64_t crossover_position(const crossover_t *c);
double crossover_seconds(const crossover_t *c); // the same, in seconds

// The last frames read were never heard. False when that is before it began.
bool crossover_rewind(crossover_t *c, int64_t frames);

// Closes it and both songs, except for `keep`.
void crossover_close(crossover_t *c, const decoder_t *keep);

#endif // CROSSOVER_H
