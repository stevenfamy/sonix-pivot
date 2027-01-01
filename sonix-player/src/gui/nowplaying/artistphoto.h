#ifndef ARTISTPHOTO_H
#define ARTISTPHOTO_H

#include "src/gui/nowplaying/cover.h"
#include "src/system/library/deezer.h"

// The photo of an artist, for behind the now-playing page, the top of the
// artist's own page and the lock screen.
//
// One chosen on the artist photo page comes before all others, and so does having
// none there. The user's own is next: artist.jpg (or .jpeg, .png) beside the track or in
// one of the two folders above it. Then the one kept on the card from before, in
// .local/artists. Then, with Wi-Fi up, Deezer's, which is kept there; that
// Deezer has none is kept too, for a month.

// Who asks. Each has one request of its own at a time.
typedef enum {
	ARTISTPHOTO_PAGE,	// cover_load_artist_top()
	ARTISTPHOTO_PLAYER, // dimmed, for text all over it
	ARTISTPHOTO_LOCK,	// cover_load_lock_picture(); the cover of the track where there is no photo
	ARTISTPHOTO_USERS,
} artistphoto_user_t;

// Called on the interface thread with the picture, scaled; the receiver owns it.
// Not called when there is no photo, but for the lock screen's: that always is,
// without pixels when there is no cover either.
typedef void (*artistphoto_cb_t)(cover_image_t *picture, bool of_artist);

// Looks for `artist`, playing from `track`, at w x h. Whatever `user` asked
// before is no longer wanted, and is not delivered. Interface thread.
void artistphoto_request(artistphoto_user_t user, const char *artist, const char *track, int w, int h,
						 artistphoto_cb_t ready);
void artistphoto_cancel(artistphoto_user_t user);

// ---------------------------------------------------------------------------
// For everyone in the library at once (fetchall.h). These two block as well.
// ---------------------------------------------------------------------------

// Whether Deezer is worth asking about `artist`: there is no photo, nothing was
// chosen, and Deezer did not say lately that it has none. `track` is one of the
// artist's, to look for the user's own picture from, or NULL not to look.
bool artistphoto_missing(const char *artist, const char *track);

// The file `artistphoto_request` would show without asking Deezer. False for none.
bool artistphoto_on_card(const char *artist, const char *track, char *out, size_t size);

// Fetches and keeps one. DEEZER_OK only when it is on the card; DEEZER_ASK_AGAIN
// also for a picture that is none, or that could not be written.
deezer_result_t artistphoto_download(const char *artist, deezer_wait_t wait, void *user);

// ---------------------------------------------------------------------------
// Choosing one, for the artist photo page. These block, on the network and the
// card: never on the interface thread.
// ---------------------------------------------------------------------------

#define ARTISTPHOTO_NAMESAKES 6 // from Deezer: the artist, and others called the same
#define ARTISTPHOTO_OPTIONS (1 + ARTISTPHOTO_NAMESAKES + 6)

typedef struct {
	artist_picture_t picture[ARTISTPHOTO_OPTIONS]; // the first has no address when it is `own`
	int count;
	int chosen;	   // the one in use; `count` for no photo, -1 when it is none of these
	bool answered; // false when nobody could be asked
	char own[560]; // the user's own picture, "" for none
} artistphoto_options_t;

// Everything there is of `artist`, playing from `track`. `wait` as for Deezer.
void artistphoto_options(const char *artist, const char *track, artistphoto_options_t *out, deezer_wait_t wait, void *user);

// A small square picture of one of them.
bool artistphoto_preview(const artistphoto_options_t *options, int index, int size, cover_image_t *out);

// Keeps one of them, or none for `count`, as the photo of `artist` from now on.
// False when it could not be had or written.
bool artistphoto_choose(const char *artist, const artistphoto_options_t *options, int index);

#endif
