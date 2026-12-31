#include "crossover.h"

#include "src/system/audio/blend.h"
#include "src/system/core/utils.h"
#include "src/system/decode/growfile.h"
#include "src/system/library/metadata.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
	char out[512], in[512];
	replaygain_mode_t gain;
	bool runs_on; // `in`, into the song after it
	int rate;	  // of the output, 0 until crossover_due() has told
} pair_t;

typedef struct {
	pair_t pair;
	blend_plan_t plan;
	int rate, in_rate, in_bits, in_gain_q15;
	int64_t out_frame, in_frame;
	decoder_t *in; // the song that comes, standing at in_frame
} ready_t;

// Held for no longer than a copy: the playback thread waits for it.
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pair_t wanted; // empty for nothing
static bool fresh;	  // and not looked at yet
static ready_t ready; // empty for no plan

// ---------------------------------------------------------------------------
// planning
// ---------------------------------------------------------------------------

static bool same_pair(const pair_t *a, const pair_t *b) {
	return strcmp(a->out, b->out) == 0 && strcmp(a->in, b->in) == 0 && a->gain == b->gain && a->runs_on == b->runs_on &&
		   a->rate == b->rate;
}

static bool still_wanted(const pair_t *pair) {
	pthread_mutex_lock(&lock);
	bool yes = same_pair(&wanted, pair);
	pthread_mutex_unlock(&lock);
	return yes;
}

static decoder_t *open_song(const char *path) {
	decode_format_t format = growfile_is_growing(path) ? DECODE_FORMAT_UNKNOWN : decode_detect_format(path);
	decoder_t *dec = format == DECODE_FORMAT_UNKNOWN ? NULL : decoder_open(path, format);
	if (dec && (decoder_channels(dec) != 2 || decoder_passthrough(dec) || decoder_total_pcm_frames(dec) == 0)) {
		decoder_close(dec);
		dec = NULL;
	}
	return dec;
}

// The plan and the song opened for it, taken away. `lock` is held; the song is
// closed, or used, after it.
static ready_t take_ready(void) {
	ready_t taken = ready;
	memset(&ready, 0, sizeof(ready));
	return taken;
}

#define LISTEN_FRAMES 4096

static bool listen_to(const pair_t *pair, decoder_t *dec, blend_side_t *side, bool end) {
	int rate = decoder_sample_rate(dec);
	int64_t total = (int64_t)decoder_total_pcm_frames(dec), left = (int64_t)BLEND_SIDE_SECS * rate;
	int64_t from = end && total > left ? total - left : 0;
	short *frames = malloc(LISTEN_FRAMES * 2 * sizeof(*frames));
	bool ok = frames && blend_side_open(side, (double)from / rate, rate) &&
			  (from == 0 || decoder_seek_to_frame(dec, (uint64_t)from));
	while (ok && left > 0) {
		uint64_t got = decoder_read_pcm_frames_s16(dec, left < LISTEN_FRAMES ? (uint64_t)left : LISTEN_FRAMES, frames);
		if (got == 0) {
			break;
		}
		blend_side_add(side, frames, (int)got, 2);
		left -= (int64_t)got;
		ok = still_wanted(pair);
	}
	free(frames);
	return ok;
}

// The song that comes, read up to where it comes in. Here and not when it is
// due: the playback thread has no time to open a file, and an MP3 is read from
// end to end before the first seek in it. Read and not sought for the same
// reason, and because it is exact.
static decoder_t *open_at(const pair_t *pair, int64_t frame) {
	decoder_t *dec = open_song(pair->in);
	short *frames = malloc(LISTEN_FRAMES * 2 * sizeof(*frames));
	bool ok = dec && frames && (decoder_sample_rate(dec) == pair->rate || decoder_convert(dec, pair->rate));
	while (ok && frame > 0) {
		uint64_t got =
			decoder_read_pcm_frames_s16(dec, frame < LISTEN_FRAMES ? (uint64_t)frame : LISTEN_FRAMES, frames);
		frame -= (int64_t)got;
		ok = got > 0 && still_wanted(pair);
	}
	free(frames);
	if (!ok) {
		decoder_close(dec);
		dec = NULL;
	}
	return dec;
}

static bool plan_pair(const pair_t *pair, ready_t *plan) {
	decoder_t *out = open_song(pair->out), *in = out ? open_song(pair->in) : NULL;
	int out_rate = out ? decoder_sample_rate(out) : 0, in_rate = in ? decoder_sample_rate(in) : 0, rate = pair->rate;
	blend_side_t end = {0}, start = {0};
	bool ok = in && blend_rates_fit(out_rate, in_rate, rate, pair->runs_on) &&
			  listen_to(pair, out, &end, true) && listen_to(pair, in, &start, false) &&
			  blend_plan(&end, (double)decoder_total_pcm_frames(out) / out_rate, &start,
						 (double)decoder_total_pcm_frames(in) / in_rate, &plan->plan);
	// ponytail: keeping the pitch costs four times as much at twice the rate, too
	// much above 96 kHz; search in every other frame there if it is ever missed.
	ok = ok && !(plan->plan.stretch && rate > 96000);
	if (ok) {
		song_metadata_t *tags = calloc(1, sizeof(*tags));
		if (tags) {
			metadata_read(pair->in, tags);
		}
		plan->pair = *pair;
		plan->rate = rate;
		plan->in_rate = in_rate;
		plan->in_bits = decoder_source_bits(in);
		plan->in_gain_q15 = replaygain_gain_q15(tags, pair->gain);
		plan->out_frame = llrint(plan->plan.out_at * rate);
		plan->in_frame = llrint(plan->plan.in_at * rate);
		free(tags);
	}
	blend_side_close(&end);
	blend_side_close(&start);
	decoder_close(out);
	decoder_close(in);
	plan->in = ok ? open_at(pair, plan->in_frame) : NULL;
	return plan->in != NULL;
}

static void *worker_main(void *arg) {
	(void)arg;
	thread_be_low_priority("crossover");
	for (;;) {
		pthread_mutex_lock(&lock);
		while (!fresh) {
			pthread_cond_wait(&wake, &lock);
		}
		fresh = false;
		pair_t pair = wanted;
		pthread_mutex_unlock(&lock);
		if (!pair.out[0] || !pair.rate) {
			continue;
		}

		struct timespec a, b;
		clock_gettime(CLOCK_MONOTONIC, &a);
		ready_t plan = {0};
		bool ok = plan_pair(&pair, &plan);
		clock_gettime(CLOCK_MONOTONIC, &b);
		long ms = (long)(b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;

		pthread_mutex_lock(&lock);
		bool current = same_pair(&wanted, &pair);
		ready_t old = {0};
		if (current && ok) {
			old = take_ready();
			ready = plan;
		}
		pthread_mutex_unlock(&lock);
		decoder_close(old.in);
		if (!current) {
			decoder_close(plan.in);
		}
		if (current && ok) {
			const blend_plan_t *p = &plan.plan;
			fprintf(stderr, "crossover: at %.1f s for %.1f s into '%s' from %.1f s, %s %.1f > %.1f a minute%s, %d > %d Hz (%ld ms)\n",
					p->out_at, p->secs, pair.in, p->in_at, p->beats ? "beats" : "no beats", p->out_bpm, p->in_bpm,
					p->stretch ? ", pitch kept" : "", plan.in_rate, plan.rate, ms);
		} else if (current) {
			fprintf(stderr, "crossover: none into '%s' (%ld ms)\n", pair.in, ms);
		}
	}
	return NULL;
}

void crossover_want(const char *out, const char *in, bool runs_on, replaygain_mode_t gain) {
	pair_t pair = {.gain = gain, .runs_on = runs_on};
	if (out && in && strlen(out) < sizeof(pair.out) && strlen(in) < sizeof(pair.in)) {
		snprintf(pair.out, sizeof(pair.out), "%s", out);
		snprintf(pair.in, sizeof(pair.in), "%s", in);
	} else {
		pair = (pair_t){.gain = REPLAYGAIN_OFF};
	}
	static bool started; // the interface's thread only
	pthread_mutex_lock(&lock);
	pair.rate = wanted.rate;
	bool changed = !same_pair(&wanted, &pair);
	ready_t old = {0};
	if (changed) {
		pair.rate = 0;
		wanted = pair;
		fresh = true;
		old = take_ready();
		pthread_cond_signal(&wake);
	}
	pthread_mutex_unlock(&lock);
	decoder_close(old.in);

	if (changed && pair.out[0] && !started) {
		pthread_t thread;
		started = pthread_create(&thread, NULL, worker_main, NULL) == 0;
		if (started) {
			pthread_detach(thread);
		}
	}
}

// ---------------------------------------------------------------------------
// playing
// ---------------------------------------------------------------------------

typedef struct {
	decoder_t *dec;
	float scale;
} voice_t;

struct crossover {
	ready_t plan;
	voice_t out, in;
	blend_t *blend;
	int64_t given;
};

int64_t crossover_due(const char *path, int rate, int bits) {
	pthread_mutex_lock(&lock);
	if (wanted.out[0] && wanted.rate != rate && strcmp(wanted.out, path) == 0) {
		wanted.rate = rate;
		fresh = true;
		pthread_cond_signal(&wake);
	}
	int64_t at = strcmp(ready.pair.out, path) == 0 && ready.rate == rate && (bits == 32 || ready.in_bits <= 16)
					 ? ready.out_frame
					 : -1;
	pthread_mutex_unlock(&lock);
	return at;
}

#define BLOCK 256

static int read_voice(void *user, float *dst, int frames) {
	voice_t *v = user;
	int32_t raw[BLOCK * 2];
	int done = 0;
	while (done < frames) {
		int got = (int)decoder_read_pcm_frames_s32(v->dec, (uint64_t)(frames - done < BLOCK ? frames - done : BLOCK), raw);
		if (got <= 0) {
			break;
		}
		for (int i = 0; i < 2 * got; i++) {
			dst[2 * done + i] = (float)raw[i] * v->scale;
		}
		done += got;
	}
	return done;
}

crossover_t *crossover_begin(const char *path, decoder_t *out, int out_gain_q15) {
	crossover_t *c = calloc(1, sizeof(*c));
	if (!c) {
		return NULL;
	}
	pthread_mutex_lock(&lock);
	if (strcmp(ready.pair.out, path) == 0) { // still, a moment after crossover_due()
		c->plan = take_ready();
	}
	pthread_mutex_unlock(&lock);
	const float unit = 1.0f / (32768.0f * 2147483648.0f);
	c->out = (voice_t){out, (float)out_gain_q15 * unit};
	c->in = (voice_t){c->plan.in, (float)c->plan.in_gain_q15 * unit};
	if (c->in.dec) {
		c->blend = blend_open(&c->plan.plan, c->plan.rate, read_voice, &c->out, read_voice, &c->in);
	}
	if (!c->blend) {
		fprintf(stderr, "crossover: '%s' could not be begun\n", c->plan.pair.in);
		crossover_close(c, out);
		return NULL;
	}
	fprintf(stderr, "crossover: '%s' comes in\n", c->plan.pair.in);
	return c;
}

uint64_t crossover_read(crossover_t *c, void *dst, uint64_t frames, int bits) {
	uint64_t done = 0;
	while (done < frames) {
		float both[BLOCK * 2];
		int got = blend_pull(c->blend, both, frames - done < BLOCK ? (int)(frames - done) : BLOCK);
		if (got == 0) {
			break;
		}
		for (int i = 0; i < 2 * got; i++) {
			if (bits == 32) {
				((int32_t *)dst)[2 * done + (uint64_t)i] = (int32_t)(both[i] * 2147483520.0f);
			} else {
				((short *)dst)[2 * done + (uint64_t)i] = (short)lrintf(both[i] * 32767.0f);
			}
		}
		done += (uint64_t)got;
	}
	c->given += (int64_t)done;
	return done;
}

bool crossover_halfway(const crossover_t *c) { return (double)c->given >= c->plan.plan.secs / 2 * c->plan.rate; }

const char *crossover_next(const crossover_t *c) { return c->plan.pair.in; }

decoder_t *crossover_decoder(crossover_t *c) { return c->in.dec; }

int64_t crossover_position(const crossover_t *c) { return c->plan.in_frame + blend_in_frames(c->blend); }

double crossover_seconds(const crossover_t *c) { return (double)crossover_position(c) / c->plan.rate; }

bool crossover_rewind(crossover_t *c, int64_t frames) {
	if (frames > c->given) {
		return false;
	}
	long out_frame, in_frame;
	blend_rewind(c->blend, (int)frames, &out_frame, &in_frame);
	c->given -= frames;
	return decoder_seek_to_frame(c->out.dec, (uint64_t)(c->plan.out_frame + out_frame)) &&
		   decoder_seek_to_frame(c->in.dec, (uint64_t)(c->plan.in_frame + in_frame));
}

void crossover_close(crossover_t *c, const decoder_t *keep) {
	if (!c) {
		return;
	}
	if (keep && keep == c->out.dec) {
		// The first plays on alone, after a seek or a pause right where the
		// other came in: it will get to that place again.
		pthread_mutex_lock(&lock);
		fresh = true;
		pthread_cond_signal(&wake);
		pthread_mutex_unlock(&lock);
	}
	blend_close(c->blend);
	if (c->out.dec != keep) {
		decoder_close(c->out.dec);
	}
	if (c->in.dec != keep) {
		decoder_close(c->in.dec);
	}
	free(c);
}
