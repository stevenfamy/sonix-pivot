#ifndef ARTISTPAGE_H
#define ARTISTPAGE_H

#include "src/gui/shell/gui.h"
#include "src/system/library/library.h"

#include "lvgl/lvgl.h"

// The page of one artist: their photo behind the top, the name in large type, and
// three words, albums, tracks and about. The first two are lists of medialist.c,
// on the two screens they have always been on; this puts the top over whichever
// of them is open, as musicpivot.h does for the music page. About has no screen
// of its own: it takes the place of the list on the one that is there.

// Down to where the list starts, from settingsrow_content_top().
#define ARTISTPAGE_HEAD_HEIGHT (PIVOTHEAD_HEIGHT + ARTISTPAGE_LOWER)
#define ARTISTPAGE_LOWER 32 // the name is below the buttons, not beside them

// Puts the top on `screen`, over `list`, which holds the artist's albums or else
// their tracks. `opened` when the list has just been opened, and not come back to.
void artistpage_show(lv_obj_t *screen, lv_obj_t *list, gui_config_t *cfg, const char *name, library_filter_t filter,
					 bool albums, bool opened);

// Looks for the photo, and for the user's own from `track`, one of the artist's.
// Once per artist: none is looked for again when the page is opened again.
void artistpage_photo(const char *track);

// Another one has been chosen for an artist.
void artistpage_photo_changed(void);

// Takes the top off `screen`, if it is there: another list has come.
void artistpage_hide(lv_obj_t *screen);

// Lets a sideways drag on `list` change the word, while it has the top over it.
void artistpage_swipe(lv_obj_t *list);

#endif
