#include "ebookfonts.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/gui/fonts/fonts.h"
#include "src/system/core/respath.h"
#include "src/system/library/filetree.h"

#define EBOOK_FONT_DIR SONIX_RESOURCE_DIR "/fonts/ebook"
// Where the card's own set is copied to while a book is open, and the largest
// file of it taken: this is memory.
#define CARD_COPY_DIR "/tmp/sonix-ebook-fonts"
#define CARD_FACE_MAX (1024 * 1024)
// The interface's Japanese faces, which a Japanese book is set in.
#define JAPANESE_FONT_DIR SONIX_RESOURCE_DIR "/fonts"

// The four files, in the order ebookfonts_face() falls back through.
typedef enum {
	FACE_REGULAR = 0,
	FACE_ITALIC,
	FACE_BOLD,
	FACE_BOLD_ITALIC,
	FACE_COUNT,
} face_t;

static const char *const FACE_FILES[FACE_COUNT] = {
	"Literata-Regular.ttf",
	"Literata-Italic.ttf",
	"Literata-Bold.ttf",
	"Literata-BoldItalic.ttf",
};

// The reader's own, from the card.
static const char *const CARD_FILES[FACE_COUNT] = {
	"Bookerly-Regular.ttf",
	"Bookerly-Italic.ttf",
	"Bookerly-Bold.ttf",
	"Bookerly-BoldItalic.ttf",
};

// Zen Kaku Gothic has no italic: the slanted styles come back as missing and fall back
// to the upright ones.
static const char *const JAPANESE_FILES[FACE_COUNT] = {
	"japanese.otf",
	NULL,
	"japanese-bold.otf",
	NULL,
};

static const char *const *face_files = FACE_FILES;

static char font_dir[512];
static lv_font_t *faces[FACE_COUNT];
// Which faces have already been looked for and not found, so a book full of
// italics does not try to open a missing file on every paragraph. It must be
// cleared whenever the faces are -- hence a file static rather than a static
// local inside ebookfonts_face(), which close_faces() could not reach.
static bool tried[FACE_COUNT];
static int current_size = 20;
static bool have_regular;

static lv_font_t *open_face(face_t which, int size) {
	if (!face_files[which]) {
		return NULL;
	}
	char path[640];
	snprintf(path, sizeof(path), "%s/%s", font_dir, face_files[which]);
	if (access(path, R_OK) != 0) {
		return NULL;
	}
	// The style is NORMAL for every face on purpose: the slant and the weight
	// are in the file, which is the whole point of shipping four of them. Asking
	// FreeType to slant the regular one would produce a fifth thing that is
	// neither the publisher's italic nor the designer's.
	lv_font_t *font = lv_freetype_font_create(path, LV_FREETYPE_FONT_RENDER_MODE_BITMAP, (uint32_t)size,
											  LV_FREETYPE_FONT_STYLE_NORMAL);
	// A line of one and a half ems, the em box (0.12 below the baseline to 0.88
	// above) in the middle of it, is how Japanese prose is usually leaded,
	// whatever the face says of itself; the spacing setting adds to it as it does
	// to the other's.
	if (font && face_files == JAPANESE_FILES) {
		font->line_height = size * 3 / 2;
		font->base_line = size * 37 / 100;
	}
	return font;
}

static void close_faces(void) {
	for (int i = 0; i < FACE_COUNT; i++) {
		if (faces[i]) {
			lv_freetype_font_delete(faces[i]);
			faces[i] = NULL;
		}
		tried[i] = false;
	}
	have_regular = false;
}

// A set on the card is read from a copy in memory: FreeType keeps its files
// open, and the card could not be handed to a computer while a book is.
static bool card_faces(const char *sd_root) {
	bool regular = false;
	mkdir(CARD_COPY_DIR, 0700);
	for (int i = 0; sd_root && i < FACE_COUNT; i++) {
		char from[640], to[96];
		struct stat st;
		snprintf(from, sizeof(from), "%s/.local/fonts/%s", sd_root, CARD_FILES[i]);
		snprintf(to, sizeof(to), CARD_COPY_DIR "/%s", CARD_FILES[i]);
		if (lstat(from, &st) == 0 && S_ISREG(st.st_mode) && st.st_size <= CARD_FACE_MAX &&
			filetree_copy(from, to, NULL) && i == FACE_REGULAR) {
			regular = true;
		}
	}
	return regular;
}

bool ebookfonts_open(const char *sd_root, int size, bool japanese) {
	ebookfonts_close();

	current_size = size > 0 ? size : 20;
	if (!japanese && card_faces(sd_root)) {
		face_files = CARD_FILES;
		snprintf(font_dir, sizeof(font_dir), "%s", CARD_COPY_DIR);
		faces[FACE_REGULAR] = open_face(FACE_REGULAR, current_size);
		if (faces[FACE_REGULAR]) {
			have_regular = true;
			return true;
		}
	}
	face_files = japanese ? JAPANESE_FILES : FACE_FILES;

	snprintf(font_dir, sizeof(font_dir), "%s", japanese ? JAPANESE_FONT_DIR : EBOOK_FONT_DIR);
	faces[FACE_REGULAR] = open_face(FACE_REGULAR, current_size);
	have_regular = faces[FACE_REGULAR] != NULL;
	if (!have_regular) {
		fprintf(stderr, "ebook: no %s in %s; reading with the interface font\n", face_files[FACE_REGULAR], font_dir);
	}
	return have_regular;
}

void ebookfonts_close(void) {
	close_faces();
	font_dir[0] = '\0';
	filetree_remove(CARD_COPY_DIR);
}

bool ebookfonts_set_size(int size) {
	if (size <= 0 || size == current_size) {
		return have_regular;
	}

	// Which faces were in use, so the same ones come back at the new size and
	// no more: a book with no bold does not acquire the bold face because the
	// reader changed size.
	bool wanted[FACE_COUNT];
	for (int i = 0; i < FACE_COUNT; i++) {
		wanted[i] = faces[i] != NULL;
	}

	close_faces();
	current_size = size;
	for (int i = 0; i < FACE_COUNT; i++) {
		if (wanted[i]) {
			faces[i] = open_face((face_t)i, current_size);
		}
	}
	have_regular = faces[FACE_REGULAR] != NULL;
	return have_regular;
}

int ebookfonts_size(void) { return current_size; }
bool ebookfonts_present(void) { return have_regular; }

// Loads a face the first time the book asks for it. `tried` is what stops a
// missing file being opened again on every paragraph; close_faces() clears it.
static lv_font_t *face_or_load(face_t which) {
	if (faces[which]) {
		return faces[which];
	}
	if (tried[which]) {
		return NULL;
	}
	tried[which] = true;
	faces[which] = open_face(which, current_size);
	return faces[which];
}

const lv_font_t *ebookfonts_face(bool bold, bool italic) {
	if (!have_regular) {
		// No book face at all: the interface font, which has no italic of its
		// own either. A book is still readable; it is simply not set the way
		// its publisher set it.
		return &font_ui_20;
	}

	if (bold && italic) {
		lv_font_t *f = face_or_load(FACE_BOLD_ITALIC);
		if (f) {
			return f;
		}
		// The order the markdown asks for: italic before bold, because losing
		// the slant of a title is more noticeable than losing its weight.
		f = face_or_load(FACE_ITALIC);
		if (f) {
			return f;
		}
		f = face_or_load(FACE_BOLD);
		if (f) {
			return f;
		}
		return faces[FACE_REGULAR];
	}
	if (italic) {
		lv_font_t *f = face_or_load(FACE_ITALIC);
		return f ? f : faces[FACE_REGULAR];
	}
	if (bold) {
		lv_font_t *f = face_or_load(FACE_BOLD);
		return f ? f : faces[FACE_REGULAR];
	}
	return faces[FACE_REGULAR];
}
