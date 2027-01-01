// An equaliser for each output (eq_output_use() in eq.c), on the real settings
// file: no output and no Bluetooth are needed, only the names of the devices.
#include <assert.h>

#include "src/system/audio/eq.c"
#include "src/system/core/config.c"

#define JACK "default"
#define USB "plughw:1,0"

static char file[512];

static const char *bt(int n) {
	static char pcm[2][80];
	static int turn;
	turn = !turn;
	snprintf(pcm[turn], sizeof pcm[turn], "bluealsa:DEV=AA:BB:CC:00:00:%02X,PROFILE=a2dp", n);
	return pcm[turn];
}

// As after a restart: what is in the file, and nothing else. Lines are added to it.
static void restart(const char *more) {
	config_save();
	if (more) {
		FILE *f = fopen(file, "a");
		fputs(more, f);
		fclose(f);
	}
	config_init(file);
	eq_init();
}
static void fresh(const char *text) {
	FILE *f = fopen(file, "w");
	fputs(text, f);
	fclose(f);
	config_init(file);
	eq_init();
	eq_output_use(JACK);
}

// Everything there is, different for each `n`.
static void dial(int n) {
	for (int i = 0; i < EQ_BANDS; i++) eq_set_band_tenths(i, ((n * 7 + i * 5) % 49 - 24) * 5);
	eq_set_width(n % EQ_WIDTHS);
	eq_set_enabled(n % 2);
	config_set("eq", "preset", n % 3 ? "/my = 100% \"own\" one" : "");
	for (int i = 0; i < PEQ_BANDS; i++) {
		peq_band_t b = {(n + i) % 2, (n + i) % PEQ_TYPE_COUNT, 20 + (n * 977 + i * 1999) % 19981, (n * 31 + i * 17) % 301 - 150, 10 + (n * 91 + i * 77) % 991};
		peq_set_band(i, &b);
	}
	peq_set_preamp(n * 13 % 211 - 150);
	peq_set_enabled(n % 2 == 0);
	mseb_set_range((int[]){20, 40, 100}[n % 3]);
	for (int i = 0; i < MSEB_BANDS; i++) mseb_set_value(i, (n * 11 + i * 9) % (2 * mseb_get_range() + 1) - mseb_get_range());
	mseb_set_enabled(n % 3 == 0);
	mseb_save();
}

static eq_state_t now(void) {
	eq_state_t s;
	memset(&s, 0, sizeof s);
	state_take(&s);
	return s;
}
static bool same(eq_state_t a, eq_state_t b) {
	bool ok = a.eq_on == b.eq_on && a.width == b.width && a.mseb_on == b.mseb_on && a.range == b.range &&
			  a.peq_on == b.peq_on && a.preamp == b.preamp && !strcmp(a.mark, b.mark) &&
			  !memcmp(a.tenths, b.tenths, sizeof a.tenths) && !memcmp(a.values, b.values, sizeof a.values);
	for (int i = 0; i < PEQ_BANDS; i++) {
		peq_band_t p = a.bands[i], q = b.bands[i];
		ok = ok && p.on == q.on && p.type == q.type && p.freq == q.freq && p.gain_tenths == q.gain_tenths && p.q_cent == q.q_cent;
	}
	return ok;
}
static int kept(void) {
	int n = 0;
	for (int i = 0; i < SLOTS; i++) {
		char id[EQ_OUTPUT_ID_MAX];
		slot_owner(i, id);
		n += id[0] != '\0';
	}
	return n;
}
static bool in_file(const char *what) {
	char line[300];
	bool found = false;
	FILE *f = fopen(file, "r");
	while (fgets(line, sizeof line, f)) found = found || strstr(line, what);
	fclose(f);
	return found;
}

static int changes;
static bool pages_slow;
static void changed(void) {
	changes++;
	if (!pages_slow) eq_output_seen();
}

static void check_switching(void) {
	fresh("");
	dial(1);
	eq_state_t one = now();
	eq_output_use(USB);
	assert(same(now(), one) && kept() == 0 && changes == 0); // off: one for all

	eq_output_set_own(true);
	assert(same(now(), one));
	eq_output_use(JACK);
	assert(same(now(), one) && changes == 1); // the first time: what was set
	dial(2);
	eq_state_t two = now();
	eq_output_use(bt(1));
	assert(same(now(), two));
	dial(3);
	eq_state_t three = now();
	assert(!same(one, two) && !same(two, three));
	for (int i = 0; i < 3; i++) {
		eq_output_use(USB);
		assert(same(now(), one));
		eq_output_use(JACK);
		assert(same(now(), two));
		eq_output_use("bluealsa:DEV=aa:bb:cc:00:00:01,PROFILE=a2dp"); // the same one
		assert(same(now(), three));
		restart(NULL);
		assert(same(now(), three));
	}
	assert(kept() == 3);

	// What a build that knows nothing of this finds is what is heard.
	assert(config_get_int("eq", "t4", 999) == three.tenths[4] && config_get_int("eq", "band4", 99) == band_whole_db(three.tenths[4]));
	assert(config_get_int("peq", "b9_freq", 0) == three.bands[9].freq && config_get_int("mseb", "v9", 999) == three.values[9]);
	assert(config_get_int("eq", "enabled", 9) == three.eq_on && config_get_int("mseb", "range", 0) == three.range);

	// And what it changes is the output's that was in use.
	config_set_int("eq", "t4", 65);
	restart(NULL);
	eq_output_use(JACK);
	assert(same(now(), two));
	eq_output_use(bt(1));
	assert(eq_get_band_tenths(4) == 65);

	// Every set there is fits its lines.
	for (int n = 0; n < 400; n++) {
		eq_output_use(JACK);
		dial(n);
		eq_state_t s = now();
		eq_output_use(USB);
		eq_output_use(JACK);
		assert(same(now(), s));
	}
	for (int i = 0; i < EQ_BANDS; i++) eq_set_band_tenths(i, -120);
	mseb_set_range(100);
	for (int i = 0; i < MSEB_BANDS; i++) mseb_set_value(i, -100);
	for (int i = 0; i < PEQ_BANDS; i++) peq_set_band(i, &(peq_band_t){true, 4, 20000, -150, 1000});
	peq_set_preamp(-150);
	for (int i = 0; i < SLOTS; i++) config_set(OUTPUTS, (char[]){'o', (char)('0' + i % 10), 0}, "");
	config_set(OUTPUTS, "o17", "AA:BB:CC:00:00:17 999999998");
	eq_state_t widest = now();
	eq_output_use(bt(0x17));
	eq_output_use(JACK);
	eq_output_use(bt(0x17));
	assert(same(now(), widest));
}

static void check_switch(void) {
	fresh("");
	eq_output_set_own(true);
	dial(1);
	eq_state_t jack = now();
	eq_output_use(USB);
	dial(2);
	eq_state_t usb = now();

	eq_output_set_own(false);
	assert(same(now(), usb));
	eq_output_use(JACK);
	assert(same(now(), usb)); // heard everywhere
	dial(4);
	eq_state_t all = now();
	restart(NULL);
	eq_output_use(JACK);
	assert(same(now(), all) && !eq_output_own());

	// On again: what is heard stays here, and the other still has its own.
	eq_output_set_own(true);
	assert(same(now(), all) && !same(all, jack));
	eq_output_use(USB);
	assert(same(now(), usb));
	eq_output_use(JACK);
	assert(same(now(), all));
}

static void check_devices(void) {
	fresh("");
	eq_output_set_own(true);
	eq_state_t was[18];
	for (int n = 1; n <= 16; n++) {
		eq_output_use(bt(n));
		dial(n);
		was[n] = now();
	}
	eq_output_use(bt(1)); // used again: 2 is the oldest now
	assert(kept() == 17 && same(now(), was[1]));
	eq_output_use(bt(17));
	dial(40);
	assert(kept() == 17);
	eq_output_use(USB);
	assert(kept() == 18); // it has a place of its own
	for (int n = 3; n <= 16; n++) {
		eq_output_use(bt(n));
		assert(same(now(), was[n]));
	}
	eq_output_use(bt(1));
	assert(same(now(), was[1]));
	restart(NULL);
	assert(!in_file(":02 ") && in_file(":03 "));
	int entries = 0;
	for (int i = 0; i < g_main.count; i++) entries += strcmp(g_main.entries[i].section, OUTPUTS) == 0;
	assert(entries <= 2 + 4 * 18); // of the 384 there are

	// One that is not in use.
	eq_output_forget("aa:bb:cc:00:00:05");
	assert(!in_file(":05 ") && kept() == 17 && same(now(), was[1]));
	eq_output_use(bt(5));
	assert(same(now(), was[1])); // as never seen

	// The one in use: heard until the sound goes elsewhere, and gone then.
	dial(33);
	eq_state_t last = now();
	eq_output_forget("AA:BB:CC:00:00:05");
	assert(same(now(), last) && !in_file(":05"));
	eq_output_use(bt(5));
	assert(same(now(), last) && !in_file(":05"));
	eq_output_use(bt(6));
	eq_save();
	assert(same(now(), was[6]) && !in_file(":05"));

	// A restart between the two.
	eq_output_forget("AA:BB:CC:00:00:06");
	restart(NULL);
	eq_output_use(bt(7));
	eq_save();
	assert(same(now(), was[7]) && !in_file(":06"));
	eq_output_forget("rubbish");
	eq_output_forget("jack");
	assert(same(now(), was[7]));
}

static void check_damage(void) {
	static const char *const BAD[] = {
		"o0 = jack\n", "o0 =\n", "o0 = jack 1 1 1 1 1 1\n", "o0a = 1 2 3\n", "o0b =\n", "o0b = a b c\n",
		"o0 = nobody 1 2 3\n", "o0 = jack 5 1 1 0 0 0 0 0 0 0 0 0 0 1 100 0 0 0 0 0 0 0 0 0 0 7\n", "o0a = %s%n%d\n",
	};
	for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
		fresh("");
		eq_output_set_own(true);
		dial(1);
		eq_output_use(USB);
		dial(2);
		eq_state_t usb = now();
		char more[300];
		snprintf(more, sizeof more, "[eq_outputs]\n%s", BAD[i]);
		restart(more);
		eq_output_use(JACK);
		assert(same(now(), usb)); // as the first time
		dial(3);
		eq_state_t jack = now();
		eq_output_use(USB);
		assert(same(now(), usb));
		eq_output_use(JACK);
		assert(same(now(), jack));
	}

	// Numbers from nowhere are brought inside their limits.
	fresh("[eq_outputs]\non = 1\nnow = nobody\n"
		  "o0 = jack 99999999999 7 99 9999 -9999 3 0 0 0 0 0 0 0 1 77 999 -999 0 0 0 0 0 0 0 0\n"
		  "o0a = 1 -99999 1 99 999999 9999 -5 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n"
		  "o0b = 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n");
	assert(eq_get_width() == EQ_WIDTHS - 1 && eq_get_band_tenths(0) == 120 && eq_get_band_tenths(1) == -120 && eq_get_band_tenths(2) == 5);
	assert(mseb_get_range() == MSEB_RANGE_DEFAULT && mseb_get_value(0) == 100 && mseb_get_value(1) == -100);
	peq_band_t b;
	peq_get_band(0, &b);
	assert(peq_get_preamp() == PEQ_PREAMP_MIN_TENTHS && b.type == PEQ_TYPE_COUNT - 1 && b.freq == PEQ_FREQ_MAX && b.gain_tenths == 150 && b.q_cent == PEQ_Q_MIN);

	// A name that says nothing changes nothing.
	eq_state_t s = now();
	eq_output_use("bluealsa:DEV=XX,PROFILE=a2dp");
	eq_output_use("bluealsa:DEV=");
	assert(same(now(), s) && strcmp(output_now, "jack") == 0);
}

// Bit-perfect has switched the three off and noted which were on.
static void check_held(void) {
	fresh("");
	eq_output_set_own(true);
	dial(1); // the graphic one is on
	eq_set_enabled(true), peq_set_enabled(false), mseb_set_enabled(false);
	eq_output_use(USB);
	eq_set_enabled(false), peq_set_enabled(true), mseb_set_enabled(true);

	config_set_int(HOLD, "eq", 0), config_set_int(HOLD, "peq", 1), config_set_int(HOLD, "mseb", 1), config_set_int(HOLD, "held", 1);
	eq_set_enabled(false), peq_set_enabled(false), mseb_set_enabled(false);
	eq_output_use(JACK);
	assert(!eq_get_enabled() && !peq_get_enabled() && !mseb_get_enabled()); // still off
	assert(config_get_int(HOLD, "eq", 9) == 1 && config_get_int(HOLD, "peq", 9) == 0 && config_get_int(HOLD, "mseb", 9) == 0);
	eq_output_use(bt(1)); // a new one, while it is held
	assert(!eq_get_enabled() && config_get_int(HOLD, "eq", 9) == 1);
	eq_output_use(USB);
	assert(config_get_int(HOLD, "eq", 9) == 0 && config_get_int(HOLD, "peq", 9) == 1 && config_get_int(HOLD, "mseb", 9) == 1);

	// Let go: as bit_perfect_hold() puts them back.
	eq_set_enabled(false), peq_set_enabled(true), mseb_set_enabled(true);
	config_set_int(HOLD, "held", 0);
	eq_output_use(JACK);
	assert(eq_get_enabled() && !peq_get_enabled() && !mseb_get_enabled());
}

static void check_presets(const char *card) {
	fresh("");
	eq_presets_set_dir(card);
	eq_output_set_own(true);
	dial(5);
	assert(eq_preset_save("mine"));
	eq_output_use(USB);
	eq_apply_preset(&EQ_DEFAULT_PRESETS[1]);
	eq_output_use(JACK);
	assert(strcmp(eq_preset_current(), "/mine") == 0);
	eq_output_use(USB);
	assert(strcmp(eq_preset_current(), "eq_rock") == 0);
	assert(eq_preset_save("MINE")); // another curve under the jack's name
	eq_output_use(JACK);
	assert(strcmp(eq_preset_current(), "") == 0 && eq_preset_load("mine") && eq_get_band_tenths(0) == 50);
	eq_output_use(USB);
	assert(eq_preset_delete("mine"));
	eq_output_use(JACK);
	assert(strcmp(eq_preset_current(), "") == 0);
}

// One rebuild, and no level above where it settles: a flat output at full level,
// then one with 12 dB more bass.
static void check_sound(void) {
	static short block[4096 * 2];
	fresh("");
	eq_output_set_own(true);
	eq_set_enabled(true);
	eq_output_use(USB);
	for (int i = 0; i < EQ_BANDS; i++) eq_set_band_tenths(i, i < 3 ? 120 : 0);
	eq_output_use(JACK);
	for (int round = 0; round < 6; round++) {
		if (round == 3) eq_output_use(USB);
		unsigned before = built_version;
		for (int i = 0; i < 4096; i++) block[2 * i] = block[2 * i + 1] = (short)(32000 * sin(2 * M_PI * 63 * i / 44100.0));
		eq_process(block, 4096, 2, 44100);
		int peak = 0;
		for (int i = 0; i < 8192; i++) peak = abs(block[i]) > peak ? abs(block[i]) : peak;
		assert(peak < 32700);
		if (round == 3) assert(built_version != before && pregain == pregain_target && pregain < 0.5f);
		else if (round) assert(built_version == before);
	}
	unsigned version = settings_version;
	eq_output_use(JACK);
	assert(settings_version == version + 1);
	eq_output_use(JACK);
	eq_output_use(bt(1)); // a new one takes over what is there: nothing to rebuild
	assert(settings_version == version + 1);
}

// A slider and presets on one thread, the outputs on another: an output never
// gets half of a change.
static volatile bool stop;
static void *switching(void *unused) {
	for (int i = 0; !stop; i++) eq_output_use(i % 3 == 0 ? JACK : i % 3 == 1 ? USB : bt(1));
	return unused;
}
static void check_threads(void) {
	fresh("");
	eq_output_set_own(true);
	eq_preset_t level = {"eq_flat", {0}};
	for (int i = 0; i < EQ_BANDS; i++) eq_set_band_tenths(i, 0);
	pthread_t thread;
	assert(pthread_create(&thread, NULL, switching, NULL) == 0);
	for (int n = 0; n < 2000; n++) {
		for (int i = 0; i < EQ_BANDS; i++) level.gain_db[i] = n % 13;
		lock(); // eq_apply_preset() without the file
		for (int i = 0; i < EQ_BANDS; i++) band_set(i, level.gain_db[i] * 10);
		unlock();
		peq_set_preamp(-(n % 100));
	}
	stop = true;
	pthread_join(thread, NULL);
	const char *all[] = {JACK, USB, bt(1)};
	for (int o = 0; o < 3; o++) {
		eq_output_use(all[o]);
		for (int i = 1; i < EQ_BANDS; i++) assert(eq_get_band_tenths(i) == eq_get_band_tenths(0));
		for (int i = 0; i < EQ_BANDS; i++) {
			char key[8];
			snprintf(key, sizeof key, "t%d", i);
			assert(config_get_int("eq", key, 999) == eq_get_band_tenths(i));
		}
	}

	// A finger still on a slider as the output changes: its last value stays with
	// the output before, and MSEB's too, which is not in the settings yet.
	eq_output_use(JACK);
	eq_set_band_tenths(3, 45);
	mseb_set_value(3, 17);
	eq_output_use(USB);
	eq_set_band_tenths(3, -30);
	mseb_set_value(3, -8);
	eq_output_use(JACK);
	assert(eq_get_band_tenths(3) == 45 && mseb_get_value(3) == 17);
	eq_output_use(USB);
	assert(eq_get_band_tenths(3) == -30 && mseb_get_value(3) == -8);

	// And one more move of it, before the page knows, is not the new output's.
	pages_slow = true;
	eq_output_use(JACK);
	eq_state_t jack = now();
	peq_band_t b = {true, 1, 500, 70, 200};
	eq_set_band_tenths(3, -30), mseb_set_value(3, -8), peq_set_band(3, &b), peq_set_preamp(-77);
	assert(same(now(), jack));
	eq_output_seen();
	eq_set_band_tenths(3, 20), mseb_set_value(3, 9), peq_set_band(3, &b), peq_set_preamp(-77);
	assert(eq_get_band_tenths(3) == 20 && mseb_get_value(3) == 9 && peq_get_preamp() == -77 && peq_bands[3].freq == 500);
	pages_slow = false;
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(file, sizeof file, "%s/config.ini", argv[1]);
	eq_output_set_cb(changed);
	check_switching();
	check_switch();
	check_devices();
	check_damage();
	check_held();
	check_presets(argv[1]);
	check_sound();
	check_threads();
	puts("eqoutputs: ok");
	return 0;
}
