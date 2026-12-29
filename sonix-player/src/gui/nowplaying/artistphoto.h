#ifndef ARTISTPHOTO_H
#define ARTISTPHOTO_H

#include "src/gui/nowplaying/cover.h"

// The photo of an artist, for behind the Metro now-playing page.
//
// The user's own comes first: artist.jpg (or .jpeg, .png) beside the track or in
// one of the two folders above it. Then the one kept on the card from before, in
// .local/artists. Then, with Wi-Fi up, Deezer's, which is kept there; that
// Deezer has none is kept too, for a month.

// Called on the interface thread with the photo, scaled and dimmed; the
// receiver owns it. Not called when there is none.
typedef void (*artistphoto_cb_t)(cover_image_t *photo);

// Looks for `artist`, playing from `track`, at w x h. Whatever was asked before
// is no longer wanted, and is not delivered. Interface thread.
void artistphoto_request(const char *artist, const char *track, int w, int h, artistphoto_cb_t ready);
void artistphoto_cancel(void);

#endif
