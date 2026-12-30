// How loud a buffer is at the ends of a track.
#include <assert.h>
#include <stdio.h>

#include "src/system/audio/fade.h"

int main(void) {
	// A track of 100 s, a fade of 4 s, nothing beside it: both ends.
	assert(fade_gain_q10(0, 100, 4, false, false) == 0);
	assert(fade_gain_q10(2, 100, 4, false, false) == 512);
	assert(fade_gain_q10(50, 100, 4, false, false) == 1024);
	assert(fade_gain_q10(98, 100, 4, false, false) == 512);
	assert(fade_gain_q10(101, 100, 4, false, false) == 0);
	assert(fade_gain_q10(7, 8, 4, false, false) == 1024); // too short for a way out

	// It carries on from the track before: only the end is left.
	assert(fade_gain_q10(0, 100, 4, true, false) == 1024);
	assert(fade_gain_q10(98, 100, 4, true, false) == 512);

	// The next one carries on from it: only the start.
	assert(fade_gain_q10(2, 100, 4, false, true) == 512);
	assert(fade_gain_q10(100, 100, 4, false, true) == 1024);

	// In the middle of the record.
	assert(fade_gain_q10(0, 100, 4, true, true) == 1024);
	assert(fade_gain_q10(100, 100, 4, true, true) == 1024);

	puts("fade ok");
	return 0;
}
