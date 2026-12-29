#ifndef AUDIOBOOKS_H
#define AUDIOBOOKS_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The audiobooks section: one page with a word for each of its lists (continue
// listening, library, authors, series, finished), for the bookmarks and for the
// options, the page of an author's or a series' books, the page of the
// transport-button setting, and the scan progress page (the music one's layout
// with its own icon and words).
extern lv_obj_t *audiobooks_screen;
extern lv_obj_t *audiobookcontrols_screen;
extern lv_obj_t *audiobookscan_screen;

void audiobooks_init(gui_config_t *cfg);

// Opens the page on the books in progress, or on the library when there are
// none.
void audiobooks_open(void);

// The options ready to be opened on a screen of their own, for the control centre.
lv_obj_t *audiobooks_settings_screen(void);

// The track has changed, or the player over the page has closed: the list may be
// another one now, and the mark is on the book playing now.
void audiobooks_refresh_visible(void);

// Starts `book` (a file, or a folder book's folder) in `file` at `seconds`,
// and writes that as where the book stands. The player is left as it is: the
// caller decides whether it comes up.
void audiobooks_play_at(const char *book, const char *file, double seconds);

#endif /* AUDIOBOOKS_H */
