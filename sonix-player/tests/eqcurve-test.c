// The curve the equaliser's page adds up from its bands against the engine's
// own, and which preset is in use after each way of changing something.
#include <assert.h>

#include "src/system/audio/eq.c"

static struct { char name[64], value[160]; } kept[200];
static int kept_count;

static char *entry(const char *section, const char *key, bool make) {
	char name[64];
	snprintf(name, sizeof name, "%s/%s", section, key);
	for (int i = 0; i < kept_count; i++) {
		if (strcmp(kept[i].name, name) == 0) return kept[i].value;
	}
	if (!make) return NULL;
	strcpy(kept[kept_count].name, name);
	return kept[kept_count++].value;
}
const char *config_get(const char *section, const char *key, const char *fallback) {
	const char *value = entry(section, key, false);
	return value ? value : fallback;
}
long config_get_int(const char *section, const char *key, long fallback) {
	const char *value = entry(section, key, false);
	return value ? atol(value) : fallback;
}
void config_set(const char *section, const char *key, const char *value) { strcpy(entry(section, key, true), value); }
void config_set_int(const char *section, const char *key, long value) { sprintf(entry(section, key, true), "%ld", value); }
bool config_save(void) { return true; }

static void check_curve(void) {
	int sum[EQ_CURVE_POINTS] = {0};
	for (int band = 0; band < EQ_BANDS; band++) {
		int16_t part[EQ_CURVE_POINTS];
		eq_band_curve(band, part);
		for (int i = 0; i < EQ_CURVE_POINTS; i++) sum[i] += part[i];
	}
	biquad_t f[EQ_BANDS];
	bool live[EQ_BANDS];
	for (int band = 0; band < EQ_BANDS; band++) live[band] = graphic_filter(&f[band], band, CURVE_RATE);
	for (int i = 0; i < EQ_CURVE_POINTS; i++) {
		double freq = 31.25 * pow(2.0, (i - 8) / 16.0);
		double w = 2.0 * M_PI * freq / CURVE_RATE, whole = 0.0;
		for (int band = 0; band < EQ_BANDS; band++) {
			if (live[band]) whole += 10.0 * log10(biquad_power_ratio_at(&f[band], cos(w), sin(w), cos(2.0 * w), sin(2.0 * w)));
		}
		assert(fabs(sum[i] / 1000.0 - whole) < 0.01);
	}
}

int main(int argc, char **argv) {
	assert(argc == 2);
	eq_init();
	assert(strcmp(eq_preset_current(), "eq_flat") == 0); // nothing chosen yet
	for (int round = 0; round < 300; round++) {
		for (int band = 0; band < EQ_BANDS; band++) eq_set_band_tenths(band, rand() % 241 - 120);
		eq_set_width(round % EQ_WIDTHS);
		check_curve();
	}
	eq_reset();
	eq_set_band_tenths(5, 120);
	int16_t part[EQ_CURVE_POINTS];
	eq_band_curve(5, part);
	assert(abs(part[5 * EQ_CURVE_STEPS + EQ_CURVE_STEPS / 2] - 12000) <= 1); // its own column's middle

	eq_apply_preset(&EQ_DEFAULT_PRESETS[1]);
	assert(strcmp(eq_preset_current(), "eq_rock") == 0);
	eq_set_band_tenths(0, eq_get_band_tenths(0)); // nothing changed
	eq_set_width(eq_get_width());
	assert(strcmp(eq_preset_current(), "eq_rock") == 0);
	eq_set_band_tenths(0, 0);
	assert(!eq_preset_current()[0]);
	eq_reset();
	assert(strcmp(eq_preset_current(), "eq_flat") == 0);
	eq_set_width((eq_get_width() + 1) % EQ_WIDTHS);
	assert(!eq_preset_current()[0]);

	assert(!eq_preset_save("mine")); // no card
	eq_presets_set_dir(argv[1]);
	assert(eq_preset_save("mine") && eq_preset_save("eq_rock"));
	assert(strcmp(eq_preset_current(), "/eq_rock") == 0); // not the ready-made one
	assert(eq_preset_load("mine") && strcmp(eq_preset_current(), "/mine") == 0);
	assert(eq_preset_delete("eq_rock") && strcmp(eq_preset_current(), "/mine") == 0);
	assert(eq_preset_delete("mine") && !eq_preset_current()[0]);
	puts("eqcurve: ok");
}
