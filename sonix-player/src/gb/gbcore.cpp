// The C facade over Gearboy. See gbcore.h.
//
// The only C++ file written here: everything under src/gb/core is upstream
// Gearboy, verbatim but for one change told in src/gb/README.md, so that updating
// it is a copy and not a merge.

#include "gbcore.h"

#include <new>
#include <sstream>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>

#include "core/Cartridge.h"
#include "core/GearboyCore.h"
#include "core/Memory.h"
#include "core/MemoryRule.h"
#include "core/definitions.h"
#include "core/memory_stream.h"

// Gearboy expects the host program to define this: its Log_func() checks it to
// decide whether to stay quiet. True here because the player has no console to
// print to, and a printf per core event on the emulation thread would cost more
// than the emulation.
bool g_mcp_stdio_mode = true;

struct gb_core {
	GearboyCore *core;
	char name[24];
	int sample_rate;
	// Key state from the previous frame: the core wants press/release edges
	// while callers pass a full state mask, so the difference is taken here.
	uint16_t keys;
	// The core always needs somewhere to put audio, even when the caller does
	// not want it: passing NULL would still be written through.
	s16 scratch[GB_AUDIO_MAX_SAMPLES];
};

// The order does not affect correctness, only readability: the same eight
// Gameboy_Keys values, listed the way a thumb reaches them.
static const struct {
	uint16_t bit;
	Gameboy_Keys key;
} KEY_MAP[] = {
	{GB_KEY_UP, Up_Key},		 {GB_KEY_DOWN, Down_Key},	  {GB_KEY_LEFT, Left_Key},
	{GB_KEY_RIGHT, Right_Key},   {GB_KEY_A, A_Key},			  {GB_KEY_B, B_Key},
	{GB_KEY_SELECT, Select_Key}, {GB_KEY_START, Start_Key},
};

extern "C" {

gb_core_t *gb_core_create(void) {
	gb_core_t *wrap = new (std::nothrow) gb_core_t;
	if (!wrap) {
		return NULL;
	}
	memset(wrap, 0, sizeof(*wrap));
	wrap->sample_rate = 44100;

	wrap->core = new (std::nothrow) GearboyCore();
	if (!wrap->core) {
		delete wrap;
		return NULL;
	}

	// RGB565 straight from the core: it is the framebuffer format, so no
	// per-pixel conversion is left between the emulator and the panel.
	wrap->core->Init(GB_PIXEL_RGB565);

	// No Super Game Boy. Two calls rather than one, deliberately:
	//
	//   SetSGBEnabled(false)  turns the mode off entirely. This is the one that
	//       matters: without it an SGB-enhanced cartridge (ROM byte 0x146 equal
	//       to 3) enables it by itself, and RenderSGBFrame() starts writing
	//       256x224 into a 160x144 buffer -- 68 KB past the end, every frame.
	//   SetSGBBorder(false)   drops the border. If SGB is ever re-enabled, with
	//       the border off the core draws into its own buffer and copies out
	//       160x144: same path, without the overrun.
	//
	// Both must be set before loading the ROM, where m_bSGB is computed.
	//
	// Nothing is lost as the page stands: the SGB border is 256x224 while the
	// game view is sized for 160x144 at 3x. An SGB game still runs, in plain
	// Game Boy mode, which is how it ran on a Game Boy.
	wrap->core->SetSGBEnabled(false);
	wrap->core->SetSGBBorder(false);

	return wrap;
}

void gb_core_destroy(gb_core_t *wrap) {
	if (!wrap) {
		return;
	}
	delete wrap->core;
	delete wrap;
}

bool gb_core_load_file(gb_core_t *wrap, const char *path, bool force_dmg) {
	if (!wrap || !path || !path[0]) {
		return false;
	}
	if (!wrap->core->LoadROM(path, force_dmg)) {
		return false;
	}

	// After the load, not before: loading a ROM rebuilds the audio unit, so a
	// sample rate set earlier would be lost.
	wrap->core->SetSoundSampleRate(wrap->sample_rate);

	const char *name = wrap->core->GetCartridge() ? wrap->core->GetCartridge()->GetName() : "";
	snprintf(wrap->name, sizeof(wrap->name), "%s", name ? name : "");
	wrap->keys = 0;
	return true;
}

const char *gb_core_rom_name(gb_core_t *wrap) { return wrap ? wrap->name : ""; }

bool gb_core_is_color(gb_core_t *wrap) { return wrap ? wrap->core->IsCGB() : false; }

// The mapper of a cartridge that keeps its RAM, or NULL. The MBC6 keeps its
// flash, battery or not: the same question GearboyCore::SaveRam() asks.
static MemoryRule *battery_rule(gb_core_t *wrap) {
	if (!wrap || !wrap->core->GetCartridge()->IsLoadedROM()) {
		return NULL;
	}
	MemoryRule *rule = wrap->core->GetMemory()->GetCurrentRule();
	bool kept = rule && (wrap->core->GetCartridge()->HasBattery() || rule->GetMapperType() == Cartridge::CartridgeMBC6);
	return kept ? rule : NULL;
}

// A whole file, in a buffer to free(): NULL unless it is a regular one, not
// empty, of `largest` bytes at the most, and read to its end. The size is asked
// before anything is read or allocated: what lies on the card under the name of
// a save can be anything.
static uint8_t *read_file(const char *path, size_t largest, size_t *size) {
	struct stat st;
	if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || (uint64_t)st.st_size > largest) {
		return NULL;
	}
	*size = (size_t)st.st_size;
	uint8_t *data = static_cast<uint8_t *>(malloc(*size));
	FILE *f = data ? fopen(path, "rb") : NULL;
	bool ok = f && fread(data, 1, *size, f) == *size;
	if (f) {
		fclose(f);
	}
	if (!ok) {
		free(data);
		data = NULL;
	}
	return data;
}

// The most RAM a header can declare, and more than any clock saved after it.
#define RAM_DECLARED_MAX 0x20000
#define RAM_CLOCK_MAX 64

// Read here rather than by GearboyCore::LoadRam(), for the size. A cartridge can
// declare more RAM than its mapper has (Cartridge.cpp keeps to what is there),
// and its .sav is then as large as declared, here in the past and in other
// emulators: what the mapper has no room for is left out, and a clock after it
// kept. The rules refuse a file of any other size than theirs.
//
// The largest save is as much RAM as a header can declare and a clock, or for
// the MBC6, which keeps its flash as well, all that its rule has.
bool gb_core_load_ram(gb_core_t *wrap, const char *path) {
	MemoryRule *rule = battery_rule(wrap);
	if (!rule) {
		return false;
	}
	size_t room = rule->GetRamSize(), size = 0;
	uint8_t *data = read_file(path, MAX(room, (size_t)RAM_DECLARED_MAX) + RAM_CLOCK_MAX, &size);
	if (!data) {
		return false;
	}

	int header = wrap->core->GetCartridge()->GetRAMSize();
	size_t declared = header == 0x04 ? RAM_DECLARED_MAX : header == 0x05 ? 0x10000 : 0;
	if (declared > room && size >= declared) {
		memmove(data + room, data + declared, size - declared);
		size -= declared - room;
	}
	memory_input_stream stream(reinterpret_cast<const char *>(data), size);
	bool ok = rule->LoadRam(stream, static_cast<s32>(size));
	free(data);
	return ok;
}

// Into memory rather than through GearboyCore::SaveRam(), which empties the
// file on the card before it writes the new one and does not say whether it
// could.
uint8_t *gb_core_ram_image(gb_core_t *wrap, size_t *size) {
	MemoryRule *rule = battery_rule(wrap);
	if (!rule) {
		return NULL;
	}
	std::ostringstream stream;
	rule->SaveRam(stream);
	const std::string bytes = stream.str();
	uint8_t *image = bytes.empty() ? NULL : static_cast<uint8_t *>(malloc(bytes.size()));
	if (image) {
		memcpy(image, bytes.data(), bytes.size());
		*size = bytes.size();
	}
	return image;
}

uint32_t gb_core_ram_sum(gb_core_t *wrap) {
	MemoryRule *rule = battery_rule(wrap);
	const u8 *ram = rule ? rule->GetRamBanks() : NULL;
	size_t size = ram ? rule->GetRamSize() : 0;
	uint32_t sum = 2166136261u; // FNV-1a
	for (size_t i = 0; i < size; i++) {
		sum = (sum ^ ram[i]) * 16777619u;
	}
	return sum;
}

// The state is serialised through a memory buffer instead of the std::ofstream
// Gearboy would use on its own.
//
// The reason is the card. Serialisation is hundreds of small stream.write()
// calls -- a register, a byte, a block -- and on an ofstream opened on the
// microSD each one eventually becomes a real write. Serialising into RAM and
// handing it over with a single fwrite turns hundreds of trips to the card into
// one.
//
// Gearboy already supports this: SaveState(buffer, size, screenshot) with a
// NULL buffer computes the size, and with a real buffer fills it. That is two
// serialisations instead of one, but both in memory, which on this device is
// orders of magnitude faster than the card.
//
// The last argument is the embedded thumbnail: false, since it is another 92 KB
// per state and this menu does not show it.
uint8_t *gb_core_state_image(gb_core_t *wrap, size_t *size) {
	*size = 0;
	if (!wrap || !wrap->core->GetCartridge() || !wrap->core->SaveState(NULL, *size, false) || *size == 0) {
		return NULL;
	}
	uint8_t *image = static_cast<uint8_t *>(malloc(*size));
	if (image && !wrap->core->SaveState(image, *size, false)) {
		free(image);
		image = NULL;
	}
	return image;
}

// The same in reverse: the file is read in one go and handed to the core,
// rather than letting it read a field at a time off the card. Gearboy's own
// states may carry a picture of the screen, for which there is room on top of
// what this core saves.
#define STATE_PICTURE_MAX 0x20000

bool gb_core_load_state(gb_core_t *wrap, const char *path) {
	size_t size = 0;
	if (!wrap || !wrap->core->GetCartridge() || !wrap->core->SaveState(NULL, size, false)) {
		return false;
	}
	uint8_t *data = read_file(path, size + STATE_PICTURE_MAX, &size);
	bool ok = data && wrap->core->LoadState(data, size);
	free(data);
	return ok;
}

void gb_core_set_keys(gb_core_t *wrap, uint16_t mask) {
	if (!wrap) {
		return;
	}

	uint16_t changed = (uint16_t)(mask ^ wrap->keys);
	if (!changed) {
		return;
	}

	for (size_t i = 0; i < sizeof(KEY_MAP) / sizeof(KEY_MAP[0]); i++) {
		if (!(changed & KEY_MAP[i].bit)) {
			continue;
		}
		if (mask & KEY_MAP[i].bit) {
			wrap->core->KeyPressed(KEY_MAP[i].key);
		} else {
			wrap->core->KeyReleased(KEY_MAP[i].key);
		}
	}

	wrap->keys = mask;
}

void gb_core_set_sample_rate(gb_core_t *wrap, int rate) {
	if (wrap) {
		wrap->sample_rate = rate;
		wrap->core->SetSoundSampleRate(rate);
	}
}

void gb_core_run_frame(gb_core_t *wrap, uint16_t *pixels, int16_t *audio, int *audio_samples) {
	if (!wrap) {
		return;
	}

	int count = 0;
	s16 *sink = audio ? reinterpret_cast<s16 *>(audio) : wrap->scratch;
	wrap->core->RunToVBlank(reinterpret_cast<u16 *>(pixels), sink, &count, false, NULL, pixels != NULL);

	if (audio_samples) {
		// How many the core produced, not how many were copied out: the APU
		// runs inside the CPU loop regardless, and this count is what paces
		// time (738 per channel at 59.7 frames per second).
		*audio_samples = count;
	}
}

void gb_core_set_dmg_palette(gb_core_t *wrap, const uint8_t colors[4][3]) {
	if (!wrap || !colors) {
		return;
	}
	GB_Color c[4];
	for (int i = 0; i < 4; i++) {
		c[i].red = colors[i][0];
		c[i].green = colors[i][1];
		c[i].blue = colors[i][2];
	}
	wrap->core->SetDMGPalette(c[0], c[1], c[2], c[3]);
}

void gb_core_set_color_correction(gb_core_t *wrap, bool enabled) {
	if (wrap) {
		wrap->core->EnableColorCorrection(enabled);
	}
}

bool gb_core_set_bootroms(gb_core_t *wrap, const char *dmg_path, const char *cgb_path) {
	if (!wrap || !dmg_path || !cgb_path) {
		return false;
	}
	// The files are checked here because Memory::LoadBootroom only logs when a
	// file is missing, and enabling a boot ROM that never loaded gives a white
	// screen when the game starts.
	FILE *a = fopen(dmg_path, "rb");
	FILE *b = fopen(cgb_path, "rb");
	bool ok = a != NULL && b != NULL;
	if (a) {
		fclose(a);
	}
	if (b) {
		fclose(b);
	}
	if (!ok) {
		return false;
	}
	Memory *mem = wrap->core->GetMemory();
	if (!mem) {
		return false;
	}
	mem->LoadBootromDMG(dmg_path);
	mem->LoadBootromGBC(cgb_path);
	mem->EnableBootromDMG(true);
	mem->EnableBootromGBC(true);
	return true;
}

const char *gb_core_build(void) {
#ifdef PERFORMANCE
	return "Gearboy PERFORMANCE (75 machine cycles between updates)";
#else
	return "Gearboy accurate (one machine cycle at a time)";
#endif
}

} // extern "C"
