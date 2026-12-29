#ifndef PHOTOPAGE_H
#define PHOTOPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The artist photo page: small pictures of every photo to be found of whoever
// plays now, one of them in use. A tap on another has it behind the player and on
// the lock screen from then on. Opened from the player's menu.

extern lv_obj_t *photopage_screen;

void photopage_init(gui_config_t *cfg);

// For the artist that plays now, over the player, which it goes back to. Offers
// to switch Wi-Fi on first when it is off.
void photopage_open(void);

#endif
