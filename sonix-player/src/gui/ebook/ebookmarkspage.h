#ifndef EBOOKMARKSPAGE_H
#define EBOOKMARKSPAGE_H

#include "src/gui/ebook/ebookpage.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/pivothead.h"

#include "lvgl/lvgl.h"

// The bookmarks word of the books page: every mark in one list, grouped under
// its book.

// The list, built once on the page's screen, from `top` down.
lv_obj_t *ebookmarkspage_body(lv_obj_t *screen, gui_config_t *cfg, int top, pivothead_turn_t turn);

// Fills it from `books`, the ones of the folder `dir`, which stay the caller's
// and have their names put right as the titles are read. They must not go away
// before this is called again; NULL lets go of them.
void ebookmarkspage_show(const char *dir, ebook_entry_t *books, int count);

#endif /* EBOOKMARKSPAGE_H */
