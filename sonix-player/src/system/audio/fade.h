#ifndef FADE_H
#define FADE_H

#include <stdbool.h>

// The gains of the fades, in Q10 (1024 = unity), worked out once per buffer.
// Kept apart from audio.c so they can be tested without a device.

// 0..1024 for a position in the track. Unity everywhere but the two ends, and
// there too where the track carries on from the one before (`join_in`) or into
// the next (`join_out`): a dip would cut a record that runs through.
static inline int fade_gain_q10(double pos_secs, double total_secs, int fade_secs, bool join_in, bool join_out) {
	double span = (double)fade_secs;
	int gain = 1024;

	if (!join_in && pos_secs < span) {
		int in_gain = (int)((pos_secs / span) * 1024.0);
		gain = in_gain < gain ? in_gain : gain;
	}
	if (!join_out && total_secs > span * 2 && pos_secs > total_secs - span) {
		double left = total_secs - pos_secs;
		int out_gain = left > 0 ? (int)((left / span) * 1024.0) : 0;
		gain = out_gain < gain ? out_gain : gain;
	}

	return gain < 0 ? 0 : gain;
}

#define SILENCE_RAMP_MS 20000

// 0..1024 at `now_ms`, for a sound that has to be gone by `at_ms` (both on the
// same clock, an `at_ms` of 0 for never) and stays gone after it.
static inline int silence_gain_q10(long long at_ms, long long now_ms) {
	long long left = at_ms - now_ms;
	if (at_ms == 0 || left >= SILENCE_RAMP_MS) {
		return 1024;
	}
	return left > 0 ? (int)(left * 1024 / SILENCE_RAMP_MS) : 0;
}

#endif /* FADE_H */
