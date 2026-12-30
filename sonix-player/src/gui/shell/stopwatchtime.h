#ifndef GUI_STOPWATCHTIME_H
#define GUI_STOPWATCHTIME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// What the stopwatch counts and how it is written. No LVGL here, so it can be
// tested on its own (tools/test-stopwatch.sh). `now` is a clock in
// milliseconds that only goes forward.

#define STOPWATCH_LAPS 99

typedef struct {
	uint64_t started_at, accumulated_ms;
	bool running;
	// The time shown at the end of each lap, in hundredths. A lap is the
	// difference of two of these, so that the laps on the page add up to the
	// total beside them; rounded one by one they would not.
	uint64_t totals[STOPWATCH_LAPS];
	int lap_count;
} stopwatch_t;

// The time as it is shown, in hundredths, the rest cut off.
uint64_t stopwatch_time(const stopwatch_t *watch, uint64_t now);

void stopwatch_toggle(stopwatch_t *watch, uint64_t now);
void stopwatch_reset(stopwatch_t *watch);

// False when it is not running or has all the laps it can hold.
bool stopwatch_can_lap(const stopwatch_t *watch);
bool stopwatch_lap(stopwatch_t *watch, uint64_t now);

// The length of a lap, the first being 0.
uint64_t stopwatch_lap_time(const stopwatch_t *watch, int lap);

// "08:41.27", past one hour "1:07:42.18". Returns how much of it comes before
// the point.
size_t stopwatch_text(uint64_t hundredths, char *out, size_t size);

#endif
