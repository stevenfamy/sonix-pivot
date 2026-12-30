#ifndef RADIOPAGE_H
#define RADIOPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Radio on one page with words across the top: the favourites, the recent ones
// and radio.txt, which are there without Wi-Fi too, and the directory by
// country, language and genre. The stations of one of those, or of a search, are
// on radiolist_screen.
extern lv_obj_t *radiopage_screen;
extern lv_obj_t *radiolist_screen;
extern lv_obj_t *radiosearch_screen;

// Opens the page on the first word with something under it.
void radiopage_open(void);
void radiopage_init(gui_config_t *cfg);

#endif /* RADIOPAGE_H */
