// A song at another sample rate: the same song, the same length, from any place.
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/decode/resample.h"

typedef struct {
	double hz, rate, level;
	uint64_t at, total;
} tone_t;

static double value(const tone_t *t, double secs, int ear) {
	return t->level * sin(2 * M_PI * t->hz * secs + ear);
}

static uint64_t source(void *user, uint64_t frames, int32_t *dst) {
	tone_t *t = user;
	uint64_t n = 0;
	for (; n < frames && n < 100 && t->at < t->total; n++, t->at++) { // in small pieces, as some decoders do
		for (int c = 0; c < 2; c++) {
			dst[2 * n + c] = (int32_t)(value(t, (double)t->at / t->rate, c) * 2147483647.0);
		}
	}
	return n;
}

// How far what comes out is from the tone itself, or from silence, in dB below full scale.
static double off_by(int from, int to, double hz, bool heard) {
	tone_t t = {hz, from, 0.5, 0, (uint64_t)from / 2};
	resampler_t *r = resample_open(from, to, source, &t);
	assert(r);
	static int32_t out[400000];
	uint64_t n = resample_read(r, 200000, out);
	assert(n == resample_length(r, t.total) && llabs((long long)n - to / 2) <= 1);
	assert(resample_read(r, 100, out + 2 * n - 2) == 0);
	double sum = 0;
	uint64_t edge = (uint64_t)to / 50, count = 0; // the tone begins and ends all at once
	for (uint64_t i = edge; i < n - edge; i++, count++) {
		for (int c = 0; c < 2; c++) {
			double d = out[2 * i + c] / 2147483647.0 - (heard ? value(&t, (double)i / to, c) : 0);
			sum += d * d;
		}
	}
	resample_close(r);
	return 10 * log10(sum / (2.0 * (double)count) + 1e-20);
}

int main(void) {
	static const int rates[][2] = {{44100, 48000},	{48000, 44100}, {44100, 96000}, {96000, 44100}, {88200, 48000},
								   {192000, 44100}, {44100, 192000}, {48000, 96000}, {22050, 44100}, {32000, 44100}};
	for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
		int from = rates[i][0], to = rates[i][1], low = from < to ? from : to;
		double top = low * 0.4535; // 20 kHz of 44.1
		double a = off_by(from, to, 1000, true), b = off_by(from, to, top, true);
		printf("%6d > %6d: %.0f dB, at %.0f Hz %.0f dB\n", from, to, a, top, b);
		assert(a < -90 && b < -80);
		if (from > to) { // above what the lower rate carries
			double c = off_by(from, to, fmin(low * 0.56, from * 0.499), false);
			assert(c < -85);
		}
	}

	// from the middle it is what it would have been, and so it is in other pieces
	static int32_t whole[40000 * 2], part[5000 * 2];
	tone_t t = {997, 44100, 0.5, 0, 36000};
	resampler_t *r = resample_open(44100, 48000, source, &t);
	uint64_t n = resample_read(r, 40000, whole);
	static const uint64_t places[] = {20000, 0, 7, 33, 39000, 12345};
	for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
		t.at = resample_seek(r, places[i]);
		uint64_t want = n - places[i] < 5000 ? n - places[i] : 5000, got = 0;
		while (got < want) {
			uint64_t k = resample_read(r, want - got < 77 ? want - got : 77, part + 2 * got);
			assert(k > 0);
			got += k;
		}
		assert(memcmp(part, whole + 2 * places[i], got * 8) == 0);
	}
	t.at = resample_seek(r, n + 1000); // past the end
	assert(t.at <= t.total + 1000 && resample_read(r, 10, part) == 0);

	// as loud as it goes: the peaks between the samples do not turn over
	resample_close(r);
	t = (tone_t){11025, 44100, 1.0, 0, 20000};
	r = resample_open(44100, 48000, source, &t);
	n = resample_read(r, 40000, whole);
	for (uint64_t i = 1000; i + 1000 < n; i++) {
		double is = whole[2 * i] / 2147483647.0, want = value(&t, (double)i / 48000, 0);
		assert(fabs(is - want) < 0.01);
	}
	resample_close(r);

	assert(resample_open(44100, 44101, source, &t) == NULL && resample_open(0, 44100, source, &t) == NULL);
	puts("resample test passed");
	return 0;
}
