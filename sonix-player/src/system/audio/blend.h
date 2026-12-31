#ifndef BLEND_H
#define BLEND_H

#include <stdbool.h>

// ---------------------------------------------------------------------------
// One song into the next, both sounding, the way a DJ would do it.
//
// Three parts, none of which knows about files, threads or ALSA, so all of it
// can be tested on any machine:
//
//   * a blend_side_t listens to one end of a song: the last half minute of the
//     one that goes, the first of the one that comes;
//   * blend_plan() decides from both where to begin, how long to take, and
//     whether the beats can be laid on each other;
//   * a blend_t makes the sound: it reads both songs and mixes them.
//
// With beats that match, the tempo runs from the one song's to the other's over
// the length of the blend, both songs following it: each is at its own speed
// where it is heard alone. Up to BLEND_BEND apart that is done as on a
// turntable, pitch and all; up to BLEND_STRETCH the pitch is kept.
// ---------------------------------------------------------------------------

#define BLEND_SIDE_SECS 30 // how much of each end is listened to
#define BLEND_BEND 0.03
#define BLEND_STRETCH 0.08

typedef struct {
	double from; // where in the song it was listened to from, in seconds
	int hops;	 // a hundred a second
	float (*band)[3]; // the energy of each hop: bass, middle, top
	// While listening.
	int step, skip, need, have;
	float low, middle, low_k, middle_k, sum[3];
} blend_side_t;

bool blend_side_open(blend_side_t *s, double from, int rate);
void blend_side_add(blend_side_t *s, const short *frames, int count, int channels);
void blend_side_close(blend_side_t *s);

typedef struct {
	double out_at; // where in the song that goes it begins
	double in_at;  // from where in the song that comes
	double secs;   // for how long both sound
	double hold;   // for how long the one that goes stays at its level
	double rise;   // how long the one that comes takes to reach its own
	bool beats;	   // the rest only when true: beats a minute, and where in the
	double out_bpm, in_bpm; // blend the bass goes from the one to the other
	double swap_at;
	bool stretch; // too far apart to bend the pitch
} blend_plan_t;

// `out_total` and `in_total` are the lengths of the two songs. False when there
// is nothing to go on (silence, songs too short); they then follow each other as
// they are.
bool blend_plan(const blend_side_t *out, double out_total, const blend_side_t *in, double in_total,
				blend_plan_t *plan);

// The beat of what was listened to: beats a minute, and where the first bar
// begins, in seconds from `from`. False when it has none that can be trusted.
bool blend_beat(const blend_side_t *s, double *bpm, double *bar);

// Up to `frames` of a song from where it was left, stereo, 1.0 full scale.
// Returns how many; fewer at its end.
typedef int (*blend_read_t)(void *user, float *dst, int frames);

typedef struct blend blend_t;

blend_t *blend_open(const blend_plan_t *plan, int rate, blend_read_t read_out, void *out, blend_read_t read_in,
					void *in);
void blend_close(blend_t *b);

// The next `frames`, stereo, never beyond full scale. Fewer, and then 0, when
// the blend is over: the song that comes goes on from the frame it was left at.
int blend_pull(blend_t *b, float *dst, int frames);

// How many frames of the song that comes have been used up, counted from in_at.
long blend_in_frames(const blend_t *b);

// The last `frames` pulled were not heard. Both songs have to be put where it
// says, in frames from out_at and in_at.
void blend_rewind(blend_t *b, int frames, long *out_frame, long *in_frame);

// Whether two songs may go over into each other on an output of `rate`, where the
// one that comes is converted to it, to its end, if it has another. Never two
// converted songs together. A song that `runs_on` into the one after it is not
// converted, since that one could not join it without a gap; and none loses its
// treble to an old recording below CD rate.
static inline bool blend_rates_fit(int out_rate, int in_rate, int rate, bool runs_on) {
	return out_rate <= 192000 && in_rate <= 192000 &&
		   (in_rate == rate || (out_rate == rate && !runs_on && (rate >= 44100 || in_rate < rate)));
}

#endif // BLEND_H
