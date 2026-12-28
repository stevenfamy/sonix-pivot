#ifndef MUSIC_H
#define MUSIC_H

#include "src/gui/shell/gui.h"
#include "src/gui/shell/tileorder.h"

#include "lvgl/lvgl.h"

// The Music page: the library's index tiles (all tracks, albums, artists,
// album artists, genres, years), the favourites, the most played, the playlists
// and the file browser, with music settings and search on the corner buttons.
extern lv_obj_t *music_screen;

void music_init(gui_config_t *cfg);

// Opens the music page: in Metro the section used last (musicpivot.h), else
// the tiles.
void music_open(void);
// The same without the page left behind to go back to: the end of a scan, and
// the way back to the music page.
void music_open_no_history(void);

extern tile_order_t music_tile_order;

#endif /* MUSIC_H */
