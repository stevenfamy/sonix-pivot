#ifndef USBCHOICE_H
#define USBCHOICE_H

#include <stdbool.h>

// What the cable that is in is for, while ADB is switched on. The deciding
// alone, for usb.c's watcher thread and for the test; asking, exporting and
// taking back are usb.c's.
typedef enum {
	USB_CHOICE_OPEN,  // no cable, or nothing at its other end yet: a charger stays here
	USB_CHOICE_ASKED, // a computer is there; ADB works until the answer comes, if it does
	USB_CHOICE_FILES, // the card is the computer's for as long as the cable is in
	USB_CHOICE_ADB,	  // settled: nothing more to ask before the cable has been out
} usb_choice_t;

// One look at the cable. `host`: a computer has set up ADB's gadget and there
// is a card to give it. `files`: file transfer was tapped.
//
// With ADB off there is nothing to choose, and switching it on with the cable
// in is an answer in itself.
static inline usb_choice_t usb_choice_next(usb_choice_t now, bool cable, bool adb, bool host, bool files) {
	if (!cable) {
		return USB_CHOICE_OPEN;
	}
	if (!adb) {
		return USB_CHOICE_ADB;
	}
	if (now == USB_CHOICE_OPEN && host) {
		return USB_CHOICE_ASKED;
	}
	if (now == USB_CHOICE_ASKED && files) {
		return USB_CHOICE_FILES;
	}
	return now;
}

// The computer has ejected the card, so the file transfer is over.
static inline usb_choice_t usb_choice_ejected(usb_choice_t now) {
	return now == USB_CHOICE_FILES ? USB_CHOICE_ADB : now;
}

#endif /* USBCHOICE_H */
