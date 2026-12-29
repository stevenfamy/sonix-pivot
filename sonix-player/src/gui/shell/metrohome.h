#ifndef GUI_METROHOME_H
#define GUI_METROHOME_H

#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/pageflip.h"

#include "lvgl/lvgl.h"

// The Metro theme's home screen: one large lowercase word per home item with
// a small uppercase subtitle, and the playing album's art in a strip on the
// left. Built beside the tile grid on the same screen; main_menu.c shows one
// or the other by theme.

// Below the status bar, full width, black, scrolls vertically. Hidden until
// main_menu.c shows it.
lv_obj_t *metrohome_build(lv_obj_t *screen, gui_config_t *cfg);

// One row per entry, in order; tapping a row does what its tile does.
void metrohome_set_entries(lv_obj_t *view, const grid_entry_t *entries, int count);

// The subtitle of the row whose entry label is `label_tag` ("stats", "music").
void metrohome_set_subtitle(lv_obj_t *view, const char *label_tag, const char *text);

// Where the word of the row `label_tag` stands, for the motion to and from it
// (pageflip.h). False when there is no such row or it is scrolled out of sight.
bool metrohome_word(const char *label_tag, pageflip_word_t *word);

// Drops the borrowed cover before the player frees it; called from gui.c's
// cover-release hook.
void metrohome_release_artwork(void);

#endif
