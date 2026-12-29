#ifndef ARTISTPHOTO_H
#define ARTISTPHOTO_H

#include "src/gui/nowplaying/cover.h"

// The photo of an artist, for behind the now-playing page and the lock screen.
//
// The user's own comes first: artist.jpg (or .jpeg, .png) beside the track or in
// one of the two folders above it. Then the one kept on the card from before, in
// .local/artists. Then, with Wi-Fi up, Deezer's, which is kept there; that
// Deezer has none is kept too, for a month.

// Who asks. Each has one request of its own at a time.
typedef enum {
	ARTISTPHOTO_PLAYER, // dimmed, for text all over it
	ARTISTPHOTO_LOCK,	// cover_load_lock_picture(); the cover of the track where there is no photo
	ARTISTPHOTO_USERS,
} artistphoto_user_t;

// Called on the interface thread with the picture, scaled; the receiver owns it.
// The player's is not called when there is no photo; the lock screen's always is,
// without pixels when there is no cover either.
typedef void (*artistphoto_cb_t)(cover_image_t *picture, bool of_artist);

// Looks for `artist`, playing from `track`, at w x h. Whatever `user` asked
// before is no longer wanted, and is not delivered. Interface thread.
void artistphoto_request(artistphoto_user_t user, const char *artist, const char *track, int w, int h,
						 artistphoto_cb_t ready);
void artistphoto_cancel(artistphoto_user_t user);

#endif
