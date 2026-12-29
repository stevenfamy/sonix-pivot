#include "flipmap.h"

#include <math.h>
#include <string.h>

// Red, green and blue of one pixel spread over 32 bits with room between them,
// so that all three are multiplied at once.
#define SPREAD 0x07e0f81fu
// Half a step in each, so that they are rounded: cut off instead, the shorter
// red and blue lose more than green and dark greys turn green.
#define HALF 0x02008010u

static inline uint32_t spread(uint16_t p) { return (p | (uint32_t)p << 16) & SPREAD; }
static inline uint16_t pack(uint32_t s) { return (uint16_t)(s | s >> 16); }

static inline uint32_t blend(uint32_t a, uint32_t b, uint32_t level) {
	return ((a * (FLIP_FULL - level) + b * level + HALF) >> 5) & SPREAD;
}

static inline uint16_t shaded(uint16_t p, uint32_t level) { return pack((spread(p) * level + HALF) >> 5 & SPREAD); }

void flip_shade(const uint16_t *src, uint16_t *dst, int n, int level) {
	if (level >= FLIP_FULL) {
		if (src != dst) memcpy(dst, src, (size_t)n * sizeof(*dst));
		return;
	}
	if (level <= 0) {
		memset(dst, 0, (size_t)n * sizeof(*dst));
		return;
	}
	for (int i = 0; i < n; i++) {
		dst[i] = src[i] ? shaded(src[i], (uint32_t)level) : 0;
	}
}

void flip_mix(const uint16_t *a, const uint16_t *b, uint16_t *dst, int n, int level) {
	if (level < 0) level = 0;
	if (level > FLIP_FULL) level = FLIP_FULL;
	for (int i = 0; i < n; i++) {
		dst[i] = a[i] == b[i] ? a[i] : pack(blend(spread(a[i]), spread(b[i]), (uint32_t)level));
	}
}

// How far the eye is from the page, in page widths.
#define EYE 2.35f

int flip_turn_start(flip_column_t *columns, int w, int h, float radians, int y) {
	float s = sinf(radians), c = cosf(radians);
	float eye = EYE * (float)w, cx = (float)w / 2, cy = (float)h / 2;
	int shown = 0;

	if (c * eye <= cx * s) return 0; // edge on, or the page shows its back
	for (int x = 0; x < w; x++) {
		float along = eye * ((float)x + 0.5f) / (c * eye + ((float)x + 0.5f - cx) * s);
		if (along >= (float)w) break;
		float down = 1 - along * s / eye; // rows of the page to a row of the screen
		columns[x].column = (int32_t)along;
		columns[x].step = (int32_t)(down * 65536);
		columns[x].at = (int32_t)((cy + (0.5f - cy) * down) * 65536) + y * columns[x].step;
		shown = x + 1;
	}
	return shown;
}

void flip_turn_row(const uint16_t *src, uint16_t *dst, int w, int shown, int level, flip_column_t *columns) {
	// Darkened on the way, not in a second pass over the row.
	if (level >= FLIP_FULL) {
		for (int x = 0; x < shown; x++) {
			dst[x] = src[(columns[x].at >> 16) * w + columns[x].column];
			columns[x].at += columns[x].step;
		}
	} else {
		for (int x = 0; x < shown; x++) {
			uint16_t p = src[(columns[x].at >> 16) * w + columns[x].column];
			columns[x].at += columns[x].step;
			dst[x] = p ? shaded(p, (uint32_t)level) : 0;
		}
	}
	memset(dst + shown, 0, (size_t)(w - shown) * sizeof(*dst));
}

void flip_scale_row(const uint16_t *src, uint16_t *dst, int w, int row, flip_rect_t from, float x, float y,
					float scale, int level) {
	if (from.w <= 0 || from.h <= 0 || scale <= 0 || level <= 0) return;
	if (row < (int)ceilf(y) || row >= (int)ceilf(y + (float)from.h * scale)) return;
	int x1 = (int)ceilf(x), x2 = (int)ceilf(x + (float)from.w * scale);
	if (x1 < 0) x1 = 0;
	if (x2 > w) x2 = w;
	uint32_t shade = level > FLIP_FULL ? FLIP_FULL : (uint32_t)level;
	int32_t step = (int32_t)(65536 / scale);

	// From the middle of one pixel to the middle of the other, and never past
	// the last row or column of the part taken.
	int32_t v = (int32_t)((((float)row + 0.5f - y) / scale - 0.5f) * 65536);
	if (v < 0) v = 0;
	if (v > (from.h - 1) << 16) v = (from.h - 1) << 16;
	const uint16_t *above = src + (from.y + (v >> 16)) * w + from.x;
	const uint16_t *below = (v >> 16) + 1 < from.h ? above + w : above;
	uint32_t fv = (uint32_t)(v >> 11) & 31;
	int32_t u = (int32_t)((((float)x1 + 0.5f - x) / scale - 0.5f) * 65536);
	for (int px = x1; px < x2; px++, u += step) {
		int32_t in = u < 0 ? 0 : u > (from.w - 1) << 16 ? (from.w - 1) << 16 : u;
		int i = in >> 16, j = i + 1 < from.w ? i + 1 : i;
		if (!(above[i] | above[j] | below[i] | below[j])) {
			dst[px] = 0; // most of a word on black
			continue;
		}
		uint32_t fu = (uint32_t)(in >> 11) & 31;
		uint32_t p = blend(blend(spread(above[i]), spread(above[j]), fu), blend(spread(below[i]), spread(below[j]), fu),
						   fv);
		dst[px] = pack((p * shade + HALF) >> 5 & SPREAD);
	}
}
