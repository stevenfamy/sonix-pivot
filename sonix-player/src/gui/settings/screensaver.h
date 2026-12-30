#ifndef SCREENSAVER_H
#define SCREENSAVER_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

// The lock screen, after funeOS: what the panel shows when it lights back up.
// The time in large figures over a photo of the artist, or the cover, or a
// picture from the card; and at the bottom the cover, the title, the artist, the
// album and the line being sung. For a station, its name
// and the world turned to where it is (radio_globe.h). A swipe up takes it away.
//
// The picture is made while the panel is dark, so a wake stays instant.
void screensaver_init(gui_config_t *cfg);

// Config-backed on/off ("screen"/"screensaver"), set from Settings > Display.
// Off is the default.
void screensaver_set_enabled(bool enabled);
bool screensaver_get_enabled(void);

// Where the picture comes from.
//
// Album is the photo of the artist, or the cover, of what is playing. Images is the card's own Screensaver folder, and costs a decode at every
// wake -- which is why it is not the default and why the folder is judged
// before the option can be chosen at all.
typedef enum {
	SCREENSAVER_SOURCE_ALBUM = 0,
	SCREENSAVER_SOURCE_IMAGES,
} screensaver_source_t;

screensaver_source_t screensaver_source(void);
void screensaver_set_source(screensaver_source_t source);

// Where the card is mounted, for the Screensaver folder below. Called at
// startup and again whenever a card is attached, like every other module that
// keeps a path on the card (see card_databases_attach).
void screensaver_set_card_root(const char *root);

// Whether that folder holds at least one picture this screen can show: a
// baseline (not progressive) JPEG, no wider than the screen and no taller,
// and portrait rather than landscape. Stops at the first one it finds, so the
// answer costs one readable file and not a whole folder.
//
// What the settings page asks before letting Images be chosen: an option that
// would show nothing is worse than an option that is not offered.
bool screensaver_has_images(void);

// Raises it now. Does nothing when the option is off.
void screensaver_show(void);

// What the power code calls both when the panel goes dark (so the frame left
// in the framebuffer is the one the next wake should open on) and when it
// lights up again: raises the screensaver if it is enabled, and refreshes what
// it shows either way -- the track may well have moved on while the screen was
// off.
bool screensaver_prepare(void);

// Lets go of the artwork it borrowed from the player. The player calls this
// through its release hook immediately before freeing those pixels, because
// the screensaver can be up (invisible, behind a blanked panel) while a track
// change happens.
void screensaver_release_artwork(void);
void screensaver_hide(void);

// Another photo has been chosen for an artist: the one held is let go.
void screensaver_photo_changed(void);
bool screensaver_is_visible(void);

#endif /* SCREENSAVER_H */
