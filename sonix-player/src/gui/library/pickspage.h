#ifndef PICKSPAGE_H
#define PICKSPAGE_H

#include "src/gui/shell/gui.h"

// "Pick an album": four covers of albums nobody has played for long, to play
// with a tap, and a word that deals four others (albumpicks.h). In More.

extern lv_obj_t *pickspage_screen;

void pickspage_init(gui_config_t *cfg);

#endif
