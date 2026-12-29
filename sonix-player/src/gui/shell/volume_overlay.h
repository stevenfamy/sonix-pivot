#ifndef VOLUME_OVERLAY_H
#define VOLUME_OVERLAY_H

#include "src/gui/shell/gui.h"

// The heads-up volume bar.
//
// The status bar does not say how loud it is, so this panel comes up over
// whatever page is shown while the volume keys are being held, and goes away
// again once they stop.
void volume_overlay_init(gui_config_t *cfg);

// Shows the bar at `percent` and restarts its dismiss timer. A player that shows
// the level itself keeps it to itself.
void volume_overlay_show(int percent);

#endif /* VOLUME_OVERLAY_H */
