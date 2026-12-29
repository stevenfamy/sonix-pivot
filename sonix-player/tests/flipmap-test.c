#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/shell/flipmap.c"

#define W 48
#define H 80

static uint16_t page[W * H], out[W * H + 1], other[W * H];
static flip_column_t columns[W];

static void turn(float radians, int level) {
	int shown = flip_turn_start(columns, W, H, radians, 0);
	for (int y = 0; y < H; y++) flip_turn_row(page, out + y * W, W, shown, level, columns);
}

static int lit_columns(int y) {
	int n = 0;
	for (int x = 0; x < W; x++) n += out[y * W + x] != 0;
	return n;
}

int main(void) {
	for (int i = 0; i < W * H; i++) page[i] = (uint16_t)(rand() | 1);
	out[W * H] = 0xbeef;

	// Flat: the page as it is.
	turn(0, FLIP_FULL);
	assert(!memcmp(out, page, sizeof page));

	// Turned: from the left edge, the same width on every row, and narrower the
	// further it goes, once the near edge is back inside the screen.
	int before = W;
	for (float a = 0.2f; a < 1.3f; a += 0.1f) {
		turn(a, FLIP_FULL);
		int now = lit_columns(0);
		assert(now <= before && now > 0 && out[0] && lit_columns(H - 1) == now);
		assert(out[(H / 2) * W] == page[(H / 2) * W + columns[0].column]); // the middle row stays level
		before = now;
	}
	assert(before < W / 2);
	// Begun further down, as when only a part of the screen is drawn: the same.
	turn(0.6f, 20);
	memcpy(other, out, sizeof other);
	memset(out, 1, sizeof other);
	int shown = flip_turn_start(columns, W, H, 0.6f, 33);
	for (int y = 33; y < H; y++) flip_turn_row(page, out + y * W, W, shown, 20, columns);
	assert(!memcmp(out + 33 * W, other + 33 * W, (H - 33) * W * sizeof(*out)));
	// The near edge is taller than the screen: its first row is not the page's.
	turn(0.8f, FLIP_FULL);
	assert(columns[lit_columns(0) - 1].step < 65536 * 9 / 10);
	// Edge on, and past it: nothing.
	turn(1.4f, FLIP_FULL);
	assert(lit_columns(0) == 0 && lit_columns(H / 2) == 0);
	turn(1.57f, FLIP_FULL);
	assert(lit_columns(H / 2) == 0);

	// Shading: the ends exactly, and no colour leaking into its neighbour.
	flip_shade(page, out, W * H, FLIP_FULL);
	assert(!memcmp(out, page, sizeof page));
	flip_shade(page, out, W * H, 0);
	assert(lit_columns(3) == 0);
	uint16_t red = 0xf800, green = 0x07e0, blue = 0x001f, white = 0xffff, got;
	for (int l = 1; l < FLIP_FULL; l++) {
		flip_shade(&red, &got, 1, l);
		assert(!(got & ~red));
		flip_shade(&green, &got, 1, l);
		assert(got && !(got & ~green)); // the only one of six bits
		flip_shade(&blue, &got, 1, l);
		assert(!(got & ~blue));
		flip_shade(&white, &got, 1, l);
		assert((got >> 11) == (got & 31)); // white stays grey
	}

	// Mixing: one picture, then the other.
	for (int i = 0; i < W * H; i++) other[i] = (uint16_t)rand();
	flip_mix(page, other, out, W * H, 0);
	assert(!memcmp(out, page, sizeof page));
	flip_mix(page, other, out, W * H, FLIP_FULL);
	assert(!memcmp(out, other, sizeof other));
	flip_mix(page, page, out, W * H, 13);
	assert(!memcmp(out, page, sizeof page));

	// Scaling: at its own size and place a part comes out as it went in, and
	// nothing round it is touched.
	flip_rect_t part = {5, 7, 20, 11};
	memset(out, 0, W * H * sizeof(*out));
	for (int y = 0; y < H; y++) flip_scale_row(page, out + y * W, W, y, part, 5, 7, 1, FLIP_FULL);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			bool in = x >= 5 && x < 25 && y >= 7 && y < 18;
			assert(out[y * W + x] == (in ? page[y * W + x] : 0));
		}
	}
	// Any size, anywhere, half off every edge: inside the picture.
	for (int i = 0; i < 20000; i++) {
		part.x = rand() % W;
		part.y = rand() % H;
		part.w = 1 + rand() % (W - part.x);
		part.h = 1 + rand() % (H - part.y);
		float x = (float)(rand() % 200) - 100 + (float)(rand() % 100) / 100;
		float y = (float)(rand() % 200) - 100 + (float)(rand() % 100) / 100;
		float scale = 0.3f + (float)(rand() % 300) / 100;
		for (int r = 0; r < H; r += 1 + rand() % 9) {
			flip_scale_row(page, out + r * W, W, r, part, x, y, scale, rand() % (FLIP_FULL + 1));
		}
	}
	assert(out[W * H] == 0xbeef);

	puts("flipmap: ok");
	return 0;
}
