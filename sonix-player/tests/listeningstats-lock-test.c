// A long read of the listening statistics leaves the interface alone, and holds
// together whatever happens to the library in the middle of it.
#include <assert.h>
#include <pthread.h>
#include <unistd.h>

// Where the read lets go of the library: what happens there is up to the test.
static void gap(unsigned us);
#define usleep gap
#include "src/system/library/library.c"
#undef usleep

void thread_be_background(const char *name) { (void)name; }
void file_identity_read(const char *path, file_identity_t *out) { (void)path, (void)out; }

static const char *card;
static pthread_t reader;
static bool reading; // a read whose gaps count
static int gaps;
static void (*in_gap)(void);

static void gap(unsigned us) {
	if (reading && pthread_equal(pthread_self(), reader)) {
		gaps++;
		if (in_gap) {
			in_gap();
		}
	}
	usleep(us);
}

static double now_msec(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

// 20000 tracks, all of them played, and a hundred a day for three years.
static void fill(void) {
	assert(exec("BEGIN; WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<19999)"
				" INSERT INTO MEDIA_TABLE(id,path,cue_id,name,artist,album,album_key,album_artist,sortkey)"
				" SELECT i,'/usr/data/mnt/sd_0/Music/Artist '||(i/40)||'/Album '||(i/10)||'/'||i||' Title.flac',0,"
				"'Title '||i,'Artist '||(i/40),'Album '||(i/10),'a'||(i/40),'Artist '||(i/40),''||i FROM n;"
				"INSERT INTO ARTIST_LINK(path,artist) SELECT path,artist FROM MEDIA_TABLE;"
				"INSERT INTO PLAY_COUNTS(path,plays) SELECT path,1+id*7919%97 FROM MEDIA_TABLE;"
				"WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<109499)"
				" INSERT OR IGNORE INTO LISTENING_DAYS(path,day,name,artist,album,album_value,album_artist,seconds,plays)"
				" SELECT m.path,date('2024-01-01','+'||(i/100)||' days'),m.name,m.artist,m.album,"
				"m.album||char(31)||m.album_key,m.album_artist,200,1 FROM n JOIN MEDIA_TABLE m ON m.id=i*7919%20000;"
				"COMMIT"));
}

static time_t today(void) {
	struct tm day = {.tm_year = 126, .tm_mon = 10, .tm_mday = 20, .tm_hour = 12, .tm_isdst = -1};
	return mktime(&day);
}

static const char *a_track(void) { return "/usr/data/mnt/sd_0/Music/Artist 0/Album 0/1 Title.flac"; }

// --- what the interface asks meanwhile ---------------------------------------

static library_index_t *list;
typedef struct {
	stats_period_t period;
	atomic_bool over;
	double ms;
	listening_stats_t result;
} read_t;

static void *read_main(void *arg) {
	read_t *r = arg;
	double from = now_msec();
	library_stats_read(r->period, today(), &r->result);
	r->ms = now_msec() - from;
	r->over = true;
	return NULL;
}

static void worst(double *ms, double from) {
	double took = now_msec() - from;
	*ms = took > *ms ? took : *ms;
}

static void check_waits(stats_period_t period, const char *name) {
	double page = 1e9, query = 1e9, whole = 0;
	// The best of three, as the computer has other things to do as well.
	for (int round = 0; round < 3; round++) {
		read_t *r = calloc(1, sizeof(*r));
		assert(r);
		r->period = period;
		double page_now = 0, query_now = 0;
		pthread_t thread;
		assert(pthread_create(&thread, NULL, read_main, r) == 0);
		while (!r->over) {
			double from = now_msec();
			library_stats_session();
			library_stats_revision();
			library_revision(LIBRARY_LIST_TRACKS);
			library_track_stats_revision();
			library_home_revision();
			library_lists_revision();
			library_smart_revision();
			library_index_stale(list);
			library_is_open();
			worst(&page_now, from);
			from = now_msec();
			library_fav_contains(a_track()); // one that has to ask the database
			worst(&query_now, from);
			usleep(500);
		}
		pthread_join(thread, NULL);
		assert(r->result.available && r->result.counts[STATS_TRACKS] == LISTENING_STATS_TOP);
		page = page_now < page ? page_now : page;
		query = query_now < query ? query_now : query;
		whole = r->ms > whole ? r->ms : whole;
		free(r);
	}
	printf("%s: read %.0f ms, longest wait %.2f ms for a counter, %.0f ms for a query\n", name, whole, page, query);
	fflush(stdout);
	if (page > 5 || query > whole * 0.75) {
		fprintf(stderr, "the interface waits for the statistics\n");
		exit(1);
	}
}

// --- what happens in the middle ----------------------------------------------

static listening_stats_t got, after;

static void read_with(stats_period_t period, void (*happens)(void)) {
	reader = pthread_self();
	in_gap = happens;
	gaps = 0;
	reading = true;
	memset(&got, 0xff, sizeof(got));
	library_stats_read(period, today(), &got);
	reading = false;
	in_gap = NULL;
	assert(gaps > 0);
}

static void same_as_now(stats_period_t period) {
	library_stats_read(period, today(), &after);
	assert(memcmp(&got, &after, sizeof(got)) == 0);
}

static void played(void) {
	library_stats_record(library_stats_session(), a_track(), "2026-11-20", 60, 1000);
	library_note_play(a_track());
}
static void played_late(void) {
	if (gaps == 3) {
		played();
	}
}
static void pulled(void) {
	if (gaps == 2) {
		library_close();
	}
}
static void swapped(void) {
	if (gaps == 2) {
		library_close();
		assert(library_open(card));
		played();
	}
}

static void check_changes(void) {
	for (stats_period_t period = STATS_WEEK; period <= STATS_ALL; period++) {
		read_with(period, NULL);
		int quiet = gaps;
		same_as_now(period);

		read_with(period, played_late);
		assert(gaps > quiet); // read again
		same_as_now(period);

		read_with(period, played); // at every one of them: it comes to an end all the same
		assert(gaps < 4 * quiet);
		same_as_now(period);

		unsigned session = library_stats_session();
		read_with(period, swapped);
		assert(got.available && got.session == library_stats_session() && got.session != session);
		same_as_now(period);

		read_with(period, pulled);
		assert(!got.available && got.session == library_stats_session());
		assert(!got.plays && !got.seconds && !got.counts[STATS_ARTISTS] && !got.counts[STATS_TRACKS]);
		assert(library_open(card));
	}
}

// --- the periods beside one another -------------------------------------------

static time_t noon(int year, int month, int day) {
	struct tm date = {.tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day, .tm_hour = 12, .tm_isdst = -1};
	return mktime(&date);
}

static void begins(stats_period_t period, time_t at, int step, const char *day) {
	char got_day[11];
	time_t start = library_stats_start(period, at, step);
	strftime(got_day, sizeof(got_day), "%Y-%m-%d", localtime(&start));
	if (strcmp(got_day, day)) {
		fprintf(stderr, "period %d, step %d: begins on %s and not on %s\n", period, step, got_day, day);
		exit(1);
	}
}

static void check_steps(void) {
	static const char *const zones[] = {"Europe/London", "America/Sao_Paulo", "Asia/Jakarta", "Pacific/Auckland"};
	for (size_t i = 0; i < sizeof(zones) / sizeof(zones[0]); i++) {
		setenv("TZ", zones[i], 1);
		tzset();
		begins(STATS_WEEK, noon(2026, 11, 20), 0, "2026-11-16");
		begins(STATS_WEEK, noon(2026, 11, 22) + 11 * 3600, -1, "2026-11-09"); // late on a Sunday
		begins(STATS_WEEK, noon(2026, 1, 1), 0, "2025-12-29");
		begins(STATS_WEEK, noon(2025, 12, 29), 1, "2026-01-05");
		begins(STATS_MONTH, noon(2024, 3, 31), -1, "2024-02-01");
		begins(STATS_MONTH, noon(2026, 1, 31), -1, "2025-12-01");
		begins(STATS_MONTH, noon(2026, 1, 31), 1, "2026-02-01");
		begins(STATS_YEAR, noon(2024, 2, 29), -1, "2023-01-01");
		begins(STATS_YEAR, noon(2024, 12, 31), 1, "2025-01-01");
		// Back and forth again over thirty years, each period once.
		for (stats_period_t period = STATS_WEEK; period <= STATS_YEAR; period++) {
			time_t at = library_stats_start(period, noon(2026, 11, 20), 0), from = at;
			int steps = 0;
			for (; at > noon(1996, 1, 7); steps++) {
				time_t before = library_stats_start(period, at, -1);
				assert(before < at && library_stats_start(period, before, 1) == at);
				assert(library_stats_start(period, at - 86400, 0) == before);
				at = before;
			}
			assert(library_stats_start(period, from, -steps) == at);
			library_stats_read(period, at, &got);
			char day[11];
			strftime(day, sizeof(day), "%Y-%m-%d", localtime(&at));
			assert(!strcmp(got.from, day) && !got.plays);
			assert(got.first == noon(2024, 1, 1)); // of fill()
		}
	}
}

int main(int argc, char **argv) {
	assert(argc == 2);
	card = argv[1];
	assert(library_open(card));
	fill();
	links_check();
	list = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
	assert(list);
	check_waits(STATS_ALL, "all");
	check_waits(STATS_YEAR, "year");
	library_index_close(list);
	check_changes();
	check_steps();
	exec("DELETE FROM LISTENING_DAYS; DELETE FROM LISTENING_TOTALS WHERE day>='0'");
	library_stats_record(library_stats_session(), a_track(), "", 60, 1); // with no date
	library_stats_read(STATS_WEEK, today(), &got);
	assert(!got.first);
	library_close();
	puts("PASS: weeks, months and years beside one another");
	puts("PASS: the interface does not wait for the statistics; a change, a pulled and a swapped card in the middle");
	return 0;
}
