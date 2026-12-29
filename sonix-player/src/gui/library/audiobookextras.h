#ifndef AUDIOBOOKEXTRAS_H
#define AUDIOBOOKEXTRAS_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The audiobook pages beyond the shelves: the bookmarks -- the books that have
// any, then one book's -- and a book's summary.
//
// Reached two ways. The books that have bookmarks are one of the words of the
// audiobooks page; the player's menu on a book opens that book's bookmarks or its
// summary directly, and backing out of either returns to the player.

void audiobookextras_init(gui_config_t *cfg);

// The books that have bookmarks, a body from `top` down on the audiobooks page.
// Its rows are read when it is shown and let go when it is not.
lv_obj_t *audiobookextras_books_body(lv_obj_t *screen, gui_config_t *cfg, int top);
void audiobookextras_show_books(bool show);

// For the player's menu, about the book playing now.
void audiobookextras_add_bookmark(void);
void audiobookextras_open_current_bookmarks(void);
void audiobookextras_open_current_summary(void);

#endif /* AUDIOBOOKEXTRAS_H */
