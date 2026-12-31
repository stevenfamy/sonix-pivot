#ifndef BACKUPPAGE_H
#define BACKUPPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The user's own data to a folder on the card, and back: see backup.h.
extern lv_obj_t *backuppage_screen;

void backuppage_init(gui_config_t *cfg);

#endif /* BACKUPPAGE_H */
