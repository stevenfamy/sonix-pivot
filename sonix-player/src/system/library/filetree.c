#include "filetree.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define COPY_CHUNK (64 * 1024)

static atomic_bool busy;
void filetree_set_busy(bool on) { atomic_store(&busy, on); }
bool filetree_busy(void) { return atomic_load(&busy); }

bool filetree_within(const char *inner, const char *outer) {
	size_t n = strlen(outer);
	return strncmp(inner, outer, n) == 0 && (inner[n] == '\0' || inner[n] == '/');
}

static bool join(const char *folder, const char *name, char *out) {
	int wrote = snprintf(out, FILETREE_PATH_MAX, "%s/%s", folder, name);
	return wrote > 0 && wrote < FILETREE_PATH_MAX;
}

// The next entry that is not the folder itself or its parent. `ok` goes false
// when the reading stopped at an error and not at the end: a folder read halfway
// is not a folder copied.
static const char *next_name(DIR *dir, bool *ok) {
	struct dirent *de;
	do {
		errno = 0;
		de = readdir(dir);
	} while (de && (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0));
	if (!de && errno != 0) {
		*ok = false;
	}
	return de ? de->d_name : NULL;
}

uint64_t filetree_bytes(const char *path) {
	struct stat st;
	if (lstat(path, &st) != 0) {
		return 0;
	}
	if (!S_ISDIR(st.st_mode)) {
		return (uint64_t)st.st_size;
	}
	DIR *dir = opendir(path);
	if (!dir) {
		return 0;
	}
	uint64_t total = 0;
	bool ok = true;
	const char *name;
	while ((name = next_name(dir, &ok)) != NULL) {
		char child[FILETREE_PATH_MAX];
		if (join(path, name, child)) {
			total += filetree_bytes(child);
		}
	}
	closedir(dir);
	return total;
}

static bool copy_file(const char *from, const char *to, void (*advance)(size_t)) {
	int in = open(from, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	if (in < 0) {
		return false;
	}
	// O_EXCL: whatever turned up there since the page looked is not ours to
	// empty.
	int out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
	if (out < 0) {
		close(in);
		return false;
	}

	char *buffer = malloc(COPY_CHUNK);
	bool ok = buffer != NULL;
	while (ok) {
		ssize_t got = read(in, buffer, COPY_CHUNK);
		if (got < 0 && errno == EINTR) {
			continue;
		}
		if (got <= 0) {
			ok = got == 0;
			break;
		}
		for (ssize_t done = 0; ok && done < got;) {
			ssize_t wrote = write(out, buffer + done, (size_t)(got - done));
			if (wrote > 0) {
				done += wrote;
			} else if (wrote == 0 || errno != EINTR) {
				ok = false;
			}
		}
		if (ok && advance) {
			advance((size_t)got);
		}
	}
	free(buffer);
	close(in);

	// On the card and not only on its way there: a move deletes the original
	// next.
	if (ok && fsync(out) != 0) {
		ok = false;
	}
	if (close(out) != 0) {
		ok = false;
	}
	// A half-written copy is worse than none: it looks like a file and plays
	// like a corrupt one.
	if (!ok) {
		unlink(to);
	}
	return ok;
}

static bool copy_link(const char *from, const char *to) {
	char target[PATH_MAX];
	ssize_t length = readlink(from, target, sizeof(target) - 1);
	if (length < 0) {
		return false;
	}
	target[length] = '\0';
	return symlink(target, to) == 0;
}

bool filetree_copy(const char *from, const char *to, void (*advance)(size_t bytes)) {
	struct stat st;
	if (lstat(from, &st) != 0) {
		return false;
	}
	if (S_ISREG(st.st_mode)) {
		return copy_file(from, to, advance);
	}
	if (S_ISLNK(st.st_mode)) {
		return copy_link(from, to);
	}
	// Nor into itself, which would not end.
	if (!S_ISDIR(st.st_mode) || filetree_within(to, from) || mkdir(to, 0777) != 0) {
		return false;
	}

	DIR *dir = opendir(from);
	if (!dir) {
		return false;
	}
	bool ok = true;
	const char *name;
	while ((name = next_name(dir, &ok)) != NULL) {
		char child_from[FILETREE_PATH_MAX];
		char child_to[FILETREE_PATH_MAX];
		if (!join(from, name, child_from) || !join(to, name, child_to) ||
			!filetree_copy(child_from, child_to, advance)) {
			ok = false;
		}
	}
	closedir(dir);
	return ok;
}

// Written out rather than shelling out to `rm -rf`: there is no shell on the
// device worth trusting with a path the user typed, and this way a name with a
// quote in it is just a name.
bool filetree_remove(const char *path) {
	struct stat st;
	if (lstat(path, &st) != 0) {
		return false;
	}
	if (!S_ISDIR(st.st_mode)) {
		return unlink(path) == 0;
	}

	DIR *dir = opendir(path);
	if (!dir) {
		return false;
	}
	bool ok = true;
	const char *name;
	while ((name = next_name(dir, &ok)) != NULL) {
		char child[FILETREE_PATH_MAX];
		if (!join(path, name, child) || !filetree_remove(child)) {
			ok = false;
		}
	}
	closedir(dir);
	return rmdir(path) == 0 && ok;
}
