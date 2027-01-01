// The Game Boy's saves: the real emulator thread, core and card layout, with a
// 32 KB cartridge built here; no LVGL library, sound or device needed.
//
// The cartridge keeps 0x42 in the first byte of its battery RAM while A is held
// and 0x43 while B is, and touches nothing else.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/gb/gbcore.h"
#include "src/system/gearboy/gbdb.h"
#include "src/system/gearboy/gearboy.h"

static int failures;
#define CHECK(what)                                                                                                    \
	do {                                                                                                               \
		if (!(what)) {                                                                                                 \
			fprintf(stderr, "line %d: not so: %s\n", __LINE__, #what);                                                 \
			failures++;                                                                                                \
		}                                                                                                              \
	} while (0)

// --- what the emulator thread asks of the rest of the player ---

void audio_stop(void) {}
bool audio_external_begin_latency(int rate, int channels, int bits, int buffer_ms) {
	(void)rate, (void)channels, (void)bits, (void)buffer_ms;
	return true;
}
int audio_external_write(const void *frames, int count) {
	(void)frames;
	usleep(1000); // sixteen times as fast as the sound card
	return count;
}
void audio_external_end(void) {}
bool radio_is_playing(void) { return false; }
void radio_stop(void) {}
long config_get_int(const char *section, const char *key, long otherwise) {
	(void)section, (void)key;
	return otherwise;
}

// --- the card ---

static char root[256];

static const char *at(const char *name) {
	static char path[4][512];
	static int next;
	char *out = path[next++ & 3];
	snprintf(out, sizeof(path[0]), "%s/%s", root, name);
	return out;
}

static void put(const char *name, const void *data, size_t size) {
	FILE *f = fopen(at(name), "wb");
	if (!f || fwrite(data, 1, size, f) != size || fclose(f) != 0) {
		perror(name);
		exit(1);
	}
}

// The first byte of a file of `size` bytes: -1 when it is not there, -2 when
// it has another size.
static int first_byte(const char *name, long size) {
	FILE *f = fopen(at(name), "rb");
	if (!f) {
		return -1;
	}
	int c = fgetc(f);
	fseek(f, 0, SEEK_END);
	long got = ftell(f);
	fclose(f);
	return got == size ? c : -2;
}

static long file_size(const char *name) {
	struct stat st;
	return stat(at(name), &st) == 0 ? (long)st.st_size : -1;
}

static ino_t inode(const char *name) {
	struct stat st;
	return stat(at(name), &st) == 0 ? st.st_ino : 0;
}

#define RAM 0x2000

static void put_sav(const char *name, int first) {
	static unsigned char ram[RAM];
	memset(ram, 0, sizeof(ram));
	ram[0] = (unsigned char)first;
	put(name, ram, sizeof(ram));
}

static void put_rom(const char *name) {
	static unsigned char rom[0x8000];
	static const unsigned char code[] = {
		0x3E, 0x0A, 0xEA, 0x00, 0x00, // ld a,$0A / ld ($0000),a: cartridge RAM on
		0x3E, 0x10, 0xE0, 0x00,		  // loop: ld a,$10 / ldh ($00),a: A, B, Select, Start
		0xF0, 0x00, 0xF0, 0x00, 0x47, // ldh a,($00) twice / ld b,a
		0xCB, 0x40, 0x20, 0x05,		  // bit 0,b / jr nz,+5
		0x3E, 0x42, 0xEA, 0x00, 0xA0, // ld a,$42 / ld ($A000),a
		0xCB, 0x48, 0x20, 0xEB,		  // bit 1,b / jr nz,loop
		0x3E, 0x43, 0xEA, 0x00, 0xA0, // ld a,$43 / ld ($A000),a
		0x18, 0xE4,					  // jr loop
	};
	memset(rom, 0, sizeof(rom));
	memcpy(rom + 0x100, (const unsigned char[]){0x00, 0xC3, 0x50, 0x01}, 4); // nop / jp $0150
	memcpy(rom + 0x134, "SAVETEST", 8);
	rom[0x147] = 0x03; // MBC1, RAM, battery
	rom[0x149] = 0x02; // 8 KB of it
	unsigned char sum = 0;
	for (int i = 0x134; i <= 0x14C; i++) {
		sum = (unsigned char)(sum - rom[i] - 1);
	}
	rom[0x14D] = sum;
	memcpy(rom + 0x150, code, sizeof(code));
	put(name, rom, sizeof(rom));
}

// --- playing ---

static bool wait_for(bool (*what)(void), int ms) {
	for (int waited = 0; waited < ms; waited += 5) {
		if (what()) {
			return true;
		}
		usleep(5000);
	}
	return what();
}

static uint32_t frame_wanted;
static bool frames_passed(void) { return gearboy_frame_count() >= frame_wanted; }
static void play(uint32_t frames) {
	frame_wanted = gearboy_frame_count() + frames;
	CHECK(wait_for(frames_passed, 10000));
}

static void start(const char *rom) {
	CHECK(gearboy_start(at(rom), "test"));
	play(20);
}

static void press(uint16_t key) {
	gearboy_set_keys(key);
	play(10);
	gearboy_set_keys(0);
	play(2);
}

static int state_answer;
static bool state_answered(void) { return (state_answer = gearboy_take_state_result()) != 0; }
static int state(void (*request)(void)) {
	request();
	state_answer = 0;
	wait_for(state_answered, 3000);
	return state_answer;
}

#define SAV_Z "Games/Saves/GB/Zelda.gb.sav"
#define SAV_ZC "Games/Saves/GB/Zelda.gbc.sav"
#define OLD_Z "Games/Saves/Zelda.sav"

static void test_one_name(void) {
	put_rom("Games/GB/Zelda.gb");
	put_rom("Games/GB/Zelda.gbc");
	put_rom("Games/GBC/Zelda.gb");
	put_sav(OLD_Z, 0x77);
	put("Games/Saves/Zelda.state1", "old", 3);
	ino_t old = inode(OLD_Z);

	// Each starts from the old file, and none writes into it.
	start("Games/GB/Zelda.gb");
	press(GB_KEY_A);
	gearboy_stop();
	CHECK(first_byte(SAV_Z, RAM) == 0x42);
	start("Games/GB/Zelda.gbc");
	press(GB_KEY_B);
	gearboy_stop();
	CHECK(first_byte(SAV_ZC, RAM) == 0x43);
	CHECK(first_byte(SAV_Z, RAM) == 0x42);
	CHECK(first_byte(OLD_Z, RAM) == 0x77 && inode(OLD_Z) == old);

	// Its own once there is one.
	start("Games/GB/Zelda.gb");
	gearboy_set_paused(true);
	CHECK(state(gearboy_request_savestate) == 1);
	gearboy_stop();
	CHECK(first_byte(SAV_Z, RAM) == 0x42);
	CHECK(file_size("Games/Saves/Zelda.state1") == 3);
	CHECK(file_size("Games/Saves/GB/Zelda.gb.state1") > RAM);
	CHECK(file_size("Games/Saves/GBC/Zelda.gb.state1") == -1);
}

// The old save is in the cartridge, not only beside it: with a save state taken
// from it the byte is seen without the game writing anything.
static void test_old_taken_over(void) {
	start("Games/GBC/Zelda.gb");
	gearboy_set_paused(true);
	CHECK(state(gearboy_request_savestate) == 1);
	gearboy_stop();
	FILE *f = fopen(at("Games/Saves/GBC/Zelda.gb.state1"), "rb");
	bool found = false;
	int c, before = 0;
	while (f && (c = fgetc(f)) != EOF) {
		found = found || (before == 0x77 && c == 0);
		before = c;
	}
	if (f) {
		fclose(f);
	}
	CHECK(found);

	// A state of the old name loads as well.
	put_rom("Games/GB/b.gb");
	rename(at("Games/Saves/GBC/Zelda.gb.state1"), at("Games/Saves/b.state1"));
	start("Games/GB/b.gb");
	gearboy_set_paused(true);
	CHECK(state(gearboy_request_loadstate) == 2);
	gearboy_stop();
	CHECK(first_byte("Games/Saves/GB/b.gb.sav", RAM) == 0x77);
	CHECK(file_size("Games/Saves/b.state1") > RAM);
}

int main(int argc, char **argv) {
	if (argc < 2) {
		return 2;
	}
	snprintf(root, sizeof(root), "%s", argv[1]);
	gbdb_set_root(root);
	mkdir(at("Games"), 0777);
	mkdir(at("Games/GB"), 0777);
	mkdir(at("Games/GBC"), 0777);
	mkdir(at("Games/Saves"), 0777);

	test_one_name();
	test_old_taken_over();

	printf(failures ? "gbsave: %d FAILED\n" : "gbsave: ok\n", failures);
	return failures != 0;
}
