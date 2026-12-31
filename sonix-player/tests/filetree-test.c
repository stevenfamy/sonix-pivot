#include "src/system/library/filetree.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static size_t advanced;
static void advance(size_t bytes) { advanced += bytes; }

static void put(const char *path, const char *text) {
	FILE *f = fopen(path, "wb");
	assert(f);
	fputs(text, f);
	fclose(f);
}

static bool holds(const char *path, const char *text) {
	char buffer[64] = "";
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	size_t n = fread(buffer, 1, sizeof(buffer) - 1, f);
	fclose(f);
	return n == strlen(text) && memcmp(buffer, text, n) == 0;
}

static bool there(const char *path) {
	struct stat st;
	return lstat(path, &st) == 0;
}

int main(int argc, char **argv) {
	assert(argc == 2 && chdir(argv[1]) == 0);

	assert(filetree_within("/sd/a", "/sd/a"));
	assert(filetree_within("/sd/a/b", "/sd/a"));
	assert(!filetree_within("/sd/ab", "/sd/a"));
	assert(!filetree_within("/sd", "/sd/a"));

	// Outside the card, with links to it from inside.
	mkdir("outside", 0777);
	put("outside/precious", "keep me");
	mkdir("card", 0777);
	mkdir("card/a", 0777);
	mkdir("card/a/deep 'quoted' \"folder\"", 0777);
	put("card/a/one", "12345");
	put("card/a/deep 'quoted' \"folder\"/two", "678");
	assert(symlink("../../outside", "card/a/folder link") == 0);
	assert(symlink("../../outside/precious", "card/a/file link") == 0);

	// A copy has everything, the links as links.
	struct timespec old[2] = {{.tv_sec = 1000000}, {.tv_sec = 1000000}};
	assert(utimensat(AT_FDCWD, "card/a/one", old, 0) == 0);
	assert(filetree_copy("card/a", "card/b", advance));
	assert(advanced == 8);
	assert(holds("card/b/one", "12345"));
	struct stat was, is; // a moved song is not one that changed
	assert(stat("card/a/one", &was) == 0 && stat("card/b/one", &is) == 0 && was.st_mtime == is.st_mtime);
	assert(holds("card/b/deep 'quoted' \"folder\"/two", "678"));
	struct stat st;
	assert(lstat("card/b/folder link", &st) == 0 && S_ISLNK(st.st_mode));
	assert(lstat("card/b/file link", &st) == 0 && S_ISLNK(st.st_mode));

	// Never over something, and never into itself.
	put("card/taken", "mine");
	assert(!filetree_copy("card/a/one", "card/taken", NULL));
	assert(holds("card/taken", "mine"));
	assert(!filetree_copy("card/a", "card/b", NULL));
	assert(!filetree_copy("card/a", "card/a/inside", NULL));
	assert(!there("card/a/inside"));
	assert(symlink("nowhere", "card/dangling") == 0);
	assert(!filetree_copy("card/a/one", "card/dangling", NULL));
	assert(!there("card/nowhere"));

	// A folder that cannot all be read is not copied at all, and what is left
	// of a copy cut short is cleared away by the next one.
	put("card/a/shut", "?");
	assert(chmod("card/a/shut", 0) == 0);
	if (access("card/a/shut", R_OK) != 0) { // not as root
		assert(!filetree_copy("card/a", "card/half", NULL));
		assert(!there("card/half") && !there("card/.sonix-copy.part"));
		assert(!filetree_copy("card/a/shut", "card/half", NULL));
		assert(!there("card/half") && !there("card/.sonix-copy.part"));
	}
	assert(unlink("card/a/shut") == 0);
	mkdir("card/.sonix-copy.part", 0777);
	put("card/.sonix-copy.part/old", "left");
	assert(filetree_copy("card/a", "card/c", NULL));
	assert(holds("card/c/one", "12345") && !there("card/c/old") && !there("card/.sonix-copy.part"));
	assert(chdir("card") == 0 && filetree_copy("a/one", "bare", NULL) && holds("bare", "12345") && chdir("..") == 0);

	// Deleting stops at the links.
	assert(filetree_remove("card/a"));
	assert(!there("card/a"));
	assert(holds("outside/precious", "keep me"));
	assert(!filetree_remove("card/a"));

	// Too deep to name: refused as a whole, nothing beside it touched.
	char name[201];
	memset(name, 'n', 200);
	name[200] = '\0';
	mkdir("deep", 0777);
	assert(chdir("deep") == 0);
	for (int i = 0; i < 6; i++) {
		assert(mkdir(name, 0777) == 0 && chdir(name) == 0);
	}
	assert(chdir(argv[1]) == 0);
	assert(!filetree_remove("deep"));
	assert(there("deep") && there("card/b/one"));
	assert(!filetree_copy("deep", "deep copy", NULL));

	puts("filetree ok");
	return 0;
}
