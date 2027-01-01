#ifndef BATTERYLOG_H
#define BATTERYLOG_H

#include <stdbool.h>
#include <stdint.h>

// What the battery has done since the last charge, for the battery page.
//
// Fed by the poll that reads the battery anyway. One record is written when the
// level has gone a percent further, or the cable went in or out: a small file
// beside the settings, replaced whole. Taking the cable out begins a new one, so
// it holds one time on battery and the charge after it.
//
// Lengths of time are counted on CLOCK_BOOTTIME, which runs on in standby and
// which nobody sets. The wall clock is asked for one thing only: how long the
// player was switched off in between.

#define BATTERYLOG_MAX 256

enum {
	BATTERYLOG_CABLE = 1,	// the cable was in
	BATTERYLOG_START = 2,	// the first since the player was switched on
	BATTERYLOG_SEEN = 4,	// of the first record: the cable was seen coming out
	BATTERYLOG_UNSURE = 8,	// how long it was switched off is not known: `at` is too little
};

// Seconds since the first record, all of them.
typedef struct {
	uint32_t at;	  // all told
	uint32_t on;	  // of it, switched on
	uint32_t standby; // of that, suspended
	uint32_t playing; // and awake with sound
	uint32_t screen;  // and with the screen lit
	long long wall;	  // the time of day, 0 while the clock is not set
	int percent;
	int flags;
} battery_record_t;

// Reads back what the last run left. Once, after config_init().
void batterylog_open(void);

// The state of the moment, from the interface's poll. `percent` below zero when
// the gauge says nothing.
void batterylog_note(int percent, bool cable, bool playing, bool screen);

// The same with the clocks given, in milliseconds (the wall clock in seconds, 0
// for not set): what batterylog_note() calls.
void batterylog_step(int percent, bool cable, bool playing, bool screen, int64_t boot_ms, int64_t awake_ms,
					 long long wall);

// The records, and the moment itself as one more in `now`. NULL before the first.
const battery_record_t *batterylog_get(int *count, battery_record_t *now);

// How much longer it lasts in use as it has been used lately, in seconds, with
// `percent` in it. -1 on the cable, and until 4 % have gone since it came out.
// Standby is left out of it: a night in a drawer says nothing about listening.
long batterylog_seconds_left(const battery_record_t *records, int count, int percent);

#endif // BATTERYLOG_H
