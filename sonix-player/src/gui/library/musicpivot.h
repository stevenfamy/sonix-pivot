#ifndef MUSICPIVOT_H
#define MUSICPIVOT_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"
#include "src/gui/shell/pageflip.h"
#include "src/system/library/library.h"

#include "lvgl/lvgl.h"

// The Metro theme's music page: no tiles, but the lists themselves with the
// section names across the top, the way the Zune's pivot had them. There is
// one strip of words, and it goes to whichever of the list screens
// (medialist.c) is showing a section.

// What the strip takes from the top of a list.
#define MUSICPIVOT_HEIGHT 104

// The big "music" over the strip is the way back, in place of the chevron, and
// this is where it ends; the page's buttons go to the right of it.
#define MUSICPIVOT_HEAD_RIGHT 340

// Opens the section used last. False, with nothing opened, when the tile page
// is the one to show: another theme, no card, nothing indexed, or no list
// among the sections. Without `history` the page left behind is not one to go
// back to.
bool musicpivot_open(bool history);

// What going back to the music page will show, for the swipe-back to draw
// underneath: the screen with the strip on it, NULL when the section has to be
// opened again first, or `tile_page` when that is the page.
lv_obj_t *musicpivot_page(lv_obj_t *tile_page);

// Whether an unfiltered list of this kind is one of the sections on show.
bool musicpivot_has(library_list_t kind);

// Puts the strip on `screen` with the word for `kind` lit, or takes it off
// `screen` if that is where it is.
void musicpivot_show(lv_obj_t *screen, gui_config_t *cfg, library_list_t kind);
void musicpivot_hide(lv_obj_t *screen);

// Whether `screen` has the heading on it, and where that and the rows of the
// section names are, for the motion between it and Home (pageflip.h). Each of
// the three may be NULL.
bool musicpivot_heading(lv_obj_t *screen, pageflip_word_t *head, int *strip_top, int *strip_bottom);

#endif /* MUSICPIVOT_H */
