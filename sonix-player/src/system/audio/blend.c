#include "blend.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HOPS 100 // a second
#define SIDE_HOPS (BLEND_SIDE_SECS * HOPS)

// ---------------------------------------------------------------------------
// listening
// ---------------------------------------------------------------------------

bool blend_side_open(blend_side_t *s, double from, int rate) {
	memset(s, 0, sizeof(*s));
	s->band = calloc(SIDE_HOPS, sizeof(*s->band));
	s->from = from;
	// Every second or fourth frame of a high rate says as much about its level.
	s->step = rate >= 176400 ? 4 : rate >= 88200 ? 2 : 1;
	s->need = rate / s->step / HOPS;
	s->low_k = 1 - expf(-2 * (float)M_PI * 150 * s->step / rate);
	s->middle_k = 1 - expf(-2 * (float)M_PI * 2500 * s->step / rate);
	return s->band && s->need > 0;
}

void blend_side_close(blend_side_t *s) {
	free(s->band);
	s->band = NULL;
}

void blend_side_add(blend_side_t *s, const short *frames, int count, int channels) {
	int i = s->skip;
	for (; i < count && s->hops < SIDE_HOPS; i += s->step) {
		const short *f = frames + (size_t)i * channels;
		float x = (float)(f[0] + f[channels - 1]) * (0.5f / 32768);
		s->low += s->low_k * (x - s->low);
		s->middle += s->middle_k * (x - s->middle);
		float middle = s->middle - s->low, top = x - s->middle;
		s->sum[0] += s->low * s->low;
		s->sum[1] += middle * middle;
		s->sum[2] += top * top;
		if (++s->have == s->need) {
			for (int b = 0; b < 3; b++) {
				s->band[s->hops][b] = s->sum[b] / (float)s->need;
				s->sum[b] = 0;
			}
			s->have = 0;
			s->hops++;
		}
	}
	s->skip = i > count ? i - count : 0;
}

// The level in dB around a hop, over `wide` hops to either side.
static float level(const blend_side_t *s, int hop, int wide) {
	int from = hop - wide < 0 ? 0 : hop - wide, to = hop + wide >= s->hops ? s->hops - 1 : hop + wide;
	float sum = 1e-10f;
	for (int h = from; h <= to; h++) {
		sum += s->band[h][0] + s->band[h][1] + s->band[h][2];
	}
	return 10 * log10f(sum / (float)(to - from + 1));
}

static int by_value(const void *a, const void *b) {
	float x = *(const float *)a, y = *(const float *)b;
	return (x > y) - (x < y);
}

// How loud it is where it is loud; far below zero when it cannot be told.
static float loudness(const blend_side_t *s) {
	float *all = s->hops >= 5 * HOPS ? malloc((size_t)s->hops * sizeof(*all)) : NULL;
	if (!all) {
		return -100;
	}
	for (int h = 0; h < s->hops; h++) {
		all[h] = level(s, h, 2);
	}
	qsort(all, (size_t)s->hops, sizeof(*all), by_value);
	float loud = all[s->hops * 8 / 10];
	free(all);
	return loud;
}

// ---------------------------------------------------------------------------
// the beat
// ---------------------------------------------------------------------------

// How much of `rise` there is on the average on a grid.
static float on_grid(const float *rise, int from, int to, double period, double phase) {
	float sum = 0;
	int count = 0;
	for (double t = from + phase; t < to - 1; t += period, count++) {
		int i = (int)t;
		float part = (float)(t - i);
		sum += rise[i] + part * (rise[i + 1] - rise[i]);
	}
	return count ? sum / (float)count : 0;
}

// The best grid near a period.
static float best_grid(const float *rise, int from, int to, double *period, double *phase, double give) {
	double around = *period;
	float best = -1e9f;
	double step = around * 0.25 / (to - from); // a quarter of a hop at the far end
	for (double p = around * (1 - give); p <= around * (1 + give) + 1e-9; p += step) {
		for (double at = 0; at < p; at += 0.5) {
			float found = on_grid(rise, from, to, p, at);
			if (found > best) {
				best = found;
				*period = p;
				*phase = at;
			}
		}
	}
	return best;
}

#define LAGS 360

bool blend_beat(const blend_side_t *s, double *bpm, double *bar) {
	int n = s->hops;
	if (n < 15 * HOPS) {
		return false;
	}
	float *rise = calloc((size_t)n * 2, sizeof(*rise)), *bass = rise + n;
	if (!rise) {
		return false;
	}

	// Where each band gets louder. In dB, so a quiet hat counts as a loud drum
	// does, over a floor that keeps silence from counting at all.
	float mean = 0;
	for (int h = 1; h < n; h++) {
		for (int b = 0; b < 3; b++) {
			float up = log10f(s->band[h][b] + 1e-6f) - log10f(s->band[h - 1][b] + 1e-6f);
			rise[h] += up > 0 ? up : 0;
			if (b == 0) {
				bass[h] = up > 0 ? up : 0;
			}
		}
		mean += rise[h] / (float)n;
	}
	float spread = 0;
	for (int h = 0; h < n; h++) {
		rise[h] -= mean;
		spread += rise[h] * rise[h] / (float)n;
	}
	spread = sqrtf(spread);

	// The period it repeats itself with, 60 to 190 a minute, those around 120
	// a little ahead.
	static const int FROM = HOPS * 60 / 190, TO = HOPS * 60 / 60;
	float same[LAGS + 1] = {0};
	for (int lag = FROM; lag <= LAGS && lag < n; lag++) {
		for (int h = lag; h < n; h++) {
			same[lag] += rise[h] * rise[h - lag];
		}
		same[lag] /= (float)(n - lag);
	}
	double period = 0;
	float best = 0;
	for (double p = FROM; p <= TO; p += 0.1) {
		float sum = 0;
		int parts = 0;
		for (int k = 1; k <= 4 && p * k < LAGS; k++, parts++) {
			int i = (int)(p * k);
			sum += same[i] + (float)(p * k - i) * (same[i + 1] - same[i]);
		}
		double off = log2(HOPS * 60 / p / 120);
		sum = sum / (float)parts * expf((float)(-0.6 * off * off));
		if (sum > best) {
			best = sum;
			period = p;
		}
	}

	// It is only believed when the halves, each asked by itself, say the same.
	double phase = 0;
	bool sure = period > 0 && spread > 0.15f && best_grid(rise, 0, n, &period, &phase, 0.006) > 0.8f * spread;
	for (int half = 0; half < 2 && sure; half++) {
		int from = half * (n / 2);
		double p = period, at;
		sure = best_grid(rise, from, from + n / 2, &p, &at, 0.003) > 0.6f * spread;
		double middle = n / 4.0; // compared where both are at their surest
		double a = fmod(from + middle - phase, period) / period, b = fmod(middle - at, p) / p;
		double off = fabs(a - b);
		off = off > 0.5 ? 1 - off : off;
		sure = sure && off * period < 3.5;
	}

	// Of the four beats of a bar, the first has the most new bass. A guess, and
	// a wrong one is still on the beat.
	int first = 0;
	float most = -1;
	for (int k = 0; k < 4 && sure; k++) {
		float found = on_grid(bass, 0, n, period * 4, phase + k * period);
		if (found > most) {
			most = found;
			first = k;
		}
	}
	free(rise);
	*bpm = HOPS * 60 / period;
	*bar = (phase + first * period) / HOPS;
	return sure;
}

// ---------------------------------------------------------------------------
// where and how long
// ---------------------------------------------------------------------------

#define SHORTEST_SONG 20.0

static double least(double a, double b) { return a < b ? a : b; }

static double within(double v, double from, double to) { return v < from ? from : v > to ? to : v; }

bool blend_plan(const blend_side_t *out, double out_total, const blend_side_t *in, double in_total,
				blend_plan_t *plan) {
	memset(plan, 0, sizeof(*plan));
	float out_loud = loudness(out), in_loud = loudness(in);
	if (out_loud < -50 || in_loud < -50 || out_total < SHORTEST_SONG || in_total < SHORTEST_SONG) {
		return false;
	}

	// The last that is heard, and the last that is nearly at full level.
	float floor_db = fmaxf(-60, out_loud - 40);
	int end = out->hops - 1, full = end;
	while (end > 0 && level(out, end, 2) < floor_db) {
		end--;
	}
	for (full = end; full > 0 && level(out, full, 20) < out_loud - 10; full--) {
	}
	double out_end = out->from + (double)(end + 1) / HOPS, decay = (double)(end - full) / HOPS;

	// The first that is heard, and the first at that level.
	floor_db = fmaxf(-60, in_loud - 40);
	int start = 0, up;
	while (start < in->hops && level(in, start, 0) < floor_db) {
		start++;
	}
	for (up = start; up < in->hops && level(in, up, 20) < in_loud - 8; up++) {
	}
	double in_start = in->from + (double)start / HOPS, rise = (double)(up - start) / HOPS;
	double longest = least(12, least(out_total, in_total - in_start) / 4);

	double out_bpm, in_bpm, out_bar, in_bar;
	if (blend_beat(out, &out_bpm, &out_bar) && blend_beat(in, &in_bpm, &in_bar)) {
		// Half or twice as fast is the same to dance to.
		while (in_bpm > out_bpm * M_SQRT2) {
			in_bpm /= 2;
		}
		while (in_bpm < out_bpm / M_SQRT2) {
			in_bpm *= 2;
		}
		double apart = fabs(in_bpm / out_bpm - 1), out_beat = 60 / out_bpm, in_beat = 60 / in_bpm;
		int beats = 16 * out_beat < 10.5 ? 16 : 8;
		double secs = 2 * beats * 60 / (out_bpm + in_bpm);

		// The one that comes begins with the first beat that is all there, the
		// one that goes with the same beat of a bar, as late as it can.
		int of_bar = (int)ceil((in_start - 0.06 - in->from - in_bar) / in_beat);
		double in_at = in->from + in_bar + of_bar * in_beat;
		double from = out->from + out_bar + (((of_bar % 4) + 4) % 4) * out_beat;
		double bars = floor((out_end - decay / 2 - secs - from) / (4 * out_beat));
		if (apart <= BLEND_STRETCH && secs <= longest && bars >= 0 && in_at >= 0) {
			*plan = (blend_plan_t){
				.out_at = from + bars * 4 * out_beat,
				.in_at = in_at,
				.secs = secs,
				.hold = secs / 2,
				.rise = secs / 3,
				.beats = true,
				.out_bpm = out_bpm,
				.in_bpm = in_bpm,
				.swap_at = secs / 2,
				.stretch = apart > BLEND_BEND,
			};
			return true;
		}
	}

	bool cut = out_total - out_end < 0.15 && decay < 0.5; // in full sound to the last
	double secs;
	if (decay > 2) {
		secs = decay; // gone over while it fades
		plan->hold = secs / 2;
		plan->rise = secs / 3;
	} else if (cut) {
		secs = 4.5;
		plan->rise = 2.5;
	} else {
		secs = decay + 1.2; // it has an end of its own, and is left to it
		plan->hold = secs - 0.3;
		plan->rise = secs / 2;
	}
	if (rise > 2) { // comes up by itself, under what is left of the other
		double more = least(rise, 8) - secs;
		if (more > 0) {
			secs += more;
			plan->hold += cut ? 0 : more;
		}
		plan->rise = 0.2;
	}
	double fit = least(secs, longest) / secs;
	plan->secs = secs * fit;
	plan->hold *= fit;
	plan->rise = within(plan->rise, 0.05, plan->secs);
	plan->out_at = out_end - plan->secs;
	plan->in_at = in_start;
	return plan->out_at >= out->from;
}

// ---------------------------------------------------------------------------
// reading at another speed
// ---------------------------------------------------------------------------

#define BLOCK 256 // frames worked on at once
#define ROOM 8192 // frames of a song kept at hand
// Keeping the pitch: the song is read at its own speed and, whenever that is
// this far from where it should be, crossed over to a place nearby that goes on
// the same way. In milliseconds.
#define DRIFT_MS 8
#define CROSS_MS 12
#define SEARCH_MS 8

typedef struct {
	blend_read_t read;
	void *user;
	double speed_from, speed_to; // over the length of the blend
	double scale;				 // so that it ends on a frame
	float (*frames)[2];
	long base; // which frame of the song is the first at hand
	int have;
	bool ended;
	// Only while the pitch is kept: the frame read is the frame made plus this.
	long shift, next_shift;
	int cross; // how far the crossing is, 0 for none
	float bass[2][4]; // the filter, for either ear
} deck_t;

struct blend {
	blend_plan_t plan;
	int rate, drift, across, search;
	long total;	   // frames of it
	long made;	   // of those, worked out
	deck_t out, in;
	float bass_k[5]; // of the filter that takes the bass away
	float now[BLOCK][2], next[BLOCK][2];
	int now_count, next_count, given;
	float gain, need;
	long handed;
};

// Where a song is after so many frames of the blend, and past its end.
static double place(const blend_t *b, const deck_t *d, double at) {
	double in = least(at, (double)b->total);
	return d->scale * (d->speed_from * in + (d->speed_to - d->speed_from) * in * in / (2.0 * (double)b->total)) + at - in;
}

// Has the frames up to `to` at hand, and lets go of those before `from`.
static void keep(deck_t *d, long from, long to) {
	long drop = from - d->base;
	if (drop > 0) {
		if (drop > d->have) {
			drop = d->have;
		}
		memmove(d->frames, d->frames + drop, (size_t)(d->have - drop) * sizeof(*d->frames));
		d->have -= (int)drop;
		d->base += drop;
	}
	while (d->base + d->have < to && d->have < ROOM) {
		long want = to - d->base - d->have;
		want = want < ROOM - d->have ? want : ROOM - d->have;
		int got = d->ended ? 0 : d->read(d->user, d->frames[d->have], (int)want);
		if (got <= 0) {
			d->ended = true; // nothing but silence after it
			memset(d->frames[d->have], 0, (size_t)want * sizeof(*d->frames));
			got = (int)want;
		}
		d->have += got;
	}
}

static const float *frame(const deck_t *d, long at) {
	static const float none[2] = {0, 0};
	long i = at - d->base;
	return i >= 0 && i < d->have ? d->frames[i] : none;
}

// Pitch and all: between the frames, on a curve through the four around it.
static void read_bent(blend_t *b, deck_t *d, float (*dst)[2], int count) {
	double p = place(b, d, (double)b->made), end = place(b, d, (double)(b->made + count));
	double step = (end - p) / count;
	keep(d, (long)p - 1, (long)ceil(end) + (step == 1 && p == floor(p) ? 0 : 2));
	for (int i = 0; i < count; i++, p += step) {
		long at = (long)p;
		float t = (float)(p - (double)at);
		if (t < 1e-6f) {
			memcpy(dst[i], frame(d, at), sizeof(dst[i]));
			continue;
		}
		const float *x0 = frame(d, at - 1), *x1 = frame(d, at), *x2 = frame(d, at + 1), *x3 = frame(d, at + 2);
		for (int c = 0; c < 2; c++) {
			float a = 0.5f * (x2[c] - x0[c]), e = x0[c] - 2.5f * x1[c] + 2 * x2[c] - 0.5f * x3[c];
			float f = 0.5f * (x3[c] - x0[c]) + 1.5f * (x1[c] - x2[c]);
			dst[i][c] = ((f * t + e) * t + a) * t + x1[c];
		}
	}
}

// How alike the song goes on from two places.
static float alike(const blend_t *b, const deck_t *d, long one, long two, int step) {
	float same = 0, power = 1e-9f;
	for (int i = 0; i < b->across; i += step) {
		const float *x = frame(d, one + i), *y = frame(d, two + i);
		float mx = x[0] + x[1], my = y[0] + y[1];
		same += mx * my;
		power += my * my;
	}
	return same / sqrtf(power);
}

static void read_kept(blend_t *b, deck_t *d, float (*dst)[2], int count) {
	long last = lrint(place(b, d, (double)b->total)) - b->total; // where it has to be at the end
	for (int done = 0; done < count;) {
		long at = b->made + done;
		if (!d->cross) {
			long wanted = lrint(place(b, d, (double)at)) - at;
			bool ending = at >= b->total - b->across;
			if (ending ? d->shift != last : labs(wanted - d->shift) >= b->drift) {
				if (ending) {
					d->next_shift = last;
				} else {
					long low = at + wanted - b->search < 0 ? -at : wanted - b->search, high = wanted + b->search;
					keep(d, at + (d->shift < low ? d->shift : low), at + (d->shift > high ? d->shift : high) + b->across);
					float best = -1e9f;
					for (int pass = 0; pass < 2; pass++) {
						int step = pass ? 1 : 4;
						long from = pass ? d->next_shift - 3 : low, to = pass ? d->next_shift + 3 : high;
						for (long s = from < low ? low : from; s <= to && s <= high; s += step) {
							float found = alike(b, d, at + d->shift, at + s, step);
							if (found > best || (pass && s == from)) {
								best = found;
								d->next_shift = s;
							}
						}
					}
				}
				d->cross = 1;
			}
		}
		int run = count - done;
		if (d->cross) {
			int left = (int)(b->total - at < b->across + 1 - d->cross ? b->total - at : b->across + 1 - d->cross);
			run = run < left ? run : left;
			long low = d->shift < d->next_shift ? d->shift : d->next_shift, high = d->shift + d->next_shift - low;
			keep(d, at + low, at + high + run);
			for (int i = 0; i < run; i++) {
				const float *x = frame(d, at + i + d->shift), *y = frame(d, at + i + d->next_shift);
				float t = (float)(d->cross + i) / (float)b->across;
				dst[done + i][0] = x[0] + t * (y[0] - x[0]);
				dst[done + i][1] = x[1] + t * (y[1] - x[1]);
			}
			d->cross += run;
			if (d->cross > b->across) {
				d->cross = 0;
				d->shift = d->next_shift;
			}
		} else {
			int check = 32; // how far it has drifted
			long ending = b->total - b->across - at;
			run = run < check ? run : check;
			run = ending > 0 && ending < run ? (int)ending : run;
			keep(d, at + d->shift, at + d->shift + run);
			for (int i = 0; i < run; i++) {
				memcpy(dst[done + i], frame(d, at + i + d->shift), sizeof(dst[0]));
			}
		}
		done += run;
	}
}

// ---------------------------------------------------------------------------
// the mix
// ---------------------------------------------------------------------------

static float quarter(double t) { return (float)sin(within(t, 0, 1) * M_PI / 2); }

// One song's share: its gain, and how much of its bass is left.
static void put_in(blend_t *b, deck_t *d, float (*dst)[2], int count, bool coming) {
	float own[BLOCK][2];
	const blend_plan_t *p = &b->plan;
	(p->stretch ? read_kept : read_bent)(b, d, own, count);
	float gain[2], bass[2];
	for (int k = 0; k < 2; k++) {
		double t = (double)(b->made + k * count) / b->rate;
		gain[k] = coming ? quarter(t / p->rise) : quarter(1 - (t - p->hold) / fmax(p->secs - p->hold, 0.01));
		double swapped = p->beats ? within((t - p->swap_at) * p->out_bpm / 60 + 0.5, 0, 1) : coming;
		bass[k] = (float)(coming ? swapped : 1 - swapped);
	}
	for (int i = 0; i < count; i++) {
		float t = (float)i / (float)count, g = gain[0] + t * (gain[1] - gain[0]), low = bass[0] + t * (bass[1] - bass[0]);
		for (int c = 0; c < 2; c++) {
			float x = own[i][c];
			if (p->beats) {
				float *s = d->bass[c];
				float y = b->bass_k[0] * x + b->bass_k[1] * s[0] + b->bass_k[2] * s[1] - b->bass_k[3] * s[2] -
						  b->bass_k[4] * s[3];
				s[1] = s[0];
				s[0] = x;
				s[3] = s[2];
				s[2] = fabsf(y) < 1e-15f ? 0 : y;
				x = y + low * (x - y);
			}
			dst[i][c] += g * x;
		}
	}
}

// The block after the one being handed out, for the gain to be down in time.
static void work_ahead(blend_t *b) {
	memcpy(b->now, b->next, sizeof(b->now));
	b->now_count = b->next_count;
	b->given = 0;
	memset(b->next, 0, sizeof(b->next));
	long left = b->total - b->made;
	b->next_count = (int)within((double)left, 0, BLOCK);
	if (b->next_count > 0) {
		put_in(b, &b->out, b->next, b->next_count, false);
		put_in(b, &b->in, b->next, b->next_count, true);
		b->made += b->next_count;
	} else {
		// Over. What was read of the song that comes and not used yet.
		long from = lrint(place(b, &b->in, (double)b->made));
		keep(&b->in, from, from);
		b->next_count = b->in.ended ? 0 : b->in.have < BLOCK ? b->in.have : BLOCK;
		memcpy(b->next, b->in.frames, (size_t)b->next_count * sizeof(*b->next));
		b->made += b->next_count;
	}

	float peak = 0;
	for (int i = 0; i < b->next_count; i++) {
		peak = fmaxf(peak, fmaxf(fabsf(b->next[i][0]), fabsf(b->next[i][1])));
	}
	float need = peak > 0.99f ? 0.99f / peak : 1, end = need < b->need ? need : b->need;
	float slow = b->gain + (1 - b->gain) * 0.05f; // up again little by little
	end = end < slow ? end : slow;
	for (int i = 0; i < b->now_count; i++) {
		float g = b->gain + (end - b->gain) * (float)i / (float)b->now_count;
		b->now[i][0] *= g;
		b->now[i][1] *= g;
	}
	b->gain = end;
	b->need = need;
}

static void deck_open(deck_t *d, double speed_from, double speed_to, blend_read_t read, void *user) {
	d->speed_from = speed_from;
	d->speed_to = speed_to;
	d->scale = 1;
	d->read = read;
	d->user = user;
	d->frames = malloc(ROOM * sizeof(*d->frames));
}

blend_t *blend_open(const blend_plan_t *plan, int rate, blend_read_t read_out, void *out, blend_read_t read_in,
					void *in) {
	blend_t *b = calloc(1, sizeof(*b));
	if (!b) {
		return NULL;
	}
	b->plan = *plan;
	b->rate = rate;
	b->total = lrint(plan->secs * rate);
	b->drift = rate * DRIFT_MS / 1000;
	b->across = rate * CROSS_MS / 1000;
	b->search = rate * SEARCH_MS / 1000;
	double times = plan->beats ? plan->in_bpm / plan->out_bpm : 1;
	deck_open(&b->out, 1, times, read_out, out);
	deck_open(&b->in, 1 / times, 1, read_in, in);
	double end = place(b, &b->in, (double)b->total);
	if (!b->out.frames || !b->in.frames || b->total < BLOCK) {
		blend_close(b);
		return NULL;
	}
	b->in.scale = rint(end) / end;

	double w = 2 * M_PI * 180 / rate, q = sin(w) / (2 * M_SQRT1_2), a = 1 + q;
	b->bass_k[0] = (float)((1 + cos(w)) / 2 / a);
	b->bass_k[1] = (float)(-(1 + cos(w)) / a);
	b->bass_k[2] = b->bass_k[0];
	b->bass_k[3] = (float)(-2 * cos(w) / a);
	b->bass_k[4] = (float)((1 - q) / a);
	b->gain = b->need = 1;
	return b;
}

void blend_close(blend_t *b) {
	if (b) {
		free(b->out.frames);
		free(b->in.frames);
		free(b);
	}
}

int blend_pull(blend_t *b, float *dst, int frames) {
	int done = 0;
	while (done < frames) {
		if (b->given == b->now_count) {
			work_ahead(b);
			if (b->now_count == 0 && b->next_count == 0) {
				break;
			}
		}
		int run = b->now_count - b->given < frames - done ? b->now_count - b->given : frames - done;
		memcpy(dst + 2 * (size_t)done, b->now + b->given, (size_t)run * sizeof(*b->now));
		b->given += run;
		b->handed += run;
		done += run;
	}
	return done;
}

long blend_in_frames(const blend_t *b) { return lrint(place(b, &b->in, (double)b->handed)); }

static long set_back(blend_t *b, deck_t *d) {
	double at = place(b, d, (double)b->handed);
	long from = (long)at - (b->plan.stretch ? b->search : 1);
	from = from < 0 ? 0 : from;
	d->base = from;
	d->have = 0;
	d->ended = false;
	d->cross = 0;
	d->shift = lrint(at) - b->handed;
	memset(d->bass, 0, sizeof(d->bass));
	return from;
}

void blend_rewind(blend_t *b, int frames, long *out_frame, long *in_frame) {
	b->handed = b->handed > frames ? b->handed - frames : 0;
	b->made = b->handed;
	b->now_count = b->next_count = b->given = 0;
	b->gain = b->need = 1;
	*out_frame = set_back(b, &b->out);
	*in_frame = set_back(b, &b->in);
}
