#include "jpeginfo.h"

#include <stdio.h>
#include <string.h>
#include <strings.h> // strcasecmp

// Start Of Frame markers. The progressive ones are the second column: SOF2 and
// its arithmetic and hierarchical relatives, all of which the scaled decoder
// refuses. Everything else in the C0..CF block that is not a frame header --
// DHT (C4), JPG (C8), DAC (CC) -- is skipped like an ordinary segment.
static bool is_frame_marker(unsigned char m) {
	if (m == 0xC4 || m == 0xC8 || m == 0xCC) {
		return false;
	}
	return m >= 0xC0 && m <= 0xCF;
}

static bool is_progressive_marker(unsigned char m) {
	return m == 0xC2 || m == 0xC6 || m == 0xCA || m == 0xCE;
}

// Walks the segments up to the frame header. By seeking over them and not by
// reading them: a camera's preview or a colour profile ahead of it can be a
// hundred kilobytes.
static bool read_frame(FILE *f, jpeg_info_t *out) {
	if (getc(f) != 0xFF || getc(f) != 0xD8) {
		return false; // no SOI: not a JPEG
	}
	while (getc(f) == 0xFF) { // else out of step with the segments, or the end
		// Any number of fill bytes may precede the marker itself.
		int marker;
		do {
			marker = getc(f);
		} while (marker == 0xFF);

		// The standalone markers carry no length: restart intervals, SOI, EOI
		// and TEM. Nothing follows them to skip.
		if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD9)) {
			continue;
		}
		if (marker == EOF || marker == 0xDA) {
			return false; // the scan begins and no frame header was found
		}

		// SOFn payload: length(2), precision(1), height(2), width(2).
		unsigned char head[7];
		bool frame = is_frame_marker((unsigned char)marker);
		size_t wanted = frame ? sizeof(head) : 2;
		if (fread(head, 1, wanted, f) != wanted) {
			return false;
		}
		int length = (head[0] << 8) | head[1]; // counts itself
		if (length < (int)wanted) {
			return false;
		}
		if (frame) {
			out->height = (head[3] << 8) | head[4];
			out->width = (head[5] << 8) | head[6];
			out->progressive = is_progressive_marker((unsigned char)marker);
			return out->width > 0 && out->height > 0;
		}
		if (fseek(f, length - 2, SEEK_CUR) != 0) {
			return false;
		}
	}
	return false;
}

bool jpeg_info_read(const char *path, jpeg_info_t *out) {
	if (out) {
		memset(out, 0, sizeof(*out));
	}
	if (!path || !path[0] || !out) {
		return false;
	}

	FILE *f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	bool ok = read_frame(f, out);
	fclose(f);
	return ok;
}

bool jpeg_info_memory(const void *data, size_t size, jpeg_info_t *out) {
	memset(out, 0, sizeof(*out));
	FILE *f = size ? fmemopen((void *)data, size, "rb") : NULL;
	if (!f) {
		return false;
	}
	bool ok = read_frame(f, out);
	fclose(f);
	return ok;
}

bool jpeg_info_has_extension(const char *name) {
	if (!name) {
		return false;
	}
	const char *dot = strrchr(name, '.');
	if (!dot) {
		return false;
	}
	return strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0;
}
