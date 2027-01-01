#ifndef FETCHALL_H
#define FETCHALL_H

#include <stdbool.h>

// The lyrics of every song that has none, the photo of every artist without one and
// the cover of every album without one, one after another in the background. It goes on under music and with the
// screen off, and a run that was stopped is started again where it was, since
// what is there already is not asked for.
//
// LRCLIB is asked once about each song, with its title, artist and length. What
// it does not have, and the songs that carry their words themselves, are noted
// in .local/lyrics.none and left alone for a month. Deezer keeps marks of its
// own (artistphoto.h). The tracks of a CUE sheet are left out: they share a file.
//
// Deezer is asked for covers as well (albumcover.h), and .local/covers.none is for
// those as lyrics.none is for songs.

typedef enum { FETCHALL_LYRICS, FETCHALL_PHOTOS, FETCHALL_COVERS, FETCHALL_KINDS } fetchall_kind_t;

typedef enum {
	FETCHALL_LOOKING,
	FETCHALL_SAVED,
	FETCHALL_SAVED_PLAIN,  // words that are not timed
	FETCHALL_IN_FILE,	   // the song carries its words itself, or one of the album its cover
	FETCHALL_INSTRUMENTAL, // LRCLIB says it has no words
	FETCHALL_NOT_FOUND,
	FETCHALL_MISSED, // not this time; the next run asks again
} fetchall_result_t;

typedef enum {
	FETCHALL_IDLE,
	FETCHALL_QUEUED,  // another kind goes first
	FETCHALL_RUNNING, // or still finding out what is missing: `todo` is 0
	FETCHALL_WAITING, // no Wi-Fi or no answer; it tries again by itself
} fetchall_state_t;

// How the last run came to its end.
typedef enum {
	FETCHALL_NOT_RUN,
	FETCHALL_DONE,
	FETCHALL_STOPPED,
	FETCHALL_NO_WIFI,
	FETCHALL_NO_ANSWER,
	FETCHALL_NO_CARD, // gone, handed to a computer, or full
	FETCHALL_BATTERY,
} fetchall_end_t;

#define FETCHALL_RECENT 4

typedef struct {
	char name[160];
	fetchall_result_t result;
} fetchall_item_t;

typedef struct {
	fetchall_state_t state;
	fetchall_end_t end;
	int missing;	  // still to be asked for; -1 until counted
	int todo, done;	  // of this run, or the last one
	int saved;		  // of those done
	int minutes_left; // -1 when that cannot be said yet
	fetchall_item_t recent[FETCHALL_RECENT]; // the latest first
	int recent_count;
} fetchall_status_t;

// Told on the interface thread when a run has ended by itself, with its kind.
void fetchall_set_ended(void (*ended)(void *kind));

// Finds out what is missing of each kind, on a thread of its own.
void fetchall_count(void);

void fetchall_start(fetchall_kind_t kind);
void fetchall_stop(fetchall_kind_t kind); // returns at once
void fetchall_status(fetchall_kind_t kind, fetchall_status_t *out);

// True while one runs: Wi-Fi stays on, and the player awake enough for it.
bool fetchall_busy(void);

#endif
