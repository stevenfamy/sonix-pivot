// What is written down about the battery, and how long it says it lasts.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef CLOCK_BOOTTIME
#define CLOCK_BOOTTIME CLOCK_MONOTONIC // macOS, where nothing here asks for it
#endif
static int writes;
#define rename(a, b) (writes++, rename(a, b))
#include "src/system/device/batterylog.c"

static char config[512];
const char *config_path(void) { return config; }
bool clock_is_set(void) { return true; }

static int64_t boot, awake;
static long long wall = 1800000000;
static bool playing, screen, cable;

// `seconds` of polling at `percent`.
static void polls(int seconds, int percent) {
	for (int i = 0; i < seconds; i++) {
		boot += 1000;
		awake += 1000;
		wall += wall ? 1 : 0;
		batterylog_step(percent, cable, playing, screen, boot, awake, wall);
	}
}

static void standby(int seconds) {
	boot += seconds * 1000LL;
	wall += seconds;
}

// Switched off for `seconds` and on again.
static void restart(int seconds) {
	boot = awake = 20000;
	wall += wall ? seconds : 0;
	batterylog_open();
}

static battery_record_t now;
static int records_now(void) {
	int n;
	batterylog_get(&n, &now);
	return n;
}
static long left(int percent) {
	return batterylog_seconds_left(records, count, percent);
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(config, sizeof(config), "%s/device_config.ini", argv[1]);

	// On the cable from the start: charging is written down a percent at a time,
	// what the gauge takes back is not, and nothing is said of what is left.
	batterylog_open();
	assert(!batterylog_get(&(int){0}, &now));
	polls(5, -1); // no gauge yet
	assert(records_now() == 0);
	cable = true;
	polls(60, 97);
	polls(60, 98);
	polls(60, 97);
	polls(60, 98);
	assert(records_now() == 2 && writes == 2 && left(98) == -1);

	// A knock on the plug is no charge; a cable out is the start.
	cable = false;
	polls(3, 98);
	cable = true;
	polls(20, 98);
	assert(records_now() == 2);
	cable = false;
	screen = true;
	polls(5, 98);
	assert(records_now() == 2);
	polls(2, 98);
	assert(records_now() == 1 && (records[0].flags == BATTERYLOG_SEEN) && now.at <= 2);

	// 20 minutes with sound for each percent, a dip and a step back in between.
	playing = true;
	int before = writes;
	for (int p = 98; p > 90; p--) {
		polls(600, p);
		screen = false;
		polls(3, p - 5); // not for long enough
		polls(300, p);
		polls(297, p + 1);
		assert(p <= 95 || left(p) == -1); // 4 % first
	}
	assert(records_now() == 8 && writes - before == 7 && records[7].percent == 91);
	long l = left(91);
	assert(labs(l - 90 * 1200) < 90 * 30);
	assert(now.playing > 9500 && now.screen > 590 && now.screen < 620 && now.standby == 0);

	// In and out again within the minute, and no charge.
	cable = true;
	polls(20, 91);
	assert(records_now() == 9 && left(91) == -1);
	cable = false;
	polls(20, 91);
	assert(records_now() == 8 && labs(left(91) - l) < 60);

	// A night suspended costs 2 % and has no part in the estimate. The poll after
	// it comes with the screen lit already, which the night is not counted as.
	polls(1200, 90);
	playing = false;
	polls(60, 90);
	uint32_t lit = now.screen;
	for (int p = 89; p >= 88; p--) {
		standby(4 * 3600);
		screen = true;
		polls(40, p);
		screen = false;
	}
	records_now();
	assert(now.standby == 8 * 3600 && now.screen - lit < 90);
	l = left(88);
	assert(labs(l - 87 * 1200) < 87 * 60);

	// Switched off for a day and on again: the log goes on, with the day in it
	// but not as use. Nothing is written for the start itself.
	before = writes;
	uint32_t at = now.at, on = now.on;
	restart(86400);
	polls(30, 88);
	records_now();
	assert(writes == before && now.at - at > 86000 && now.at - at < 86500 && now.on - on < 60);
	playing = true;
	polls(30, 87);
	assert(records[count - 1].flags == BATTERYLOG_START && labs(left(87) - 86 * 1200) < 86 * 60);

	// A little standby between two records is left out of them.
	for (int p = 86; p >= 84; p--) {
		polls(1170, p + 1);
		standby(1000);
		polls(30, p);
	}
	assert(labs(left(84) - 83 * 1200) < 83 * 60);

	// The clock lost: the time off is not known, and that stays so.
	wall = 0;
	restart(0);
	polls(30, 83);
	records_now();
	assert((now.flags & BATTERYLOG_UNSURE) && (records[count - 1].flags & BATTERYLOG_UNSURE));
	wall = 1700000000; // and back in the past
	restart(0);
	polls(30, 83);
	records_now();
	assert(now.flags & BATTERYLOG_UNSURE);

	// A jump of the gauge is not use; a real step back is taken, once.
	polls(1200, 82);
	l = left(82);
	polls(700, 76);
	assert(labs(left(76) - l * 75 / 81) < 600);
	before = writes;
	for (int i = 0; i < 40; i++) {
		polls(30, 81);
		polls(30, 76);
	}
	assert(writes - before <= 8);

	// Charged while it was off: it all begins again, and it is not known when.
	restart(3600);
	polls(30, 95);
	assert(records_now() == 1 && records[0].flags == 0 && records[0].percent == 95);

	// On the cable when switched on: the time on battery is kept, ended there.
	polls(700, 94);
	cable = true;
	restart(60);
	polls(30, 94);
	assert(records_now() == 3 && (records[2].flags & BATTERYLOG_CABLE) && records[2].at > 750);
	// And off it again when switched on next.
	cable = false;
	restart(7200);
	polls(30, 99);
	assert(records_now() == 1 && records[0].flags == 0);

	// A gauge gone mad fills the log and no more.
	for (int i = 0; i < 700; i++) {
		polls(610, i % 2 ? 40 : 60);
	}
	assert(count <= BATTERYLOG_MAX && records[0].percent == 99 && records[0].at == 0);

	// A file cut short, or another's: what is whole in it, or nothing.
	FILE *f = fopen(path, "w");
	fprintf(f, FIRST_LINE "\n0 0 0 0 0 0 80 4\n600 600 0 600 0 0 79 0\n1200 12");
	fclose(f);
	batterylog_open();
	assert(count == 2 && records[1].percent == 79);
	f = fopen(path, "w");
	fprintf(f, "sonix battery 2\n0 0 0 0 0 0 80 4\n");
	fclose(f);
	batterylog_open();
	assert(count == 0);
	polls(1, 50);
	assert(records_now() == 1);

	// One percent left is as good as none.
	battery_record_t r[12] = {{0}};
	for (int i = 0; i < 12; i++) {
		r[i] = (battery_record_t){.at = i * 900u, .on = i * 900u, .percent = 12 - i};
	}
	assert(batterylog_seconds_left(r, 12, 1) == 0 && batterylog_seconds_left(r, 11, 2) == 900);
	assert(batterylog_seconds_left(r, 1, 12) == -1 && batterylog_seconds_left(r, 0, 12) == -1);
	return 0;
}
