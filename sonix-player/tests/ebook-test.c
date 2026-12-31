// A chapter is read whole, long paragraphs too, whatever its stylesheets ask
// for, and a bookmark is only called saved when it is kept.
// Usage: ebook-test BOOK.epub FOLDER, the book from tests/create-ebook-fixture.py.
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "src/system/core/config.h"
#include "src/system/ebook/bookmarks.h"
#include "src/system/ebook/ebook.h"
#include "src/system/image/miniz/tinfl_impl.inc" // the player has it in png_scaled.c

int main(int argc, char **argv) {
	assert(argc == 3);
	ebook_t *book = ebook_open(argv[1]);
	assert(book && ebook_spine_count(book) == 3);

	// One paragraph of 3000 words, each with an entity and a letter of two bytes,
	// so that every way of cutting it falls somewhere.
	assert(ebook_open_chapter(book, 0) && ebook_block_count(book) == 1);
	// The file is closed between two chapters: an open one would keep the card
	// from going to a computer.
	struct stat on_card, open_here;
	assert(stat(argv[1], &on_card) == 0);
	for (int fd = 3; fd < 256; fd++) {
		assert(fstat(fd, &open_here) != 0 || open_here.st_ino != on_card.st_ino);
	}
	// and with the card away the chapter being read stays
	char away[600];
	snprintf(away, sizeof(away), "%s.away", argv[1]);
	assert(rename(argv[1], away) == 0);
	assert(!ebook_open_chapter(book, 1) && ebook_chapter_loaded(book) && ebook_block_count(book) == 1);
	assert(rename(away, argv[1]) == 0);
	char *expected = malloc(100000);
	size_t used = 0;
	for (int i = 0; i < 3000; i++) {
		used += (size_t)snprintf(expected + used, 100000 - used, "%sw%d&\xC3\xA9", i ? " " : "", i);
	}
	assert(ebook_span(book, 0)->length == used && !memcmp(ebook_chapter_text(book), expected, used));
	free(expected);

	// Forty links to a stylesheet of 400 KB: the chapter opens, with one of them.
	assert(ebook_open_chapter(book, 1) && ebook_block_count(book) == 1);
	assert(ebook_span(book, 0)->style == EBOOK_STYLE_BOLD);
	assert(ebook_chapter_bytes(book) < 1024 * 1024);

	// A chapter that is shorter than the directory says is not opened.
	assert(!ebook_open_chapter(book, 2) && !ebook_chapter_loaded(book));
	ebook_close(book);

	char path[512];
	snprintf(path, sizeof(path), "%s/ebook.ini", argv[2]);
	config_store_init(config_ebook_store(), path);
	assert(bookmark_add("/a", 1, 2, 3, "text") == BOOKMARK_SAVED);
	assert(bookmark_add("/a", 1, 2, 3, "text") == BOOKMARK_DUPLICATE);
	for (uint32_t i = 1; i < BOOKMARK_MAX_PER_BOOK; i++) {
		assert(bookmark_add("/a", 9, i, 0, NULL) == BOOKMARK_SAVED);
	}
	assert(bookmark_add("/a", 1, 2, 3, "text") == BOOKMARK_DUPLICATE);
	assert(bookmark_add("/a", 10, 0, 0, NULL) == BOOKMARK_FULL && bookmark_count("/a") == BOOKMARK_MAX_PER_BOOK);
	// The store runs out of room before this many books have a mark each.
	int kept = 0, failed = 0;
	for (int i = 0; i < 1000; i++) {
		snprintf(path, sizeof(path), "/book %d", i);
		bookmark_result_t result = bookmark_add(path, 1, 1, 1, "text");
		bookmark_t mark;
		assert(bookmark_count(path) == (result == BOOKMARK_SAVED) && bookmark_get(path, 0, &mark) == (result == BOOKMARK_SAVED));
		result == BOOKMARK_SAVED ? kept++ : failed++;
	}
	assert(kept > 100 && failed > 100);
	puts("ebook: ok");
	return 0;
}
