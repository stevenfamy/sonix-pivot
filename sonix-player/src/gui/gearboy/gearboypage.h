#ifndef GUI_GEARBOYPAGE_H
#define GUI_GEARBOYPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Whatever is in Games/GB and Games/GBC on the card, one word for each, titled
// from the database (see src/system/gearboy/gbdb.h) rather than from the
// filename, and the settings under a third word.

extern lv_obj_t *gearboypage_screen;

void gearboypage_init(gui_config_t *cfg);

// Opens the page on the games. What the word on More and on Home calls.
void gearboypage_open(void);

#endif /* GUI_GEARBOYPAGE_H */
