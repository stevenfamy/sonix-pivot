#include "creditspage.h"

#include <stdio.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

lv_obj_t *creditspage_screen;

static lv_obj_t *container;

// Only what the README, a licence or a source file in the repository says.
// `what` is a tag, or a word that is the same in every language. An entry with
// `name` alone is a heading.
typedef struct {
	const char *name;
	const char *what;
	const char *who;
	const char *link;
} credit_t;

static const credit_t CREDITS[] = {
	{"Sonix Pivot", "credits_pivot", "stevenfamy", "github.com/stevenfamy/sonix-pivot"},
	{"Sonix Visualiser", "credits_visualiser", "Joseph Malam", "github.com/josephmalam/sonix-visualiser"},
	{"Sonix Player", "credits_sonix_player", NULL, "github.com/Tartarus6/sonix-player"},
	{"funeOS", "credits_look", "seilent", "github.com/seilent/funeos"},
	{"Gearboy", "Game Boy", "Ignacio Sánchez", "github.com/drhelius/Gearboy"},

	{.name = "credits_fonts"},
	{"Selawik", NULL, "Microsoft", "github.com/microsoft/Selawik"},
	{"Caveat", "credits_cassette_label", "The Caveat Project Authors", "github.com/googlefonts/caveat"},
	{"Zen Kaku Gothic New", "日本語", "The Zen Project Authors", "github.com/googlefonts/zen-kakugothic"},
	{"Noto Sans", "中文 ไทย العربية", "The Noto Project Authors", "github.com/notofonts"},
	{"Literata", "books", "The Literata Project Authors", "github.com/googlefonts/literata"},
	{"Pretendard", "한국어", "Kil Hyung-jin", NULL},

	{.name = "credits_icons"},
	{"Lucide", "credits_lucide", NULL, "lucide.dev"},
	{"Natural Earth", "credits_globe", NULL, NULL},
	{"flag-icons", "credits_flags", NULL, NULL},

	{.name = "credits_online"},
	{"Deezer", "musicsettings_artist_photos", NULL, "www.deezer.com"},
	{"TheAudioDB", "musicsettings_artist_photos", NULL, "www.theaudiodb.com"},
	{"MusicBrainz", "credits_artist_names", NULL, "musicbrainz.org"},
	{"Wikipedia", "credits_biographies", "CC BY-SA 4.0", "www.wikipedia.org"},
	{"Wikidata", "credits_biographies", "CC0 1.0", "www.wikidata.org"},
	{"LRCLIB", "trackmenu_lyrics", NULL, "lrclib.net"},
	{"Radio Browser", "credits_radio_stations", NULL, "www.radio-browser.info"},
	{"Apple Podcasts", "podcasts", NULL, NULL},
	{"AutoEq", "credits_headphones", NULL, "github.com/jaakkopasanen/AutoEq"},

	{.name = "credits_libraries"},
	{"LVGL", "credits_interface", "LVGL Kft", "github.com/lvgl/lvgl"},
	{"FreeType", "credits_fonts", "The FreeType Project", "www.freetype.org"},
	{"SQLite", "credits_database", NULL, "sqlite.org"},
	{"dr_flac, dr_mp3", "FLAC, MP3", "David Reid", "github.com/mackron/dr_libs"},
	{"minimp3", "MP3", NULL, "github.com/lieff/minimp3"},
	{"stb", "Ogg Vorbis, JPEG, PNG", "Sean Barrett", "nothings.org/stb"},
	{"Ogg, Opus, opusfile", "Opus", "Xiph.Org Foundation", "opus-codec.org"},
	{"WavPack", NULL, "David Bryant", "www.wavpack.com"},
	{"ALAC", "Apple Lossless", "David Hammerton", "crazney.net/programs/itunes/alac.html"},
	{"FFmpeg", "Monkey's Audio", "Benjamin Zores, Dave Chapman", NULL},
	{"TJpgDec", "JPEG", "ChaN", NULL},
	{"miniz", "PNG", "Rich Geldreich, RAD Game Tools, Valve Software", NULL},
	{"libwebp", "WebP", "Google", "developers.google.com/speed/webp"},
	{"Gb_Snd_Emu", "Game Boy", "Shay Green", "www.slack.net/~ant"},
	{"lv_ime_jp_lite", "credits_japanese_input", "fukuen", "github.com/fukuen/lvgl"},
	{"SKK-JISYO.S", "credits_japanese_input", "skk-dev", "github.com/skk-dev"},

	{.name = "system"},
	{"hiby-custom-kernel", "Linux", "Jepl4r", "github.com/Jepl4r/hiby-custom-kernel"},
	{"OpenSSL", NULL, NULL, "github.com/openssl/openssl"},
	{"FDK AAC", "AAC", NULL, "github.com/mstorsjo/fdk-aac"},
	{"libsndfile", NULL, NULL, "github.com/libsndfile/libsndfile"},
	{"pupnp", "DLNA", NULL, "github.com/pupnp/pupnp"},
	{"bluealsa", "Bluetooth", NULL, NULL},
	{"NTFS-3G", NULL, NULL, "github.com/tuxera/ntfs-3g"},
	{"thttpd", "wifitransfer_title", NULL, NULL},

	{.name = "credits_thanks"},
	{"Tartarus6, noisetta, endgame47, hkhrithik007", "credits_community", NULL, NULL},
};

static lv_obj_t *add_text(const char *text, const lv_font_t *font, lv_style_t *style) {
	lv_obj_t *label = lv_label_create(container);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_add_style(label, style, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_label_set_text(label, text);
	return label;
}

static void fill_cb(lv_event_t *e) {
	(void)e;
	if (lv_obj_get_child_count(container) > 0) {
		return;
	}
	for (size_t i = 0; i < sizeof(CREDITS) / sizeof(CREDITS[0]); i++) {
		const credit_t *c = &CREDITS[i];
		if (!c->what && !c->who && !c->link) {
			settingsrow_heading(container, c->name);
			continue;
		}
		lv_obj_set_style_pad_top(add_text(c->name, fonts_metro_row(), &theme_style_text), 16, 0);
		if (c->what || c->who) {
			char line[256];
			snprintf(line, sizeof(line), "%s%s%s", c->what ? tr(c->what) : "", c->what && c->who ? " · " : "",
					 c->who ? c->who : "");
			add_text(line, fonts_metro_line(), &theme_style_text_dim);
		}
		if (c->link) {
			add_text(c->link, fonts_metro_line(), &theme_style_accent_text);
		}
	}
}

static void empty_cb(lv_event_t *e) {
	(void)e;
	lv_obj_clean(container);
}

void creditspage_init(gui_config_t *cfg) {
	creditspage_screen = lv_obj_create(NULL);
	container = settingsrow_page(creditspage_screen, cfg, "credits_title");
	settingsrow_title_corner_slots(settingsrow_page_title(creditspage_screen), cfg, 0);

	// REFRESH comes before a picture is taken of the page to lie under a swipe
	// back to it.
	lv_obj_add_event_cb(creditspage_screen, fill_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	lv_obj_add_event_cb(creditspage_screen, fill_cb, LV_EVENT_REFRESH, NULL);
	lv_obj_add_event_cb(creditspage_screen, empty_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
	switcher_attach_back_gesture(creditspage_screen);
}
