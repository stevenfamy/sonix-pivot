#ifndef GUI_MOREPAGE_H
#define GUI_MOREPAGE_H

#include "src/gui/shell/gui.h"
#include "src/gui/shell/tileorder.h"

#include "lvgl/lvgl.h"

// The apps that are not on Home, in the order the user gives them, as a list of
// words; under a second word those that stream.
extern lv_obj_t *morepage_screen;

void morepage_init(gui_config_t *cfg);
extern tile_order_t app_tile_order;

#endif /* GUI_MOREPAGE_H */
