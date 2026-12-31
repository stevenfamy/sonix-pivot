#ifndef CREDITSPAGE_H
#define CREDITSPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Whose work is in the firmware: names, what each is and where it lives. Opened
// from the name at the top of About. Its text is made when the page opens and
// freed when it is left.
extern lv_obj_t *creditspage_screen;

void creditspage_init(gui_config_t *cfg);

#endif /* CREDITSPAGE_H */
