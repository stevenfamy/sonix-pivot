#include "resample.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

// Between two rates the frames of the one fall on so many different places
// between those of the other, and for each there is a filter of its own: a sinc
// under a Kaiser window, worked out once. Its length goes by the lower rate.
#define TAPS 64
#define PLACES_MAX 640 // 44.1 to 192 kHz
#define BLOCK 256

struct resampler {
	resample_source_t source;
	void *user;
	int places, step; // frames of the new rate for so many of the old
	int taps;
	float *filter;
	float (*frames)[2]; // those at hand
	int have, room;
	int64_t base;  // which one of the source is the first
	int64_t whole; // where the next one made stands: this frame of the source,
	int place;	   // and so many places on
	int64_t end;   // of the source, -1 until it is found
};

static double bessel(double x) {
	double sum = 1, term = 1;
	for (int k = 1; k < 40; k++) {
		term *= x / 2 / k * (x / 2 / k);
		sum += term;
	}
	return sum;
}

static void make_filters(resampler_t *r, double cut) {
	const double beta = 8.96, half = r->taps / 2.0; // 90 dB
	for (int p = 0; p < r->places; p++) {
		float *f = r->filter + (size_t)p * (size_t)r->taps;
		double sum = 0;
		for (int pass = 0; pass < 2; pass++) {
			for (int k = 0; k < r->taps; k++) {
				double x = k - (half - 1) - (double)p / r->places, w = x / half, a = M_PI * 2 * cut * x;
				double v = (fabs(a) < 1e-9 ? 1 : sin(a) / a) * bessel(beta * sqrt(fmax(0, 1 - w * w)));
				if (pass) {
					f[k] = (float)(v / sum);
				} else {
					sum += v;
				}
			}
		}
	}
}

resampler_t *resample_open(int from, int to, resample_source_t source, void *user) {
	if (from <= 0 || to <= 0) {
		return NULL;
	}
	int a = from, b = to;
	while (b) {
		int rest = a % b;
		a = b;
		b = rest;
	}
	resampler_t *r = to / a <= PLACES_MAX && from / to < 8 ? calloc(1, sizeof(*r)) : NULL;
	if (!r) {
		return NULL;
	}
	r->source = source;
	r->user = user;
	r->places = to / a;
	r->step = from / a;
	double lower = to < from ? (double)to / from : 1;
	r->taps = (int)ceil(TAPS / lower / 4) * 4;
	r->room = r->taps + BLOCK;
	r->filter = malloc((size_t)r->places * (size_t)r->taps * sizeof(*r->filter));
	r->frames = malloc((size_t)r->room * sizeof(*r->frames));
	if (!r->filter || !r->frames) {
		resample_close(r);
		return NULL;
	}
	make_filters(r, 0.4975 * lower);
	resample_seek(r, 0);
	return r;
}

void resample_close(resampler_t *r) {
	if (r) {
		free(r->filter);
		free(r->frames);
		free(r);
	}
}

uint64_t resample_length(const resampler_t *r, uint64_t frames) {
	return (frames * (uint64_t)r->places + (uint64_t)r->step - 1) / (uint64_t)r->step;
}

uint64_t resample_seek(resampler_t *r, uint64_t frame) {
	uint64_t at = frame * (uint64_t)r->step;
	r->whole = (int64_t)(at / (uint64_t)r->places);
	r->place = (int)(at % (uint64_t)r->places);
	r->base = r->whole - (r->taps / 2 - 1);
	r->end = -1;
	// Before the first frame there is silence.
	r->have = r->base < 0 ? (int)-r->base : 0;
	memset(r->frames, 0, (size_t)r->have * sizeof(*r->frames));
	return (uint64_t)(r->base + r->have);
}

// Has the frames around the next one at hand.
static void fill(resampler_t *r) {
	int64_t first = r->whole - (r->taps / 2 - 1);
	int drop = (int)(first - r->base);
	if (drop + r->taps <= r->have) {
		return;
	}
	if (drop > r->have) {
		drop = r->have;
	}
	memmove(r->frames, r->frames + drop, (size_t)(r->have - drop) * sizeof(*r->frames));
	r->base += drop;
	r->have -= drop;
	while (r->have < r->taps) {
		int32_t raw[BLOCK * 2];
		int want = r->room - r->have < BLOCK ? r->room - r->have : BLOCK;
		int got = r->end < 0 ? (int)r->source(r->user, (uint64_t)want, raw) : 0;
		if (got <= 0) {
			if (r->end < 0) {
				r->end = r->base + r->have;
			}
			memset(r->frames[r->have], 0, (size_t)want * sizeof(*r->frames));
			got = want;
		} else {
			for (int i = 0; i < got; i++) {
				r->frames[r->have + i][0] = (float)raw[2 * i];
				r->frames[r->have + i][1] = (float)raw[2 * i + 1];
			}
		}
		r->have += got;
	}
}

static int32_t whole_number(float x) {
	return x >= 2147483520.0f ? 2147483520 : x <= -2147483648.0f ? INT32_MIN : (int32_t)x;
}

uint64_t resample_read(resampler_t *r, uint64_t frames, int32_t *dst) {
	uint64_t done = 0;
	for (; done < frames; done++) {
		fill(r);
		if (r->end >= 0 && r->whole >= r->end) {
			break;
		}
		const float *f = r->filter + (size_t)r->place * (size_t)r->taps;
		const float *x = r->frames[r->whole - (r->taps / 2 - 1) - r->base];
		// Two sums for either ear: one would wait for itself at every step.
		float a = 0, b = 0, c = 0, d = 0;
		for (int k = 0; k < r->taps; k += 2) {
			a += f[k] * x[2 * k];
			b += f[k] * x[2 * k + 1];
			c += f[k + 1] * x[2 * k + 2];
			d += f[k + 1] * x[2 * k + 3];
		}
		dst[2 * done] = whole_number(a + c);
		dst[2 * done + 1] = whole_number(b + d);
		r->place += r->step;
		while (r->place >= r->places) {
			r->place -= r->places;
			r->whole++;
		}
	}
	return done;
}
