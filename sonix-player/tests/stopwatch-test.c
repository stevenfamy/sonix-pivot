// The stopwatch's time, laps and figures.
#include <assert.h>
#include <stdio.h>

#include "src/gui/shell/stopwatchtime.c"

static const char *text(uint64_t hundredths, size_t point) {
	static char b[24];
	assert(stopwatch_text(hundredths, b, sizeof b) == point);
	return b;
}

int main(void) {
	assert(!strcmp(text(0, 5), "00:00.00"));
	assert(!strcmp(text(52127, 5), "08:41.27"));
	assert(!strcmp(text(359999, 5), "59:59.99"));
	assert(!strcmp(text(360000, 7), "1:00:00.00"));
	assert(!strcmp(text(3600000, 8), "10:00:00.00"));
	assert(!strcmp(text(36000000 + 6101, 9), "100:01:01.01"));

	stopwatch_t w = {0};
	assert(stopwatch_time(&w, 5000) == 0 && !stopwatch_lap(&w, 5000));
	stopwatch_toggle(&w, 5000);
	assert(stopwatch_time(&w, 5009) == 0 && stopwatch_time(&w, 5010) == 1);

	// Laps of 19.999 s, which one by one would all be cut to 19.99: together they
	// are the total all the same. A pause between two laps is in neither.
	uint64_t now = 5000, sum = 0;
	for (int i = 0; i < STOPWATCH_LAPS; i++) {
		if (i == 50) {
			stopwatch_toggle(&w, now);
			assert(!stopwatch_lap(&w, now + 700) && stopwatch_time(&w, now + 700) == w.totals[49]);
			now += 123456;
			stopwatch_toggle(&w, now);
		}
		now += 19999;
		assert(stopwatch_can_lap(&w) && stopwatch_lap(&w, now));
		sum += stopwatch_lap_time(&w, i);
		assert(sum == w.totals[i] && sum == stopwatch_time(&w, now));
	}
	assert(sum == 99 * 19999 / 10);
	assert(!stopwatch_can_lap(&w) && !stopwatch_lap(&w, now + 10) && w.lap_count == STOPWATCH_LAPS);

	stopwatch_reset(&w); // while it runs
	assert(!w.running && !w.lap_count && stopwatch_time(&w, now + 99999) == 0);

	puts("stopwatch ok");
	return 0;
}
