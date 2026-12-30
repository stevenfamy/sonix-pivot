#ifndef GEARBOYSETTINGS_H
#define GEARBOYSETTINGS_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The Gearboy settings: Game Boy palette, shader (the real panel's pixel grid),
// GBC colour correction, boot ROM at startup. Changes take effect at once,
// including mid-game, except boot ROMs which apply from the next game.
//
// The rows are under a word of the Gearboy page, which takes them there with
// metrolist_place(), and for the in-game menu on a screen of their own, which
// goes back to the game.
extern lv_obj_t *gearboysettings_body;

void gearboysettings_init(gui_config_t *cfg);

// Opens them on the screen of their own.
void gearboysettings_open(void);

#endif /* GEARBOYSETTINGS_H */
