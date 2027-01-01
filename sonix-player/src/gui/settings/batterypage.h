#ifndef BATTERYPAGE_H
#define BATTERYPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The battery's row on the Power page, `list` on `screen`, with the level and how
// long it lasts under its name, and the page it opens: that in large, and what
// happened since the last charge (batterylog.h). The row stays away for as long
// as there is no gauge to read.
void batterypage_init(gui_config_t *cfg, lv_obj_t *screen, lv_obj_t *list);

#endif /* BATTERYPAGE_H */
