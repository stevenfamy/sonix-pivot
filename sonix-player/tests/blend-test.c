// Where one song goes over into the next, and what comes out.
#include "src/system/audio/blend.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 44100

// A made-up song: what it is at a moment comes from its level and its beat.
typedef struct {
	int secs;
	double silent_from, silent_to; // nothing before and after
	double fade_from;			   // goes down from here to silent_to
	double rise_to;				   // comes up from silent_from to here
	double bpm, beat;			   // 0 for none; where a beat is
	double tone;
	short *frames;
} song_t;

static double uniform(void) { return rand() / (double)RAND_MAX * 2 - 1; }

static void make(song_t *s) {
	int n = s->secs * RATE;
	s->frames = malloc((size_t)n * 4);
	assert(s->frames);
	double low = 0;
	for (int i = 0; i < n; i++) {
		double t = (double)i / RATE, x = 0.2 * sin(2 * M_PI * s->tone * t), noise = uniform();
		low += 0.2 * (noise - low);
		x += 0.1 * low;
		if (s->bpm > 0) {
			double b = (t - s->beat) * s->bpm / 60, k = floor(b), f = (b - k) * 60 / s->bpm;
			int of_bar = (((int)k % 4) + 4) % 4;
			x += (of_bar == 0 ? 0.6 : of_bar == 2 ? 0.4 : 0) * exp(-f * 18) * sin(2 * M_PI * 55 * f);
			x += (of_bar & 1 ? 0.3 : 0) * exp(-f * 22) * noise;
			double e = fmod(b * 2 + 8, 1) * 30 / s->bpm;
			x += 0.08 * exp(-e * 60) * noise;
		}
		double gain = t < s->silent_from || t >= s->silent_to ? 0 : 1;
		if (s->fade_from > 0 && t > s->fade_from) gain *= pow(10, -2.5 * (t - s->fade_from) / (s->silent_to - s->fade_from));
		if (s->rise_to > 0 && t < s->rise_to) gain *= pow(10, -2 * (s->rise_to - t) / (s->rise_to - s->silent_from));
		int v = (int)(x * gain * 24000);
		s->frames[2 * i] = s->frames[2 * i + 1] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
}

static void listen_to(blend_side_t *side, const song_t *s, bool end) {
	double from = end && s->secs > BLEND_SIDE_SECS ? s->secs - BLEND_SIDE_SECS : 0;
	assert(blend_side_open(side, from, RATE));
	int at = (int)(from * RATE), left = s->secs * RATE - at;
	if (left > BLEND_SIDE_SECS * RATE) left = BLEND_SIDE_SECS * RATE;
	while (left > 0) { // in pieces of any size
		int n = left < 1000 ? left : 1000;
		blend_side_add(side, s->frames + 2 * at, n, 2);
		at += n;
		left -= n;
	}
}

static bool planned(song_t *a, song_t *b, blend_plan_t *plan) {
	make(a);
	make(b);
	blend_side_t out, in;
	listen_to(&out, a, true);
	listen_to(&in, b, false);
	bool ok = blend_plan(&out, a->secs, &in, b->secs, plan);
	blend_side_close(&out);
	blend_side_close(&in);
	if (ok) {
		printf("  out %.2f in %.2f secs %.2f hold %.2f rise %.2f%s", plan->out_at, plan->in_at, plan->secs, plan->hold,
			   plan->rise, plan->beats ? "" : "\n");
		if (plan->beats) {
			printf(" beats %.2f > %.2f swap %.2f%s\n", plan->out_bpm, plan->in_bpm, plan->swap_at,
				   plan->stretch ? " stretched" : "");
		}
		assert(plan->out_at >= 0 && plan->out_at + plan->secs <= a->secs + 0.05);
		assert(plan->in_at >= 0 && plan->secs > 0 && plan->hold <= plan->secs && plan->rise <= plan->secs);
	}
	return ok;
}

typedef struct {
	const song_t *song;
	int at;
} reader_t;

static int read_song(void *user, float *dst, int frames) {
	reader_t *r = user;
	int left = r->song->secs * RATE - r->at;
	frames = frames < left ? frames : left;
	for (int i = 0; i < 2 * frames; i++) dst[i] = r->song->frames[2 * r->at + i] / 32768.0f;
	r->at += frames;
	return frames;
}

static blend_t *start(const blend_plan_t *plan, const song_t *a, const song_t *b, reader_t *out, reader_t *in) {
	*out = (reader_t){a, (int)lrint(plan->out_at * RATE)};
	*in = (reader_t){b, (int)lrint(plan->in_at * RATE)};
	blend_t *mix = blend_open(plan, RATE, read_song, out, read_song, in);
	assert(mix);
	return mix;
}

// All of it, in pieces of a size.
static float *render(const blend_plan_t *plan, const song_t *a, const song_t *b, int piece, int *count, int *in_left) {
	reader_t out, in;
	blend_t *mix = start(plan, a, b, &out, &in);
	int room = (int)(plan->secs * RATE) + RATE, n = 0, got;
	float *all = malloc(sizeof(float) * 2 * (size_t)room);
	while ((got = blend_pull(mix, all + 2 * n, piece)) > 0) {
		n += got;
		assert(n <= room - piece);
	}
	for (int i = 0; i < 2 * n; i++) assert(fabsf(all[i]) <= 1.0f);
	assert(abs(n - (int)(plan->secs * RATE)) <= RATE / 20);
	*in_left = (int)lrint(plan->in_at * RATE) + (int)blend_in_frames(mix);
	assert(in.at == *in_left); // nothing read that was not used
	blend_close(mix);
	*count = n;
	return all;
}

// No click: no step from one frame to the next beyond what the songs have.
static float worst_step(const float *x, int n) {
	float worst = 0;
	for (int i = 1; i < n; i++) worst = fmaxf(worst, fabsf(x[2 * i] - x[2 * i - 2]));
	return worst;
}

static float song_step(const song_t *s) {
	int worst = 0;
	for (int i = 2; i < 2 * s->secs * RATE; i++) worst = abs(s->frames[i] - s->frames[i - 2]) > worst ? abs(s->frames[i] - s->frames[i - 2]) : worst;
	return (float)worst / 32768;
}

static void check_ends(void) {
	blend_plan_t p;
	// Silence at both ends is skipped, whatever the songs are.
	song_t a = {.secs = 60, .silent_to = 52, .tone = 220}, b = {.secs = 60, .silent_from = 3, .silent_to = 60, .tone = 330};
	assert(planned(&a, &b, &p) && !p.beats);
	assert(fabs(p.out_at + p.secs - 52) < 0.6 && fabs(p.in_at - 3) < 0.1);
	assert(p.secs >= 1 && p.secs <= 3); // it stops: soon after, the next
	int n, left;
	float *x = render(&p, &a, &b, 4000, &n, &left);
	assert(worst_step(x, n) < 0.25f);
	free(x);

	// One that fades out is gone over while it does.
	song_t fading = {.secs = 60, .fade_from = 46, .silent_to = 58, .tone = 220};
	assert(planned(&fading, &b, &p));
	assert(p.secs >= 4 && p.secs <= 10 && p.out_at > 46);
	// One that comes up slowly begins under the end of the other.
	song_t slow = {.secs = 60, .silent_from = 1, .rise_to = 9, .silent_to = 60, .tone = 330};
	double hard = 0;
	assert(planned(&a, &slow, &p));
	hard = p.secs;
	assert(hard >= 4 && p.rise < 1);
	// Cut off in full sound, as a loop is.
	song_t loop = {.secs = 60, .silent_to = 60, .tone = 220};
	assert(planned(&loop, &b, &p) && p.secs >= 3 && p.secs <= 6);

	// Nothing to go on.
	song_t silent = {.secs = 40, .silent_to = 0, .tone = 220}, brief = {.secs = 6, .silent_to = 6, .tone = 220};
	assert(!planned(&silent, &b, &p) && !planned(&a, &silent, &p));
	assert(!planned(&brief, &b, &p) && !planned(&a, &brief, &p));
}

static void check_beat(void) {
	int found = 0, all = 0;
	for (double bpm = 72; bpm < 176; bpm += 7.3) {
		song_t s = {.secs = 40, .silent_to = 40, .bpm = bpm, .beat = 0.31, .tone = 110};
		make(&s);
		blend_side_t side;
		listen_to(&side, &s, true);
		double got, bar;
		all++;
		if (blend_beat(&side, &got, &bar)) {
			// Twice or half of it is the same beat to dance to.
			double times = got / bpm;
			assert(fabs(times - 1) < 0.003 || fabs(times - 2) < 0.006 || fabs(times - 0.5) < 0.002);
			double beat = 60 / fmax(bpm, got), off = fmod(side.from + bar - s.beat, beat);
			off = off > beat / 2 ? off - beat : off < -beat / 2 ? off + beat : off;
			assert(fabs(off) < 0.025);
			found++;
		}
		blend_side_close(&side);
		free(s.frames);
	}
	printf("  beat found in %d of %d\n", found, all);
	assert(found >= all * 3 / 4);

	// None of these has one.
	double tones[] = {220, 440, 437};
	for (int i = 0; i < 3; i++) {
		song_t hum = {.secs = 40, .silent_to = 40, .tone = tones[i]};
		make(&hum);
		for (int k = 0; k < 2 * 40 * RATE; k++) { // and nothing else
			hum.frames[k] = (short)(8000 * sin(2 * M_PI * tones[i] * (k / 2) / RATE));
		}
		blend_side_t side;
		listen_to(&side, &hum, true);
		double bpm, bar;
		assert(!blend_beat(&side, &bpm, &bar));
		blend_side_close(&side);
		free(hum.frames);
	}
}

// How far the beats of the two are apart, at most, in seconds.
static double apart(const blend_plan_t *p, const song_t *a, const song_t *b) {
	double worst = 0, a_times = a->bpm / p->out_bpm, b_times = b->bpm / p->in_bpm;
	for (double t = 0; t < p->secs; t += 0.5) {
		double done = p->out_bpm / 60 * t + (p->in_bpm - p->out_bpm) / 60 * t * t / (2 * p->secs);
		double in_out = (p->out_at + done * 60 / p->out_bpm - a->beat) * a->bpm / 60 / a_times;
		double in_in = (p->in_at + done * 60 / p->in_bpm - b->beat) * b->bpm / 60 / b_times;
		double finest = 1 / fmax(1, fmax(a_times, b_times)), off = (in_out - in_in) / finest;
		worst = fmax(worst, fabs(off - rint(off)) * finest * 60 / p->in_bpm);
	}
	return worst;
}

static void check_beats(double from, double to, bool stretch) {
	song_t a = {.secs = 60, .silent_to = 60, .bpm = from, .beat = 0.13, .tone = 110};
	song_t b = {.secs = 60, .silent_from = 0.4, .silent_to = 60, .bpm = to, .beat = 0.6, .tone = 110};
	blend_plan_t p;
	assert(planned(&a, &b, &p) && p.beats && p.stretch == stretch);
	assert(p.secs > 5 && p.secs < 13 && p.swap_at > p.secs / 4 && p.swap_at < p.secs * 3 / 4);
	double off = apart(&p, &a, &b);
	printf("  %.0f into %.0f: beats at most %.0f ms apart\n", from, to, off * 1000);
	assert(off < 0.03);
	int n, left, n2, left2;
	float *x = render(&p, &a, &b, 4000, &n, &left), *y = render(&p, &a, &b, 777, &n2, &left2);
	assert(n == n2 && left == left2);
	for (int i = 0; i < 2 * n; i++) assert(fabsf(x[i] - y[i]) < 0.02f);
	// At its end it is the second song alone, frame for frame, and nowhere is
	// there a step the two songs do not have themselves (their snares are noise).
	float most = song_step(&a) + song_step(&b), step = worst_step(x, n);
	printf("  worst step %.2f of %.2f, end %.3f for %.3f\n", step, most, x[2 * n - 2], b.frames[2 * left - 2] / 32768.0f);
	assert(step < most && fabsf(x[2 * n - 2] - b.frames[2 * left - 2] / 32768.0f) < 0.03f);
	free(x);
	free(y);
}

// A pause throws away what was not heard yet: it comes again, the same.
static void check_rewind(void) {
	song_t a = {.secs = 60, .silent_to = 60, .bpm = 120, .beat = 0.13, .tone = 110};
	song_t b = {.secs = 60, .silent_to = 60, .bpm = 122, .beat = 0.2, .tone = 110};
	blend_plan_t p;
	assert(planned(&a, &b, &p) && p.beats);
	reader_t out, in;
	blend_t *mix = start(&p, &a, &b, &out, &in);
	static float x[2 * RATE * 3], again[2 * RATE];
	assert(blend_pull(mix, x, RATE * 3) == RATE * 3);
	long out_frame, in_frame;
	blend_rewind(mix, RATE, &out_frame, &in_frame);
	out.at = (int)lrint(p.out_at * RATE) + (int)out_frame;
	in.at = (int)lrint(p.in_at * RATE) + (int)in_frame;
	assert(blend_pull(mix, again, RATE) == RATE);
	double worst = 0;
	for (int i = 2000; i < 2 * RATE; i++) worst = fmax(worst, fabs(again[i] - x[2 * RATE * 2 + i]));
	assert(worst < 0.02);
	blend_rewind(mix, RATE * 60, &out_frame, &in_frame); // more than there was
	assert(out_frame == 0 && in_frame == 0);
	blend_close(mix);
}

// Two songs at full level at once.
static void check_loud(void) {
	song_t a = {.secs = 60, .silent_to = 60, .tone = 220}, b = {.secs = 60, .silent_to = 60, .tone = 220};
	blend_plan_t p;
	assert(planned(&a, &b, &p));
	for (int i = 0; i < 2 * 60 * RATE; i++) {
		a.frames[i] = b.frames[i] = (short)(32000 * sin(2 * M_PI * 220 * (i / 2) / RATE));
	}
	int n, left;
	float *x = render(&p, &a, &b, 4000, &n, &left);
	assert(worst_step(x, n) < 0.1f); // held down, not cut off
	free(x);
}

static void check_rates(void) {
	assert(blend_rates_fit(48000, 48000, 48000, true));	  // nothing to convert
	assert(blend_rates_fit(44100, 96000, 44100, false));  // the one that comes is
	assert(blend_rates_fit(96000, 44100, 44100, true));	  // back to the output's own
	assert(!blend_rates_fit(96000, 96000, 44100, false)); // not two in a row
	assert(!blend_rates_fit(44100, 96000, 44100, true));  // an album without gaps
	assert(!blend_rates_fit(22050, 44100, 22050, false)); // an old recording first
	assert(blend_rates_fit(32000, 22050, 32000, false));
	assert(!blend_rates_fit(44100, 384000, 44100, false));
}

int main(void) {
	srand(1);
	check_rates();
	check_ends();
	check_beat();
	check_beats(120, 120, false);
	check_beats(120, 123, false);
	check_beats(128, 125, false);
	check_beats(100, 106, true);
	check_beats(90, 176, false); // twice as fast is the same beat
	check_rewind();
	check_loud();
	puts("PASS: blend: silence, stops, fades, slow starts, beat, laid on each other, rewound, never too loud");
	return 0;
}
