#ifndef AZINDEX_H
#define AZINDEX_H

#include <stdbool.h>

#include "src/system/library/library.h"

#include "lvgl/lvgl.h"

// The letters of a long sorted list. While it scrolls, a square at its top right
// shows the letter it has got to, and goes again a moment after it stops. A tap
// on the square puts all the letters over the list, the ones with rows in the
// accent colour, and a tap on one of those goes to its first row.
//
// The letters are the library's buckets: '#', A to Z, and one for everything
// past Z. The owner says where each starts with azindex_set_rows(), and calls
// azindex_flash() from its scroll handler.

typedef struct azindex azindex_t;

// For the scrolling object `list`, once its rows are built. `jump` scrolls it to
// the first row of a bucket.
azindex_t *azindex_create(lv_obj_t *list, void (*jump)(void *user, int bucket), void *user);

// Where each bucket's rows start, -1 for a bucket with none. A list shorter than
// AZINDEX_MIN_ROWS, or `first` NULL, has no letters. The ones that are open are
// drawn again, or closed when the list has none any more.
#define AZINDEX_MIN_ROWS 30
void azindex_set_rows(azindex_t *ix, const int first[LIBRARY_INDEX_BUCKETS], int count);

// The list moved, and `row` is the first in view now. -1 is a row without a name, which
// is under '#' wherever the list has it.
void azindex_flash(azindex_t *ix, int row);

// What covers the list while the letters are open, or NULL.
lv_obj_t *azindex_grid(void);

// Closes them. False when they were not open.
bool azindex_close(void);

#endif /* AZINDEX_H */
