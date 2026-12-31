// The level the DAC is left at, against a made-up mixer, jack and clock: nothing
// that belongs to another output, or to line out, may reach the headphones.
#define _GNU_SOURCE 1
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef CLOCK_BOOTTIME
#define CLOCK_BOOTTIME 7
#endif
static long clock_ms = 1000;
static int fake_clock(int which, struct timespec *ts) {
	(void)which;
	ts->tv_sec = clock_ms / 1000;
	ts->tv_nsec = clock_ms % 1000 * 1000000;
	return 0;
}
#define clock_gettime fake_clock
#include "src/system/audio/alsa-controls.c"
#undef clock_gettime

static long dac; // attenuation: 0 is the loudest
int mixer_write(const char *name, long value) {
	if (strcmp(name, "Left Playback Volume") == 0) dac = value;
	return 0;
}
static bool headset = true, balanced, usb;
bool file_matches(const char *file, const char *expected) {
	(void)expected;
	return strstr(file, "balance") ? balanced : strstr(file, "headset") ? headset : false;
}
long config_get_int(const char *section, const char *key, long fallback) { return (void)section, (void)key, fallback; }
void config_set_int(const char *section, const char *key, long value) { (void)section, (void)key, (void)value; }
bool config_save(void) { return true; }
const sysinfo_model_t *sysinfo_model(void) {
	static const sysinfo_model_t r1 = {.cs43131 = true};
	return &r1;
}
audio_status_t audio_get_status(void) { return AUDIO_STATUS_PLAYING; }
static int usb_level = -1;
void usbaudio_apply_volume(int percent) { usb_level = percent; }
bool usbaudio_active(void) { return usb; }
void swvolume_set_index(int percent) { (void)percent; }
void bluetooth_notify_volume(int percent) { (void)percent; }

static int wrong;
static void check(bool ok, const char *what) {
	printf("%s: %s\n", ok ? "ok" : "WRONG", what);
	wrong += !ok;
}

int main(void) {
	set_volume_percent(40);
	long at_40 = dac;

	lineout_set(true);
	check(dac < at_40 && get_volume_percent() == 100, "line out is at the fixed level");
	for (int i = 0; i < 40; i++) {
		clock_ms += 250;
		lineout_check_jack();
	}
	check(lineout_is_active(), "and stays while its jack is watched");
	clock_ms += 2000;
	lineout_check_jack();
	check(!lineout_is_active() && dac == at_40, "it ends when the jack went unwatched");

	lineout_set(true);
	clock_ms += 250;
	headset = false;
	lineout_check_jack();
	check(!lineout_is_active() && dac == at_40, "and when the plug is pulled");
	headset = true;

	lineout_set(true);
	usb = true;
	volume_profile_set_output(VOLUME_OUTPUT_USB);
	check(!lineout_is_active() && usb_level == 40, "headphones on USB-C do not get the line-out level");
	lineout_set(true);
	check(!lineout_is_active(), "line out is refused while the sound goes there");
	set_volume_percent(90);
	check(usb_level == 90 && dac == at_40, "the DAC does not follow the USB-C level");
	usb = false;
	volume_profile_set_output(VOLUME_OUTPUT_PHONES);
	check(get_volume_percent() == 40 && dac == at_40, "the jack comes back at its own");

	volume_profile_set_output(VOLUME_OUTPUT_BLUETOOTH);
	set_volume_percent(100);
	check(dac == at_40, "nor the Bluetooth one");
	volume_profile_set_output(VOLUME_OUTPUT_BALANCED);
	check(get_volume_percent() == 40, "a jack without a level takes the other jack's, not Bluetooth's");

	printf("%d wrong\n", wrong);
	return wrong != 0;
}
