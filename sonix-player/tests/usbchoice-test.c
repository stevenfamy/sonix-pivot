// What a cable to a computer is for while ADB is on: asked once, and what follows.
#include "src/system/device/usbchoice.h"

#include <assert.h>
#include <stdio.h>

static usb_choice_t now;

// One look at the cable.
static usb_choice_t look(bool cable, bool adb, bool host, bool files) {
	return now = usb_choice_next(now, cable, adb, host, files);
}

int main(void) {
	// A charger: a cable, and never a computer.
	for (int i = 0; i < 5; i++) {
		assert(look(true, true, false, false) == USB_CHOICE_OPEN);
	}
	assert(look(false, true, false, false) == USB_CHOICE_OPEN);

	// A computer: asked once it is there, and once only. Its going quiet (asleep,
	// or adbd starting again) and coming back asks nothing new.
	assert(look(true, true, false, false) == USB_CHOICE_OPEN);
	assert(look(true, true, true, false) == USB_CHOICE_ASKED);
	assert(look(true, true, true, false) == USB_CHOICE_ASKED);
	assert(look(true, true, false, false) == USB_CHOICE_ASKED);
	assert(look(true, true, true, false) == USB_CHOICE_ASKED);

	// File transfer, for as long as the cable is in, whatever the controller says
	// while it changes hands.
	assert(look(true, true, true, true) == USB_CHOICE_FILES);
	assert(look(true, true, false, true) == USB_CHOICE_FILES);
	assert(look(true, true, true, false) == USB_CHOICE_FILES);

	// Ejected by the computer: ADB until the cable has been out.
	now = usb_choice_ejected(now);
	assert(now == USB_CHOICE_ADB);
	assert(look(true, true, true, true) == USB_CHOICE_ADB);
	assert(look(false, true, false, false) == USB_CHOICE_OPEN);
	assert(look(true, true, true, false) == USB_CHOICE_ASKED);

	// Pulled with the question open: forgotten, and an answer that comes too late
	// counts for nothing.
	assert(look(false, true, false, true) == USB_CHOICE_OPEN);
	assert(look(true, true, false, true) == USB_CHOICE_OPEN);

	// ADB off: no question, and none when it is switched on with the cable in.
	assert(look(false, false, false, false) == USB_CHOICE_OPEN);
	assert(look(true, false, true, false) == USB_CHOICE_ADB);
	assert(look(true, true, true, false) == USB_CHOICE_ADB);
	assert(look(false, true, false, false) == USB_CHOICE_OPEN);

	// Switched off, or DAC mode taking over, under an open question and under a
	// transfer: both are over.
	assert(look(true, true, true, false) == USB_CHOICE_ASKED);
	assert(look(true, false, true, true) == USB_CHOICE_ADB);
	now = USB_CHOICE_FILES;
	assert(look(true, false, true, false) == USB_CHOICE_ADB);

	puts("usbchoice: all good");
	return 0;
}
