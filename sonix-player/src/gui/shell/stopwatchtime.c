#include "stopwatchtime.h"

#include <stdio.h>
#include <string.h>

uint64_t stopwatch_time(const stopwatch_t *watch, uint64_t now) {
	return (watch->accumulated_ms + (watch->running ? now - watch->started_at : 0)) / 10;
}

void stopwatch_toggle(stopwatch_t *watch, uint64_t now) {
	if (watch->running) {
		watch->accumulated_ms += now - watch->started_at;
	} else {
		watch->started_at = now;
	}
	watch->running = !watch->running;
}

void stopwatch_reset(stopwatch_t *watch) { memset(watch, 0, sizeof(*watch)); }

bool stopwatch_can_lap(const stopwatch_t *watch) { return watch->running && watch->lap_count < STOPWATCH_LAPS; }

bool stopwatch_lap(stopwatch_t *watch, uint64_t now) {
	if (!stopwatch_can_lap(watch)) return false;
	watch->totals[watch->lap_count++] = stopwatch_time(watch, now);
	return true;
}

uint64_t stopwatch_lap_time(const stopwatch_t *watch, int lap) {
	return watch->totals[lap] - (lap ? watch->totals[lap - 1] : 0);
}

size_t stopwatch_text(uint64_t hundredths, char *out, size_t size) {
	unsigned long long seconds = hundredths / 100, hours = seconds / 3600;
	unsigned minute = seconds / 60 % 60, second = seconds % 60, fraction = hundredths % 100;
	if (hours) {
		snprintf(out, size, "%llu:%02u:%02u.%02u", hours, minute, second, fraction);
	} else {
		snprintf(out, size, "%02u:%02u.%02u", minute, second, fraction);
	}
	return strcspn(out, ".");
}
