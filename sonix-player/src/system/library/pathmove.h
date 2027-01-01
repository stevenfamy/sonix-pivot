#ifndef PATHMOVE_H
#define PATHMOVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

// Renaming and moving on the card so that everything the player keeps by path
// goes along: favourites, plays, statistics, history, pins, playlists, the
// queue, the place in an audiobook or an episode.
//
// `from` and `to` are full paths of one file or one folder, with everything in
// it. "/a/b" is not "/a/bc". Capitals make no difference, as on the card.

typedef enum {
	PATHMOVE_FAILED,	// nothing has changed
	PATHMOVE_DONE,
	PATHMOVE_LEFTOVERS, // moved, and part of the original could not be deleted
} pathmove_result_t;

// Renames or moves, on a worker thread. Nothing is put over anything: with
// something at `to` it fails, unless only the capitals differ. Onto another
// card it copies, `advance` hearing of every piece as in filetree_copy().
//
// Until pathmove_settle() the library takes the old paths for the new ones,
// from whoever still has them.
pathmove_result_t pathmove(const char *from, const char *to, void (*advance)(size_t bytes));

// Everything that holds a path in memory, on the interface thread, once
// pathmove() has said that it moved: the queue, the song that plays and what
// counts it.
void pathmove_settle(void);

// A power cut between a rename and the writing down of it: what is left is
// written down now. Once the card's databases are open, before a queue is
// taken from them.
void pathmove_finish(void);

// The songs a scan has found under another path (LIBRARY_UPDATE_MOVED), on the
// scan thread: the playlist files follow. What it returns goes to
// pathmove_found_settle() on the interface thread: everything that holds a path
// in memory goes along. It is freed there.
char *pathmove_found(void);
void pathmove_found_settle(char *moves);

// Whether a path is one of something on the card, spelled out: under the root
// and not the root, with no "", "." or ".." on the way.
static inline bool path_spelled_out(const char *path, const char *root) {
	size_t n = strlen(root);
	if (path[0] != '/' || strncmp(path, root, n) != 0 || path[n] != '/') {
		return false;
	}
	for (const char *name = path + 1;; name++) {
		size_t length = strcspn(name, "/");
		if (length == 0 || (length <= 2 && strncmp(name, "..", length) == 0)) {
			return false;
		}
		name += length;
		if (!*name) {
			return true;
		}
	}
}

// Whether the two are one name on the card.
bool pathmove_same_name(const char *a, const char *b);

// ---------------------------------------------------------------------------
// The rule, once for C and once for SQL. A track of a CUE sheet is
// "<sheet>?track=<n>" and goes with its sheet.
// ---------------------------------------------------------------------------

// Whether `path` is `from` or in it; then it is written as it is under `to`.
// One that would not fit stays as it is, and says false.
static inline bool path_moved(char *path, size_t size, const char *from, const char *to) {
	size_t n = strlen(from);
	if (!n || strncasecmp(path, from, n) != 0 ||
		(path[n] != '\0' && path[n] != '/' && strncmp(path + n, "?track=", 7) != 0)) {
		return false;
	}
	size_t head = strlen(to), tail = strlen(path + n) + 1;
	if (head + tail > size) {
		return false;
	}
	memmove(path + head, path + n, tail);
	memcpy(path, to, head);
	return true;
}

// The same of the column `c`, with `from` as ?1 and `to` as ?2. Ranges and not
// LIKE: "%" and "_" are letters of a name.
#define PATH_UNDER(c)                                                                                    \
	"(" c " = ?1 COLLATE NOCASE OR (" c " COLLATE NOCASE >= ?1||'/' AND " c " COLLATE NOCASE < ?1||'0')" \
	" OR (" c " COLLATE NOCASE >= ?1||'?track=' AND " c " COLLATE NOCASE < ?1||'?track>'))"
#define PATH_NEW(c) "(?2||substr(" c ",length(?1)+1))"

#endif /* PATHMOVE_H */
