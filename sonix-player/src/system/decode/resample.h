#ifndef RESAMPLE_H
#define RESAMPLE_H

#include <stdint.h>

// A stereo stream at another sample rate. What can be heard, up to 20 kHz, comes
// out as it went in; what the lower of the two rates cannot carry is taken out,
// some 90 dB down. For a song that goes on at the rate of the one before it, see
// crossover.h.

typedef struct resampler resampler_t;

// Up to `frames` of the stream, 32 bits. Returns how many; 0 at its end.
typedef uint64_t (*resample_source_t)(void *user, uint64_t frames, int32_t *dst);

// NULL for two rates too odd for each other, or no memory.
resampler_t *resample_open(int from, int to, resample_source_t source, void *user);
void resample_close(resampler_t *r);

// Up to `frames` at the new rate; fewer, and then 0, at the end.
uint64_t resample_read(resampler_t *r, uint64_t frames, int32_t *dst);

// Goes on from this frame of the new rate. The source has to be put to the frame
// returned.
uint64_t resample_seek(resampler_t *r, uint64_t frame);

// So many frames of the old rate, in frames of the new.
uint64_t resample_length(const resampler_t *r, uint64_t frames);

#endif // RESAMPLE_H
