#ifndef GUI_FLIPMAP_H
#define GUI_FLIPMAP_H

#include <stdint.h>

// The pixel loops behind the Metro theme's page motion (pageflip.c). RGB565,
// rows with no padding. No LVGL here, so they can be tested on their own
// (tools/test-flipmap.sh).

// Every level runs from 0 (black, or all of the first picture) to this.
#define FLIP_FULL 32

// A picture of w x h turned by `radians` about its left edge, the right one
// coming towards the viewer: 0 is flat, and from about 1.36 on there is
// nothing left to see. Set up once for every frame, from the row `y`, and then
// drawn row by row from there down. `columns` holds w.
typedef struct {
	int32_t at, step; // where in the picture's height this row is, and the next one after it
	int32_t column;
} flip_column_t;

// How many columns the page covers; the rest of each row is black.
int flip_turn_start(flip_column_t *columns, int w, int h, float radians, int y);
void flip_turn_row(const uint16_t *src, uint16_t *dst, int w, int shown, int level, flip_column_t *columns);

// `n` pixels of `src` darkened to `level`. `src` may be `dst`.
void flip_shade(const uint16_t *src, uint16_t *dst, int n, int level);

// `n` pixels on the way from `a` to `b`. Either may be `dst`.
void flip_mix(const uint16_t *a, const uint16_t *b, uint16_t *dst, int n, int level);

typedef struct {
	int x, y, w, h;
} flip_rect_t;

// Row `row` of the part `from` of a w pixels wide picture, `scale` times its size
// with its top left corner at x, y of the screen (as wide), smoothed and cut at
// the edges. Where the part is not, the row stays as it was.
void flip_scale_row(const uint16_t *src, uint16_t *dst, int w, int row, flip_rect_t from, float x, float y,
					float scale, int level);

#endif
