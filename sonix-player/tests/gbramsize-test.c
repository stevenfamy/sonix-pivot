// Battery RAM of cartridges whose header declares 128 KB and 64 KB of it, for
// every mapper with a battery, whatever it has room for. Meant to run under
// AddressSanitizer; no LVGL library, sound or device needed.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gb/gbcore.h"

static int failures;
#define CHECK(what)                                                                                                    \
	do {                                                                                                               \
		if (!(what)) {                                                                                                 \
			fprintf(stderr, "%s, header %02X, line %d: not so: %s\n", mapper, declared, __LINE__, #what);              \
			failures++;                                                                                                \
		}                                                                                                              \
	} while (0)

#define BANK 0x2000

static void put(const char *path, const void *data, size_t size) {
	FILE *f = fopen(path, "wb");
	if (!f || fwrite(data, 1, size, f) != size || fclose(f) != 0) {
		perror(path);
		exit(1);
	}
}

// Never the same in two banks, nor at two ends of one.
static unsigned char pattern(size_t i) { return (unsigned char)(i * 7 + (i / BANK) * 29 + 1); }

static void put_rom(const char *path, int type, int declared) {
	static unsigned char rom[0x10000];
	// Cartridge RAM on, bank 7 of it or the one that answers to 7, a byte into it, and round again.
	static const unsigned char code[] = {0x3E, 0x0A, 0xEA, 0x00, 0x00, 0x3E, 0x07, 0xEA,
										 0x00, 0x40, 0xEA, 0xFF, 0xBF, 0x18, 0xF1};
	memset(rom, 0, sizeof(rom));
	memcpy(rom + 0x100, (const unsigned char[]){0x00, 0xC3, 0x50, 0x01}, 4); // nop / jp $0150
	memcpy(rom + 0x134, "RAMSIZE", 7);
	rom[0x147] = (unsigned char)type;
	rom[0x148] = 0x01;
	rom[0x149] = (unsigned char)declared;
	memcpy(rom + 0x150, code, sizeof(code));
	if (type == 0x0D) {
		memcpy(rom + 0x8000, rom, 0x8000); // the MMM01 starts from its last 32 KB
	}
	put(path, rom, sizeof(rom));
}

// `banks` of plain RAM are expected, or 0 for a mapper that keeps something else.
static void test(const char *dir, const char *mapper, int type, int declared, size_t sav_size, size_t banks) {
	static unsigned char sav[0x20000];
	static uint16_t pixels[GB_FRAME_MAX_PIXELS];
	char rom_path[300], sav_path[300];
	snprintf(rom_path, sizeof(rom_path), "%s/r.gb", dir);
	snprintf(sav_path, sizeof(sav_path), "%s/r.gb.sav", dir);
	put_rom(rom_path, type, declared);
	for (size_t i = 0; i < sav_size; i++) {
		sav[i] = pattern(i);
	}
	put(sav_path, sav, sav_size);

	gb_core_t *core = gb_core_create();
	CHECK(core && gb_core_load_file(core, rom_path, false)); // it runs, with what there is
	gb_core_load_ram(core, sav_path);

	size_t size = 0;
	uint8_t *image = gb_core_ram_image(core, &size);
	CHECK(image != NULL);
	if (image && banks) {
		CHECK(size >= banks * BANK && size < banks * BANK + 64); // a clock may follow
		CHECK(memcmp(image, sav, banks * BANK) == 0);
	}
	free(image);

	uint32_t sum = gb_core_ram_sum(core);
	for (int i = 0; i < 5; i++) {
		gb_core_run_frame(core, pixels, NULL, NULL);
	}
	CHECK(!banks || gb_core_ram_sum(core) != sum);
	free(gb_core_ram_image(core, &size));
	image = gb_core_state_image(core, &size);
	CHECK(image != NULL);
	free(image);
	gb_core_destroy(core);
}

int main(int argc, char **argv) {
	static const struct {
		const char *mapper;
		int type;
		size_t banks[2]; // with 128 KB declared, and with 64
	} MAPPERS[] = {
		{"MBC1", 0x03, {4, 4}},	  {"MBC2", 0x06, {0, 0}},  {"ROM only", 0x09, {1, 1}},	   {"MMM01", 0x0D, {16, 4}},
		{"MBC3", 0x13, {8, 8}},	  {"MBC3 with a clock", 0x10, {8, 8}},
		{"MBC5", 0x1B, {16, 8}},  {"MBC6", 0x20, {0, 0}},  {"MBC7", 0x22, {0, 0}},		   {"Camera", 0xFC, {16, 4}},
		{"TAMA5", 0xFD, {0, 0}},  {"HuC3", 0xFE, {4, 4}},  {"HuC1", 0xFF, {4, 4}},
	};
	if (argc < 2) {
		return 2;
	}
	for (size_t i = 0; i < sizeof(MAPPERS) / sizeof(MAPPERS[0]); i++) {
		test(argv[1], MAPPERS[i].mapper, MAPPERS[i].type, 0x04, 0x20000, MAPPERS[i].banks[0]);
		test(argv[1], MAPPERS[i].mapper, MAPPERS[i].type, 0x05, 0x10000, MAPPERS[i].banks[1]);
	}
	// What a mapper has room for is what the header says.
	test(argv[1], "MBC1", 0x03, 0x02, 0x2000, 1);
	test(argv[1], "MBC1", 0x03, 0x03, 0x8000, 4);
	test(argv[1], "MBC3", 0x13, 0x03, 0x8000, 4);
	test(argv[1], "MBC5", 0x1B, 0x02, 0x2000, 1);
	test(argv[1], "HuC1", 0xFF, 0x03, 0x8000, 4);
	printf(failures ? "gbramsize: %d FAILED\n" : "gbramsize: ok\n", failures);
	return failures != 0;
}
