// The level the equalisers play at: full-scale sines and noise through the
// chain never reach its clamp, and a curve that fits is not turned down.
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// What a rebuild costs, and a change that arrives in the middle of one.
static int pows, trigs, logs;
static void (*in_rebuild)(void);

static double counted_pow(double a, double b) {
	pows++;
	if (in_rebuild) {
		void (*change)(void) = in_rebuild;
		in_rebuild = NULL;
		change();
	}
	return pow(a, b);
}
static double counted_sin(double a) { return trigs++, sin(a); }
static double counted_cos(double a) { return trigs++, cos(a); }
static double counted_log10(double a) { return logs++, log10(a); }
#define pow counted_pow
#define sin counted_sin
#define cos counted_cos
#define log10 counted_log10
#include "src/system/audio/eq.c"
#undef pow
#undef sin
#undef cos
#undef log10

const char *config_get(const char *section, const char *key, const char *fallback) { return (void)section, (void)key, fallback; }
long config_get_int(const char *section, const char *key, long fallback) { return (void)section, (void)key, fallback; }
void config_set(const char *section, const char *key, const char *value) { (void)section, (void)key, (void)value; }
void config_set_int(const char *section, const char *key, long value) { (void)section, (void)key, (void)value; }
static int saves;
bool config_save(void) { return saves++, true; }

static const int RATES[] = {44100, 96000, 192000};

static void band(int i, int type, int freq, int gain_tenths, int q_cent) {
	peq_band_t b = {true, type, freq, gain_tenths, q_cent};
	peq_set_band(i, &b);
}
static void graphic(int i, int tenths) {
	eq_set_enabled(true);
	eq_set_band_tenths(i, tenths);
}
static void mseb_all(int value) {
	mseb_set_enabled(true);
	for (int i = 0; i < MSEB_BANDS; i++) mseb_set_value(i, value);
}

static void flat(void) {}
static void one_graphic(void) { graphic(5, 120); }
static void one_peak(void) { band(0, PEQ_TYPE_PEAK, 3000, 90, 141); }
static void one_low_peak(void) { band(0, PEQ_TYPE_PEAK, 31, 90, 141); }
static void one_shelf(void) { band(0, PEQ_TYPE_LOWSHELF, 105, 65, 70); }
static void cuts(void) {
	graphic(3, -120);
	band(0, PEQ_TYPE_PEAK, 3000, -90, 141);
	band(1, PEQ_TYPE_PEAK, 40, -60, 100);
}
static void rock(void) {
	eq_set_enabled(true);
	eq_apply_preset(&EQ_DEFAULT_PRESETS[1]);
}
// As AutoEq writes them: the preamp is the curve's own peak, in tenths.
static void autoeq(void) {
	static const int BANDS[PEQ_BANDS][4] = {
		{PEQ_TYPE_LOWSHELF, 105, 65, 70}, {PEQ_TYPE_PEAK, 162, -28, 60},	 {PEQ_TYPE_PEAK, 1270, -19, 157},
		{PEQ_TYPE_PEAK, 3310, 36, 231},	  {PEQ_TYPE_PEAK, 5410, -51, 397},	 {PEQ_TYPE_PEAK, 2140, 14, 300},
		{PEQ_TYPE_PEAK, 7330, 21, 410},	  {PEQ_TYPE_HIGHSHELF, 10000, -24, 70}, {PEQ_TYPE_PEAK, 60, 9, 210},
		{PEQ_TYPE_PEAK, 620, 8, 190},
	};
	for (int i = 0; i < PEQ_BANDS; i++) band(i, BANDS[i][0], BANDS[i][1], BANDS[i][2], BANDS[i][3]);
	peq_set_preamp(-60);
}
static void both_at_one(void) {
	graphic(5, 120);
	band(0, PEQ_TYPE_PEAK, 1000, 120, 100);
}
static void overlapping(void) {
	band(0, PEQ_TYPE_PEAK, 900, 100, 100);
	band(1, PEQ_TYPE_PEAK, 1000, 100, 100);
	band(2, PEQ_TYPE_PEAK, 1100, 100, 100);
}
static void narrow_pair(void) {
	band(0, PEQ_TYPE_PEAK, 1000, 150, 1000);
	band(1, PEQ_TYPE_PEAK, 1061, 150, 1000);
}
static void lowpass(void) { band(0, PEQ_TYPE_LOWPASS, 2000, 0, 1000); }
static void highpass(void) { band(0, PEQ_TYPE_HIGHPASS, 80, 0, 500); }
static void low_shelf_q(void) { band(0, PEQ_TYPE_LOWSHELF, 100, 100, 300); }
static void high_shelf_q(void) { band(0, PEQ_TYPE_HIGHSHELF, 5000, 150, 1000); }
static void was_a_peak(void) { band(0, PEQ_TYPE_LOWPASS, 2000, 150, 71); }
static void mseb_20(void) { mseb_all(20); }
static void mseb_100(void) { mseb_all(100); }
static void mseb_cut(void) { mseb_all(-100); }
static void mseb_stock(void) {
	static const int VALUES[MSEB_BANDS] = {1, 9, 7, 5, 5, 7, -6, 10, 7, -1};
	mseb_set_enabled(true);
	for (int i = 0; i < MSEB_BANDS; i++) mseb_set_value(i, VALUES[i]);
}
// The bass up in one and down in the other.
static void mseb_taken_back(void) {
	mseb_set_enabled(true);
	mseb_set_value(2, 30);
	graphic(1, -60);
	graphic(2, -60);
}
static void everything(void) {
	mseb_all(100);
	autoeq();
	rock();
}

typedef struct {
	const char *name;
	void (*set)(void);
	double least; // what it plays at when its biggest boost is all that counts, and fits; 1 for no such
} case_t;
static const case_t CASES[] = {
	{"flat", flat, 0},
	{"graphic +12 at 1k", one_graphic, -12},
	{"parametric +9 at 3k", one_peak, -9},
	{"parametric +9 at 31", one_low_peak, -9},
	{"parametric shelf +6.5", one_shelf, -6.5},
	{"cuts only", cuts, 0},
	{"graphic, rock", rock, 1},
	{"AutoEq, preamp -6.0", autoeq, -6.5},
	{"graphic + parametric", both_at_one, 1},
	{"three bands overlap", overlapping, 1},
	{"two bands of Q 10", narrow_pair, 1},
	{"low-pass Q 10", lowpass, 1},
	{"high-pass Q 5", highpass, 1},
	{"low shelf Q 3", low_shelf_q, 1},
	{"high shelf Q 10", high_shelf_q, 1},
	{"low-pass, was +15", was_a_peak, 0},
	{"MSEB at 20", mseb_20, 1},
	{"MSEB at 100", mseb_100, 1},
	{"MSEB at -100", mseb_cut, 1},
	{"MSEB, stock preset", mseb_stock, 1},
	{"MSEB + graphic cut", mseb_taken_back, -1.37},
	{"all of it", everything, 1},
};

static void everything_off(void) {
	eq_reset();
	peq_reset();
	mseb_reset();
	eq_set_enabled(false);
	mseb_set_enabled(false);
	peq_set_enabled(true); // the chain runs
}

static double db(double ratio) { return 20.0 * log10(ratio); }

// The running filters' gain at `w`, in dB, from every slot.
static double chain_db(double w) {
	double total = 0.0;
	for (int i = 0; i < CHAIN_SLOTS; i++) {
		if (chain_active[i]) {
			total += 10.0 * log10(biquad_power_ratio_at(&chain[i], cos(w), sin(w), cos(2.0 * w), sin(2.0 * w)));
		}
	}
	return total;
}

// Its highest point between 10 Hz and half the rate, and where.
static double chain_peak(int rate, double *at) {
	double best = -1e9;
	const int points = 40000;
	for (int i = 0; i < points; i++) {
		double w = 2.0 * M_PI * 10.0 / rate * pow(rate / 2.0 * 0.9999 / 10.0, (double)i / (points - 1));
		double here = chain_db(w);
		if (here > best) {
			best = here;
			*at = w;
		}
	}
	return best;
}

// Samples of a full-scale signal that end on the clamp: a sine at `w` for
// w > 0, noise otherwise. A tenth of a second of fade-in, two seconds in all.
// The hundredth of a dB it stays under is for what passes through untouched and
// would be counted for reaching full scale, not for going past it.
#define FULL (32767.0 * 65536.0)
static int clamped(double w, int rate) {
	static int32_t block[2048];
	int hits = 0;
	srand(1);
	for (int done = 0; done < 2 * rate; done += 1024) {
		for (int i = 0; i < 1024; i++) {
			double fade = (done + i) * 10.0 / rate;
			double v = w > 0.0 ? sin(w * (done + i)) : 2.0 * rand() / RAND_MAX - 1.0;
			block[2 * i] = (int32_t)(v * 0.999 * FULL * (fade < 1.0 ? fade : 1.0));
			block[2 * i + 1] = block[2 * i];
		}
		eq_process_s32(block, 1024, 2, rate);
		for (int i = 0; i < 2048; i++) hits += block[i] >= FULL || block[i] <= -32768.0 * 65536.0;
	}
	return hits;
}

static void change_graphic(void) { eq_set_band_tenths(0, 120); }

int main(int argc, char **argv) {
	bool report = argc > 1 && strcmp(argv[1], "report") == 0; // measure only
	int bad = 0;
	eq_init();
	printf("%-22s %7s %8s %8s %8s %6s %6s\n", "", "rate", "level", "peak", "over", "sine", "noise");
	for (size_t c = 0; c < sizeof(CASES) / sizeof(CASES[0]); c++) {
		for (size_t r = 0; r < sizeof(RATES) / sizeof(RATES[0]); r++) {
			int rate = RATES[r];
			everything_off();
			CASES[c].set();
			built_rate = 0; // the gains jump to their targets
			int32_t silence[2] = {0, 0};
			eq_process_s32(silence, 1, 2, rate);
			double level = db(pregain) + db(mseb_pregain);
			double at = 0.0;
			double peak = chain_peak(rate, &at);
			int sine = clamped(at, rate);
			int noise = clamped(0.0, rate);
			// One sample in 500 may end there: a
			// low band rounds that much at 192 kHz, and noise now and then adds
			// up to more than its strongest tone. A curve that only cuts leaves
			// noise no room at all, and is not turned down for it.
			int some = 4 * rate / 500;
			bool wrong = level + peak > 0.01 || sine > some || (peak > 0.01 && noise > some) || (CASES[c].least <= 0.0 && level < CASES[c].least - 0.3);
			printf("%-22s %7d %8.2f %8.2f %8.2f %6d %6d%s\n", CASES[c].name, rate, level, peak, level + peak, sine, noise,
				   wrong ? "  <--" : "");
			bad += wrong;
		}
	}

	// The parametric however it is set: never over, and no quieter than its peak
	// asks for.
	double over = -1e9, under = 1e9;
	srand(7);
	for (int round = 0; round < 400; round++) {
		int rate = RATES[round % 3];
		everything_off();
		for (int i = 0; i < 2 + round % 5; i++) {
			band(i, rand() % PEQ_TYPE_COUNT, 200 + rand() % 800, rand() % 301 - 150, PEQ_Q_MIN + rand() % (PEQ_Q_MAX - PEQ_Q_MIN));
		}
		int32_t silence[2] = {0, 0};
		built_rate = 0;
		eq_process_s32(silence, 1, 2, rate);
		double at, peak = chain_peak(rate, &at);
		double here = db(pregain) + (peak > 0.0 ? peak : 0.0);
		over = here > over ? here : over;
		under = here < under ? here : under;
	}
	printf("400 parametric settings by chance: the peak ends between %+.2f and %+.2f dB\n", under, over);
	bad += over > 0.25 || under < -0.1;

	everything_off();
	everything();
	for (int i = 0; i < 2; i++) { // the second at a rate already known
		built_rate = i ? 96000 : 0;
		built_version = 0;
		pows = trigs = logs = 0;
		int32_t silence[2] = {0, 0};
		eq_process_s32(silence, 1, 2, 96000);
		printf("rebuild, %s: %d pow, %d sin/cos, %d log10\n", i ? "again" : "new rate", pows, trigs, logs);
	}

	// A change that arrives while the filters are rebuilt is in the next block.
	everything_off();
	graphic(5, 60);
	int32_t silence[2] = {0, 0};
	in_rebuild = change_graphic;
	eq_process_s32(silence, 1, 2, 44100);
	eq_process_s32(silence, 1, 2, 44100);
	bool seen = chain_active[MSEB_FILTERS];
	printf("a change during a rebuild: %s\n", seen ? "heard" : "missed");
	bad += !seen;

	saves = 0;
	band(0, PEQ_TYPE_PEAK, 1000, 30, 100);
	peq_set_preamp(-10);
	printf("files written by a band and a preamp: %d", saves);
	bad += saves != 0;
	saves = 0;
	peq_reset();
	printf(", by a reset: %d\n", saves);
	bad += saves != 0;

	assert(report || bad == 0);
	puts("eqlevel: ok");
}
