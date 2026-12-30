#ifndef DOWNLOADPAGE_H
#define DOWNLOADPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// "Downloads", in More: the lyrics and the artist photos that are missing, all
// fetched at once (fetchall.h). One word for each of the two.

extern lv_obj_t *downloadpage_screen;

void downloadpage_init(gui_config_t *cfg);

#endif
