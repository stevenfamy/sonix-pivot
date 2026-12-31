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

// What a copy is called until all of it is there, in the folder it is for. A
// file or a folder half copied would look like the whole of it. Hidden, so
// neither a list nor a scan takes it up.
#define COPY_PART ".sonix-copy.part"

static atomic_bool busy;
bool filetree_claim(void) { return !atomic_exchange(&busy, true); }
void filetree_release(void) { atomic_store(&busy, false); }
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

	// On the card and not only on its way there: a move deletes the original
	// next.
	if (ok && fsync(out) != 0) {
		ok = false;
	}
	// Copied and not changed: the scan reads a file with another time again.
	struct stat st;
	if (ok && fstat(in, &st) == 0) {
		struct timespec times[2] = {{.tv_nsec = UTIME_OMIT}, {.tv_sec = st.st_mtime}};
		futimens(out, times);
	}
	close(in);
	if (close(out) != 0) {
		ok = false;
	}
	return ok; // half of one is taken away with the rest of the copy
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

static bool copy_tree(const char *from, const char *to, void (*advance)(size_t)) {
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
	if (!S_ISDIR(st.st_mode) || mkdir(to, 0777) != 0) {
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
			!copy_tree(child_from, child_to, advance)) {
			ok = false;
			break; // what there is of it goes again
		}
	}
	closedir(dir);
	return ok;
}

static bool nothing_at(const char *path) {
	struct stat st;
	return lstat(path, &st) != 0 && errno == ENOENT;
}

bool filetree_copy(const char *from, const char *to, void (*advance)(size_t bytes)) {
	const char *slash = strrchr(to, '/');
	char folder[FILETREE_PATH_MAX];
	char part[FILETREE_PATH_MAX];
	int wrote = snprintf(folder, sizeof(folder), "%.*s", slash ? (int)(slash - to) : 1, slash ? to : ".");
	// Nor into itself, which would not end.
	if (wrote < 0 || wrote >= (int)sizeof(folder) || !join(folder, COPY_PART, part) || !nothing_at(to) ||
		filetree_within(to, from)) {
		return false;
	}
	if (!nothing_at(part)) {
		filetree_remove(part); // left by a power cut
	}
	// Whatever turned up at `to` meanwhile is not ours to put this in place of.
	if (!copy_tree(from, part, advance) || !nothing_at(to) || rename(part, to) != 0) {
		filetree_remove(part);
		return false;
	}
	// The new name on the card too: a move deletes the original next.
	int fd = open(folder, O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		fsync(fd);
		close(fd);
	}
	return true;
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
