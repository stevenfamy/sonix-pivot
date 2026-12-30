#include "radio_globe.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "globe.h"
#include "radio_geodata.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"

#define GLOBE_SCALE 2 // drawn half as fine as the screen: the facets are the look of it
#define GLOBE_FOOT 110 // from the station to the bottom of the screen
#define LEFT 29		  // level with the rows of the Metro lists
#define SONG_DOWN 104 // from the top of the words
#define WHERE_DOWN 150
#define GLOBE_DOWN 246
#define FLAG_GAP 12
#define NAME_TAIL 16 // a "g" reaches below its line
#define RAD (3.14159265358979323846 / 180.0)

struct radio_horizon {
	lv_obj_t *box, *words, *name, *song, *flag, *where, *globe;
	int wide;
	char name_text[256]; // as the station writes it
	radio_station_t at;
	bool placed;
	char place[192]; // "Jakarta, Indonesia"
};

// One for every horizon: they are all of the one station.
static uint16_t flag_data[FLAG_WIDTH * FLAG_HEIGHT];
static const lv_image_dsc_t flag_image = {
	.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
			   .w = FLAG_WIDTH, .h = FLAG_HEIGHT, .stride = FLAG_WIDTH * 2},
	.data_size = sizeof(flag_data), .data = (const uint8_t *)flag_data,
};

static bool has_coordinates(const radio_station_t *station) {
	// 0, 0 is a station that says nothing, and not one in the Gulf of Guinea.
	return station->has_coordinates && (station->latitude || station->longitude) &&
		   fabs(station->latitude) <= 90 && fabs(station->longitude) <= 180;
}

static const char *nearest_city(const radio_station_t *location) {
	if (!has_coordinates(location)) return NULL;
	const double lat = location->latitude * RAD;
	const double sin_lat = sin(lat), cos_lat = cos(lat);
	double best = cos(0.4 * RAD); // about 45 km
	const char *name = NULL;
	for (size_t i = 0; i < sizeof(cities) / sizeof(cities[0]); i++) {
		if (location->country[0] && strcasecmp(location->country, cities[i].code) != 0) continue;
		double city_lat = cities[i].lat / 100.0;
		if (fabs(location->latitude - city_lat) > 0.4) continue;
		double lon_distance = (location->longitude - cities[i].lon / 100.0) * RAD;
		double match = sin_lat * sin(city_lat * RAD) + cos_lat * cos(city_lat * RAD) * cos(lon_distance);
		if (match > best) {
			best = match;
			name = cities[i].name;
		}
	}
	return name;
}

static bool country_center(const char *code, float *latitude, float *longitude) {
	for (size_t i = 0; i < sizeof(centroids) / sizeof(centroids[0]); i++) {
		if (strcasecmp(code, centroids[i].code) == 0) {
			*latitude = centroids[i].lat / 100.0f;
			*longitude = centroids[i].lon / 100.0f;
			return true;
		}
	}
	return false;
}

// Its flag, where there is one of it, and its name.
static const char *load_flag(const radio_station_t *location, bool *found) {
	*found = false;
	for (size_t i = 0; i < sizeof(countries) / sizeof(countries[0]); i++) {
		if (strcasecmp(location->country, countries[i].code) != 0) continue;
		const uint8_t *indices = flag_pixels + i * FLAG_WIDTH * FLAG_HEIGHT / 2;
		for (int j = 0; j < FLAG_WIDTH * FLAG_HEIGHT; j += 2) {
			uint8_t pair = indices[j / 2];
			flag_data[j] = flag_palettes[i][pair >> 4];
			flag_data[j + 1] = flag_palettes[i][pair & 15];
		}
		*found = true;
		return countries[i].name;
	}
	return location->country_name[0] ? location->country_name : location->country;
}

void radio_globe_point(lv_obj_t *globe, const radio_station_t *station, bool animate) {
	float lat = station->latitude, lon = station->longitude;
	if (has_coordinates(station)) {
		globe_set_location(globe, lat, lon, animate);
	} else if (country_center(station->country, &lat, &lon)) {
		globe_set_country(globe, station->country, lat, lon, animate);
	} else {
		globe_clear_location(globe);
	}
}

static lv_obj_t *add_label(lv_obj_t *parent, int x, int y, int wide, const lv_font_t *font) {
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_text(label, "");
	lv_obj_set_pos(label, x, y);
	lv_obj_set_width(label, wide);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_style_text_color(label, lv_color_white(), 0);
	scrolltext_apply(label);
	return label;
}

static lv_obj_t *add_box(lv_obj_t *parent, int width, int height) {
	lv_obj_t *box = lv_obj_create(parent);
	lv_obj_remove_style_all(box);
	lv_obj_set_size(box, width, height);
	lv_obj_set_clickable(box, false);
	lv_obj_set_scrollable(box, false);
	return box;
}

radio_horizon_t *radio_horizon_create(lv_obj_t *parent, int width, int height, int top, void (*tapped)(void)) {
	radio_horizon_t *h = calloc(1, sizeof(*h));
	if (!h) return NULL;
	h->wide = width - 2 * LEFT;
	h->box = add_box(parent, width, height);
	lv_obj_set_hidden(h->box, true);

	// Its middle, where the station is, stands clear of the bottom, and the top
	// comes up to the words: so the shorter the screen, the smaller the world.
	int globe_y = top + GLOBE_DOWN;
	int across = 2 * (height - GLOBE_FOOT - globe_y) / GLOBE_SCALE;
	int seen_w = LV_MIN(LV_ROUND_UP(width, GLOBE_SCALE) / GLOBE_SCALE, across);
	int seen_h = LV_MIN(LV_ROUND_UP(height - globe_y, GLOBE_SCALE) / GLOBE_SCALE, across);
	h->globe = globe_create(h->box, across, seen_w, seen_h);
	if (h->globe) {
		lv_obj_set_size(h->globe, seen_w * GLOBE_SCALE, seen_h * GLOBE_SCALE);
		lv_obj_align(h->globe, LV_ALIGN_TOP_MID, 0, globe_y);
		lv_obj_set_clickable(h->globe, tapped != NULL);
		globe_on_tap(h->globe, tapped);
	}

	h->words = add_box(h->box, width, globe_y - top);
	lv_obj_set_y(h->words, top);
	h->name = add_label(h->words, LEFT, 0, h->wide, fonts_metro(true));
	lv_obj_set_style_pad_bottom(h->name, NAME_TAIL, 0);
	h->song = add_label(h->words, LEFT, SONG_DOWN, h->wide, fonts_metro_row());
	h->where = add_label(h->words, LEFT, WHERE_DOWN, h->wide, &font_ui_20);
	lv_obj_set_style_text_color(h->where, theme()->text_secondary, 0);
	h->flag = lv_image_create(h->words);
	lv_image_set_src(h->flag, &flag_image);
	lv_obj_set_pos(h->flag, LEFT, WHERE_DOWN + (lv_font_get_line_height(&font_ui_20) - FLAG_HEIGHT) / 2);
	lv_obj_set_hidden(h->flag, true);
	return h;
}

// The station's name in the largest size it fits in, on the one line whichever
// that is. One too long for them all scrolls.
static void show_name(radio_horizon_t *h, const char *name) {
	if (strcmp(name, h->name_text) == 0) return;
	snprintf(h->name_text, sizeof(h->name_text), "%s", name);
	char text[sizeof(h->name_text)];
	metro_lower(name, text, sizeof(text));
	const lv_font_t *const large = fonts_metro(true);
	const lv_font_t *font = large;
	lv_point_t size;
	lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	if (size.x > h->wide) font = fonts_metro_fit();
	lv_obj_set_style_text_font(h->name, font, 0);
	lv_obj_set_y(h->name, (lv_font_get_line_height(large) - large->base_line) - (lv_font_get_line_height(font) - font->base_line));
	scrolltext_set(h->name, text);
	scrolltext_remeasure(h->name);
}

static void show_place(radio_horizon_t *h, const radio_station_t *station) {
	if (h->placed && !strcmp(station->country, h->at.country) && !strcmp(station->country_name, h->at.country_name) &&
		!strcmp(station->region, h->at.region) && station->has_coordinates == h->at.has_coordinates &&
		(!station->has_coordinates ||
		 (station->latitude == h->at.latitude && station->longitude == h->at.longitude))) return;
	bool turn = h->placed;
	h->at = *station;
	h->placed = true;

	bool flag;
	char country[sizeof(station->country_name)];
	radio_country_label(load_flag(station, &flag), station->country, country, sizeof(country));
	const char *place = nearest_city(station);
	if (!place) place = station->region;
	bool apart = *place && strcasecmp(place, country) != 0;
	snprintf(h->place, sizeof(h->place), "%s%s%s", apart ? place : "", apart && country[0] ? ", " : "", country);
	if (!h->place[0]) snprintf(h->place, sizeof(h->place), "%s", tr("radio_location_unknown"));

	lv_obj_set_hidden(h->flag, !flag);
	lv_obj_invalidate(h->flag);
	int in = flag ? FLAG_WIDTH + FLAG_GAP : 0;
	lv_obj_set_x(h->where, LEFT + in);
	lv_obj_set_width(h->where, h->wide - in);
	radio_globe_point(h->globe, station, turn);
}

// "Jakarta, Indonesia · live · MP3 320". A lossy station is quoted by its
// bitrate, a lossless one by depth and rate like a track from the card. The codec
// is the decoder's, not the directory's claim, so nothing until there is one. It
// is left out where the line would have to scroll for it: the controls say it too.
static void show_where(radio_horizon_t *h, const radio_now_t *now) {
	char text[sizeof(h->place) + 96], live[32] = "";
	if (now->playing && !now->connecting) metro_lower(tr("player_live"), live, sizeof(live));
	int at = snprintf(text, sizeof(text), "%s%s%s", h->place, live[0] ? " · " : "", live);
	if (live[0] && now->codec[0]) {
		if (now->bits > 0 && now->sample_rate > 0) {
			snprintf(text + at, sizeof(text) - at, " · %s %d/%g", now->codec, now->bits, now->sample_rate / 1000.0);
		} else if (now->bitrate > 0) {
			snprintf(text + at, sizeof(text) - at, " · %s %d", now->codec, now->bitrate);
		} else {
			snprintf(text + at, sizeof(text) - at, " · %s", now->codec);
		}
		lv_point_t size;
		lv_text_get_size(&size, text, &font_ui_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x > lv_obj_get_style_width(h->where, 0)) text[at] = '\0';
	}
	scrolltext_set(h->where, text);
}

void radio_horizon_show(radio_horizon_t *h, const device_state_t *state) {
	radio_station_t station;
	if (!h || !radio_current_station(&station)) return;
	radio_now_t now;
	radio_get_now(&now);
	show_name(h, state->metadata.title);
	scrolltext_set(h->song, state->metadata.artist);
	show_place(h, &station);
	show_where(h, &now);
	lv_obj_set_hidden(h->box, false);
}

void radio_horizon_hide(radio_horizon_t *h) {
	if (!h || lv_obj_is_hidden(h->box)) return;
	lv_obj_set_hidden(h->box, true);
	globe_set_active(h->globe, false);
	h->placed = false;
}

void radio_horizon_words(radio_horizon_t *h, bool on) {
	if (h) lv_obj_set_hidden(h->words, !on);
}

void radio_horizon_tick(radio_horizon_t *h, bool active) {
	if (!h || lv_obj_is_hidden(h->box)) return;
	globe_set_active(h->globe, active);
	if (active && power_screen_is_on()) globe_update_daylight(h->globe);
}
