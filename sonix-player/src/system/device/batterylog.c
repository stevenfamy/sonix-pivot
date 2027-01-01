#include "batterylog.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "src/system/core/config.h"
#include "src/system/core/utils.h"
#include "src/system/device/clock.h"

#define FIRST_LINE "sonix battery 1"

// A level counts once it has stood this long: the gauge dips under a load, and
// its first reading after a start or a wake can be an old one.
#define STEADY_MS 10000
// The same for the cable, which reads wrong for a few seconds as the panel
// lights up (topbar.c).
#define CABLE_STEADY_MS 5000
// In and out again within this is a knock on the plug, or such a reading, and
// not a charge: the time on battery goes on.
#define NO_CHARGE_SECONDS 60
// The gauge also goes back a little, which is no news. By this much it is, and
// then not more often than every so many seconds.
#define BACK_PERCENT 3
#define BACK_SECONDS 600
// More than this by the time it is switched on: it was charged while off.
#define CHARGED_PERCENT 10
// Switched off for longer than this is a clock that was wrong.
#define OFF_MAX_SECONDS (60LL * 24 * 3600)

// The estimate: after how much, out of how much, and what is no use but the
// gauge putting itself right.
#define LEFT_AFTER_PERCENT 4
#define LEFT_FROM_PERCENT 20
#define LEFT_JUMP_PERCENT 3
#define EMPTY_PERCENT 1 // where the player switches itself off (lowbattery.c)

static battery_record_t records[BATTERYLOG_MAX];
static int count;

// The moment, in milliseconds where the records have seconds.
static struct {
	int64_t at, on, standby, playing, screen;
	int flags; // for the next record
} live;
static bool running; // the first reading of this run has been placed
static int64_t last_boot, last_awake;
static bool was_playing, was_screen;
static int steady_percent, now_percent;
static int64_t steady_since;
static bool steady_cable;
static int64_t cable_since;

static char path[512], temp[520];

// ---------------------------------------------------------------------------
// the file: a line for each record
// ---------------------------------------------------------------------------

static void save(void) {
	FILE *f = file_create_new(temp);
	if (f) {
		fprintf(f, FIRST_LINE "\n");
		for (int i = 0; i < count; i++) {
			const battery_record_t *r = &records[i];
			fprintf(f, "%u %u %u %u %u %lld %d %d\n", r->at, r->on, r->standby, r->playing, r->screen, r->wall,
					r->percent, r->flags);
		}
	}
	if (!f || !file_put_in_place(f, temp, path)) {
		fprintf(stderr, "battery: cannot write %s: %s\n", path, strerror(errno));
	}
}

void batterylog_open(void) {
	const char *config = config_path();
	const char *slash = config ? strrchr(config, '/') : NULL;
	snprintf(path, sizeof(path), "%.*sbattery.log", slash ? (int)(slash - config) + 1 : 0, slash ? config : "");
	snprintf(temp, sizeof(temp), "%s.new", path);
	count = 0;
	running = false;

	FILE *f = fopen(path, "r");
	if (!f) {
		return;
	}
	char line[160];
	bool ours = fgets(line, sizeof(line), f) && strcmp(line, FIRST_LINE "\n") == 0;
	while (ours && count < BATTERYLOG_MAX && fgets(line, sizeof(line), f)) {
		battery_record_t r;
		if (sscanf(line, "%u %u %u %u %u %lld %d %d", &r.at, &r.on, &r.standby, &r.playing, &r.screen, &r.wall,
				   &r.percent, &r.flags) != 8 ||
			r.percent < 0 || r.percent > 100 || r.on > r.at || r.standby > r.on ||
			(count > 0 && (r.at < records[count - 1].at || r.on < records[count - 1].on ||
						   r.standby < records[count - 1].standby))) {
			break; // what came before it is still good
		}
		records[count++] = r;
	}
	fclose(f);
}

// ---------------------------------------------------------------------------
// writing down
// ---------------------------------------------------------------------------

static battery_record_t moment(int percent, bool cable, long long wall) {
	return (battery_record_t){
		.at = (uint32_t)(live.at / 1000),
		.on = (uint32_t)(live.on / 1000),
		.standby = (uint32_t)(live.standby / 1000),
		.playing = (uint32_t)(live.playing / 1000),
		.screen = (uint32_t)(live.screen / 1000),
		.wall = wall,
		.percent = percent,
		.flags = live.flags | (cable ? BATTERYLOG_CABLE : 0),
	};
}

static void add(int percent, bool cable, long long wall) {
	if (count == BATTERYLOG_MAX) {
		// Only a gauge that goes to and fro gets here. The first is where it
		// all counts from.
		int drop = BATTERYLOG_MAX / 4;
		memmove(&records[1], &records[1 + drop], (size_t)(count - 1 - drop) * sizeof(records[0]));
		count -= drop;
	}
	records[count++] = moment(percent, cable, wall);
	live.flags &= BATTERYLOG_UNSURE; // which goes for all that follows
	save();
}

static void begin(int percent, bool cable, bool seen, long long wall) {
	memset(&live, 0, sizeof(live));
	live.flags = seen ? BATTERYLOG_SEEN : 0;
	count = 0;
	add(percent, cable, wall);
}

static bool is_news(int percent, bool cable) {
	const battery_record_t *last = &records[count - 1];
	int further = cable ? percent - last->percent : last->percent - percent;
	return further > 0 || (further <= -BACK_PERCENT && live.at / 1000 - last->at >= BACK_SECONDS);
}

// The first reading since the player was switched on, put after what the last
// run left, or in its place.
static void place_first(int percent, bool cable, long long wall) {
	const battery_record_t *last = count > 0 ? &records[count - 1] : NULL;
	if (!last || (!cable && ((last->flags & BATTERYLOG_CABLE) || percent >= last->percent + CHARGED_PERCENT))) {
		begin(percent, cable, false, wall);
		return;
	}
	live.at = last->at * 1000LL;
	live.on = last->on * 1000LL;
	live.standby = last->standby * 1000LL;
	live.playing = last->playing * 1000LL;
	live.screen = last->screen * 1000LL;
	live.flags = BATTERYLOG_START | (last->flags & BATTERYLOG_UNSURE);
	long long off = wall - last->wall;
	if (wall > 0 && last->wall > 0 && off >= 0 && off <= OFF_MAX_SECONDS) {
		live.at += off * 1000;
	} else {
		live.flags |= BATTERYLOG_UNSURE;
	}
	if (cable != !!(last->flags & BATTERYLOG_CABLE)) {
		add(percent, cable, wall);
	}
}

void batterylog_step(int percent, bool cable, bool playing, bool screen, int64_t boot_ms, int64_t awake_ms,
					 long long wall) {
	if (!running) {
		if (percent < 0) {
			return;
		}
		running = true;
		place_first(percent, cable, wall);
		steady_cable = cable;
		cable_since = boot_ms;
		steady_percent = percent;
		steady_since = boot_ms;
	} else {
		// What was going on since the last poll is what that one saw, but for the
		// time suspended: the poll after a wake comes with the screen lit.
		int64_t passed = boot_ms - last_boot, awake = awake_ms - last_awake;
		if (passed < 0) {
			passed = 0;
		}
		if (awake < 0 || awake > passed || passed - awake < 500) {
			awake = passed;
		}
		live.at += passed;
		live.on += passed;
		live.standby += passed - awake;
		live.playing += was_playing ? awake : 0;
		live.screen += was_screen ? awake : 0;
	}
	last_boot = boot_ms;
	last_awake = awake_ms;
	was_playing = playing;
	was_screen = screen;

	if (percent < 0) {
		return;
	}
	now_percent = percent;
	if (percent != steady_percent) {
		steady_percent = percent;
		steady_since = boot_ms;
	}
	if (cable != steady_cable) {
		steady_cable = cable;
		cable_since = boot_ms;
	}
	bool noted_cable = records[count - 1].flags & BATTERYLOG_CABLE;
	if (cable != noted_cable) {
		if (boot_ms - cable_since < CABLE_STEADY_MS) {
			return;
		}
		if (cable) {
			add(percent, true, wall);
		} else if (count > 1 && !(records[count - 2].flags & BATTERYLOG_CABLE) &&
				   live.at / 1000 - records[count - 1].at < NO_CHARGE_SECONDS) {
			live.flags |= records[count - 1].flags & BATTERYLOG_START;
			count--;
			save();
		} else {
			begin(percent, false, true, wall);
		}
		return;
	}
	if (boot_ms - steady_since >= STEADY_MS && is_news(percent, cable)) {
		add(percent, cable, wall);
	}
}

static int64_t clock_ms(clockid_t id) {
	struct timespec ts;
	return clock_gettime(id, &ts) == 0 ? (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 : 0;
}

void batterylog_note(int percent, bool cable, bool playing, bool screen) {
	batterylog_step(percent, cable, playing, screen, clock_ms(CLOCK_BOOTTIME), clock_ms(CLOCK_MONOTONIC),
					clock_is_set() ? (long long)time(NULL) : 0);
}

const battery_record_t *batterylog_get(int *count_out, battery_record_t *now) {
	*count_out = running ? count : 0;
	if (!running) {
		return NULL;
	}
	*now = moment(now_percent, records[count - 1].flags & BATTERYLOG_CABLE, 0);
	return records;
}

// ---------------------------------------------------------------------------
// the estimate
// ---------------------------------------------------------------------------

long batterylog_seconds_left(const battery_record_t *r, int n, int percent) {
	if (n < 1 || (r[0].flags & BATTERYLOG_CABLE) || (r[n - 1].flags & BATTERYLOG_CABLE) ||
		r[0].percent - percent < LEFT_AFTER_PERCENT) {
		return -1;
	}
	// The latest first. Not the way from the first record to the second: the
	// percent it began in was begun already, and a cell just off the charger
	// falls faster for a while.
	long long gone = 0, seconds = 0;
	for (int i = n - 1; i >= 2 && gone < LEFT_FROM_PERCENT; i--) {
		int drop = r[i - 1].percent - r[i].percent;
		long long on = r[i].on - r[i - 1].on, standby = r[i].standby - r[i - 1].standby;
		if (drop <= 0 || drop >= LEFT_JUMP_PERCENT || (r[i].flags & BATTERYLOG_START) || standby * 2 > on) {
			continue;
		}
		gone += drop;
		seconds += on - standby;
	}
	if (gone < LEFT_AFTER_PERCENT - 1 || seconds <= 0) {
		return -1;
	}
	return percent > EMPTY_PERCENT ? (long)((percent - EMPTY_PERCENT) * seconds / gone) : 0;
}
