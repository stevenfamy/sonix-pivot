#ifndef RADIO_GLOBE_H
#define RADIO_GLOBE_H

#include "lvgl/lvgl.h"
#include "src/system/playback/device_state.h"
#include "src/system/streaming/radio.h"

// Turns a globe (globe.h) to where a station is: its place, or its whole country.
void radio_globe_point(lv_obj_t *globe, const radio_station_t *station, bool animate);

// The station playing: its name in large words, what is on, where it is, and
// under them the world coming up over the bottom edge of the screen, turned to
// it. The player's radio page, and the lock screen's.
typedef struct radio_horizon radio_horizon_t;

// `top` is where the words start. `tapped` hears a tap on the globe, which a
// finger can also turn; with NULL it is only a picture. Hidden until shown.
radio_horizon_t *radio_horizon_create(lv_obj_t *parent, int width, int height, int top, void (*tapped)(void));

// Draws only what has changed, so it can be called from a poll.
void radio_horizon_show(radio_horizon_t *horizon, const device_state_t *state);
void radio_horizon_hide(radio_horizon_t *horizon);
// The words alone, for whatever else is written there.
void radio_horizon_words(radio_horizon_t *horizon, bool on);
// Whether the globe can be seen. It has no pixels while it cannot.
void radio_horizon_tick(radio_horizon_t *horizon, bool active);

#endif
