#ifndef DOWNLOADPAGE_H
#define DOWNLOADPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// "Downloads", in More: the lyrics, the artist photos and the album covers that are
// missing, all fetched at once (fetchall.h). One word for each kind.

extern lv_obj_t *downloadpage_screen;

void downloadpage_init(gui_config_t *cfg);

#endif
