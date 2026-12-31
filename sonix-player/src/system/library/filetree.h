#ifndef FILETREE_H
#define FILETREE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Whole files and folders on the card: how big one is, a copy of it, and its
// end. What the file manager does on its worker thread. No LVGL here, so it can
// be tested on its own (tools/test-filetree.sh).
//
// None of them follows a symbolic link: a link is itself and never what it
// points at, which may be outside the card. None acts on a name that does not
// fit its buffer either; a shortened one would be somebody else's.

// The longest path these will act on.
#define FILETREE_PATH_MAX 900

// Whether `inner` is `outer` or lies under it, by name.
bool filetree_within(const char *inner, const char *outer);

// The bytes in a file, or in everything under a folder.
uint64_t filetree_bytes(const char *path);

// Copies a file, or a folder with all that is in it. Never writes over anything:
// with something at `to` already it does nothing and says false. `advance` hears
// of every piece written, on the calling thread, and may be NULL. False when
// anything was left out, and then nothing is there: a copy gets its name once it
// is whole.
bool filetree_copy(const char *from, const char *to, void (*advance)(size_t bytes));

// Deletes a file, or a folder with all that is in it. False when something is
// left.
bool filetree_remove(const char *path);

// Whether a job of the file manager's is running, from any thread. Meanwhile the
// card is not handed to a computer, which would then write to it together with
// the job, and the player neither sleeps nor switches itself off.
//
// One job at a time: whoever claims it first. False when another has it.
bool filetree_claim(void);
void filetree_release(void);
bool filetree_busy(void);

#endif /* FILETREE_H */
