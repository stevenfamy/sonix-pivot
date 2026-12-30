#ifndef MOSAIC_H
#define MOSAIC_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The square that stands for a playlist: the sleeves of its first four records,
// or the first alone when it has fewer than four.

// `slot` is the first of four in the cover loader. Squares that share them have
// to be polled one after the other. Nothing is read before the first poll.
lv_obj_t *mosaic_create(lv_obj_t *parent, int size, const char *playlist, int slot);

// Asks for the sleeves and puts up those that have come. True while there are
// more to come.
bool mosaic_poll(lv_obj_t *mosaic);

// After a change to the playlist, or to its name.
void mosaic_refresh(lv_obj_t *mosaic, const char *playlist);

#endif
