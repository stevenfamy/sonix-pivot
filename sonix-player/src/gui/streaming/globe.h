#ifndef SONIX_GLOBE_H
#define SONIX_GLOBE_H

#include "lvgl/lvgl.h"

// `size` across, drawn as a picture of width x height: the same for the whole
// globe, less for only its top, about the middle.
lv_obj_t *globe_create(lv_obj_t *parent, uint16_t size, uint16_t width, uint16_t height);
// A finger that came and went without dragging the globe round.
void globe_on_tap(lv_obj_t *globe, void (*tapped)(void));
void globe_set_location(lv_obj_t *globe, float latitude, float longitude, bool animate);
void globe_set_country(lv_obj_t *globe, const char *code, float latitude, float longitude, bool animate);
void globe_clear_location(lv_obj_t *globe);
void globe_set_active(lv_obj_t *globe, bool active);
void globe_update_daylight(lv_obj_t *globe);

#endif
