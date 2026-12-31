#ifndef BACKUP_H
#define BACKUP_H

#include <stdint.h>

// The user's own data in a folder on the card, and back from it: settings,
// favourites, playlists, play counts, places in books and episodes. Not what a
// scan makes again, and nothing secret or of this one device: see `SECTIONS` in
// backup.c for which settings go.
//
// No LVGL and no player state here (tools/test-backup.sh). All of it takes time:
// never on the interface thread, and one at a time.

#define BACKUP_FOLDER "Sonix Pivot Backup"

typedef enum {
	BACKUP_OK,
	BACKUP_NONE,	// there is none
	BACKUP_DAMAGED, // a file is missing, cut off or changed
	BACKUP_NEWER,	// made by a player that writes them differently
	BACKUP_FULL,	// no room on the card
	BACKUP_FAILED,
} backup_result_t;

typedef struct {
	int64_t made;	// when, in seconds since 1970, by the clock of that moment
	uint64_t bytes; // of all its files
} backup_info_t;

// What backup is on the card, by its list of files alone; they are not read.
backup_result_t backup_info(const char *card, backup_info_t *out);

// Makes one while the player goes on. The one before it stays until the new one
// is whole and has been read back.
backup_result_t backup_make(const char *card, const char *player_version);

// Puts the last one back. The card's databases must be closed, and the player
// started again after BACKUP_OK. With anything else all is as it was.
backup_result_t backup_restore(const char *card);

#endif /* BACKUP_H */
