// The chapters of an MP3: how many there are is the same whether or not there is
// room for them, and their names are read in every encoding a tag may use.
#undef NDEBUG
#include <assert.h>
#include <unistd.h>
#include "src/system/library/id3chap.c"

static uint8_t tag[8192];
static size_t used;

static void put(const void *data, size_t len) { memcpy(tag + used, data, len), used += len; }

static void put32(uint32_t v) {
	uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
	put(b, 4);
}

// One CHAP frame, ID3v2.3, named by the raw text field `name`.
static void chapter(const char *id, uint32_t start_ms, const void *name, size_t name_len) {
	size_t id_len = strlen(id) + 1;
	put("CHAP", 4), put32((uint32_t)(id_len + 16 + 10 + name_len)), put("\0\0", 2);
	put(id, id_len), put32(start_ms), put32(start_ms + 1000), put32(0xFFFFFFFF), put32(0xFFFFFFFF);
	put("TIT2", 4), put32((uint32_t)name_len), put("\0\0", 2), put(name, name_len);
}

int main(void) {
	chapter("c0", 0, "\0Plain", 6);
	chapter("c1", 1000, "\0Caf\xE9", 5);											 // Latin-1
	chapter("c2", 2000, "\0Caf\xC3\xA9", 6);										 // UTF-8 that says Latin-1
	chapter("c3", 3000, "\1\xFF\xFE\x13\x04\x3B\x04\x30\x04", 9);					 // UTF-16, little endian: Гла
	chapter("c4", 4000, "\1\xFE\xFF\x04\x13\x04\x3B", 7);							 // UTF-16, big endian
	chapter("c5", 5000, "\2\x7B\x2C\xD8\x3D\xDE\x00\0\0\0x", 11);					 // UTF-16BE, a pair, then the end
	chapter("c6", 6000, "\3\xE7\xAC\xAC  ", 6);										 // UTF-8, blanks after it
	uint8_t wide[1 + 2 * 100] = {2};
	for (int i = 0; i < 100; i++) {
		wide[1 + 2 * i] = 0x7B, wide[2 + 2 * i] = 0x2C;
	}
	chapter("c7", 7000, wide, sizeof(wide)); // longer than there is room for

	char path[] = "/tmp/id3chap-test.XXXXXX";
	int fd = mkstemp(path);
	assert(fd >= 0);
	uint8_t head[10] = {'I', 'D', '3', 3, 0, 0, 0, 0, (uint8_t)(used >> 7), (uint8_t)(used & 0x7F)};
	assert(write(fd, head, 10) == 10 && write(fd, tag, used) == (ssize_t)used);
	close(fd);

	assert(id3chap_present(path));
	assert(id3chap_read(path, NULL, 0) == 8);
	id3chap_t c[9];
	memset(c, 0x55, sizeof(c));
	assert(id3chap_read(path, c, 2) == 8 && c[2].title[0] == 0x55); // no more than asked for
	assert(id3chap_read(path, c, 8) == 8);
	const char *expected[] = {"Plain", "Caf\xC3\xA9", "Caf\xC3\xA9", "\xD0\x93\xD0\xBB\xD0\xB0", "\xD0\x93\xD0\xBB",
							  "\xE7\xAC\xAC\xF0\x9F\x98\x80", "\xE7\xAC\xAC"};
	for (int i = 0; i < 7; i++) {
		assert(c[i].start == i);
		if (strcmp(c[i].title, expected[i])) {
			fprintf(stderr, "%d: got %s\n", i, c[i].title);
			abort();
		}
	}
	assert(strlen(c[7].title) == 126); // whole characters only
	unlink(path);
	puts("id3chap: ok");
	return 0;
}
