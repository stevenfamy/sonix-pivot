// USB DAC mode against a made-up controller: the gadget's files are in a folder
// and the driver's two answers are variables here. Says every thing that is
// wrong rather than stopping at the first.
#define _GNU_SOURCE 1
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define GADGET "gadget"
#define NODE "/dev/uac_sa"

static volatile bool node_there, host_playing;
static volatile int host_rate = 48000, refused_rate;
static volatile int host_flags;

static const char *here(const char *path) {
	return strcmp(path, NODE) == 0 ? "node" : strcmp(path, "/sys/class/udc") == 0 ? "udc" : path;
}
static int fake_access(const char *path, int mode) {
	return strcmp(path, NODE) == 0 && !node_there ? -1 : access(here(path), mode);
}
static int fake_ioctl(int fd, unsigned long what, void *out) {
	(void)fd;
	int *word = out;
	if (what == 0) {
		*word = host_playing;
	} else {
		word[0] = 0;
		word[1] = host_rate;
		word[2] = host_flags;
	}
	return 0;
}
static volatile bool read_waits, waiting; // for sound that never comes, until the gadget is off the controller
static bool bound(void) {
	char udc[16] = "";
	FILE *f = fopen(GADGET "/UDC", "r");
	if (f) {
		(void)!fgets(udc, sizeof(udc), f);
		fclose(f);
	}
	return udc[0] > ' ';
}
// Ten milliseconds of sound, which take that long to come.
static ssize_t fake_read(int fd, void *out, size_t size) {
	while (read_waits && bound()) {
		waiting = true;
		usleep(5 * 1000);
	}
	ssize_t got = read(fd, out, size);
	usleep(10 * 1000);
	return got;
}
#define access fake_access
#define read fake_read
#define ioctl(fd, what, out) fake_ioctl(fd, what, out)
#define open(path, flags) open(here(path), flags)
#define opendir(path) opendir(here(path))
#include "src/system/audio/usbdac.c"
#undef access
#undef read
#undef open
#undef opendir

// --- what the rest of the player is asked ----------------------------------

static volatile int opens, writes;
static volatile bool pcm_open;
bool audio_external_begin_latency(int rate, int channels, int bits, int ms) {
	(void)channels, (void)bits, (void)ms;
	opens++;
	return pcm_open = rate != refused_rate;
}
int audio_external_write(const void *frames, int count) {
	(void)frames;
	writes++;
	return count;
}
void audio_external_end(void) { pcm_open = false; }
void audio_stop(void) {}
bool radio_is_active(void) { return false; }
void radio_stop(void) {}
const char *tr(const char *key) { return key; }
static bool charge_disabled;
long config_get_int(const char *section, const char *key, long fallback) { return (void)section, (void)key, fallback; }
bool config_get_bool(const char *section, const char *key, bool fallback) {
	return (void)section, (void)key, (void)fallback, charge_disabled;
}
void config_set_bool(const char *section, const char *key, bool value) { (void)section, (void)key, charge_disabled = value; }
bool config_save(void) { return true; }
static volatile bool charging = true;
void power_set_charging_allowed(bool allowed) { charging = allowed; }
void system_suppress_charging(bool suppressed) { (void)suppressed; }
const char *usb_product(void) { return "R1"; }

// The controller must change hands one way at a time, and come back bare.
static volatile bool with_dac;
static volatile int handovers, out_of_turn, card_ms;
void usb_set_dac_mode(bool on) {
	if (on == with_dac || (!on && access(GADGET "/functions/uac_sa.a", F_OK) == 0)) {
		out_of_turn++;
	}
	if (on) {
		usleep(card_ms * 1000); // the card coming back from the computer
	}
	with_dac = on;
	handovers++;
}

// ---------------------------------------------------------------------------

static int wrong;
static void check(bool right, const char *what) {
	printf("%s  %s\n", right ? "ok   " : "WRONG", what);
	wrong += !right;
}

static long now_ms(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static usbdac_state_t now(void) {
	usbdac_state_t st;
	usbdac_get_state(&st);
	return st;
}

#define WAIT(ms, condition)                                                                                            \
	for (long end = now_ms() + (ms); !(condition) && now_ms() < end;) usleep(5000)

static long stop_takes(void) {
	long from = now_ms();
	usbdac_stop();
	return now_ms() - from;
}

int main(int argc, char **argv) {
	if (argc < 2 || chdir(argv[1]) != 0 ||
		system("mkdir -p gadget/configs/c.1 gadget/functions udc/otg && touch gadget/UDC && ln -s /dev/zero node") != 0) {
		return 1;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	charge_disabled = true;

	usbdac_start();
	WAIT(7000, now().error[0] && !now().starting);
	check(strcmp(now().error, "usbdac_device_missing") == 0 && !now().active, "no device: an error, and the mode is off");
	WAIT(1000, !with_dac);
	check(!with_dac && charging, "no device: the controller and the charger are given back");

	node_there = true;
	usbdac_start();
	WAIT(2000, now().active);
	check(now().active && !now().error[0], "it can be turned on after a start that failed");
	if (!now().active) { // as a restart of the player would have to
		usbdac_stop();
		usbdac_start();
		WAIT(2000, now().active);
	}
	WAIT(500, !charging);
	check(!charging, "on: the charger is held off");

	host_rate = refused_rate = 352800;
	host_playing = true;
	WAIT(1000, now().streaming);
	int without = 0;
	for (int i = 0; i < 100; i++) {
		usleep(7 * 1000);
		without += strcmp(now().error, "usbdac_rate_refused") != 0;
	}
	check(without == 0, "a rate the output refuses stays an error");
	check(opens <= 2, "and is not tried at every buffer");
	host_playing = false;
	WAIT(3000, !now().streaming && !now().error[0]);
	check(!now().streaming && !now().error[0], "the computer stops: waiting again, no error");

	host_playing = true;
	WAIT(1000, now().streaming);
	host_rate = 44100;
	WAIT(1000, now().sample_rate == 44100);
	usleep(100 * 1000);
	check(now().streaming && !now().error[0] && writes > 0, "a rate it takes: playing, no error");
	host_flags = 1;
	WAIT(1000, now().dsd);
	check(now().dsd, "DSD is told apart");
	check(stop_takes() < 100 && !now().active, "off while playing does not hold the interface");
	WAIT(2000, !with_dac && !pcm_open);
	check(!with_dac && !pcm_open && charging, "off: output, controller and charger are given back");

	host_playing = node_there = false;
	usbdac_start();
	usleep(600 * 1000); // past the gadget, waiting for the device
	check(now().starting && stop_takes() < 100, "off while turning on does not hold the interface");
	check(!now().starting && !now().active, "and says off at once");
	node_there = true;
	usleep(1000 * 1000);
	check(!now().active && !with_dac, "and stays off, with the controller given back");

	card_ms = 1500;
	usbdac_start();
	usleep(100 * 1000);
	long took = stop_takes();
	usbdac_start();
	check(took < 100 && now().starting, "on, off and on again while the card comes back");
	WAIT(6000, now().active);
	usleep(100 * 1000);
	check(now().active && with_dac, "ends up on");
	usbdac_stop();
	WAIT(2000, !with_dac);
	check(!with_dac && out_of_turn == 0 && handovers % 2 == 0, "the controller changed hands in turn every time");

	card_ms = 0;
	host_playing = read_waits = true;
	usbdac_start();
	WAIT(3000, waiting);
	check(waiting && stop_takes() < 100, "off while the driver waits for sound does not hold the interface");
	WAIT(4000, !with_dac);
	check(!with_dac && charging, "and the controller and the charger are given back all the same");

	printf("%d wrong\n", wrong);
	return wrong != 0;
}
