#include "usb.h"

#include "src/system/device/adb.h"
#include "src/system/device/ota.h"
#include "src/system/device/power.h"
#include "src/system/device/sysinfo.h"
#include "src/system/device/system.h"
#include "src/system/device/usbchoice.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "src/system/library/audiobookdb.h"
#include "src/system/library/filetree.h"
#include "src/system/library/library.h"
#include "src/system/library/pathmove.h"
#include "src/system/net/wifitransfer.h"
#include "src/system/remote/dlna.h"
#include "src/system/streaming/podcastdl.h"
#include "src/system/streaming/podcaststate.h"
#include "src/system/streaming/radio.h"
#include "src/system/streaming/streamturn.h"
#include "src/system/core/logging.h"
#include "src/system/bluetooth/btlog.h"
#include "src/system/device/sysserver.h"
#include "src/system/audio/usbaudio.h"
#include "src/system/core/utils.h"

#include "lvgl/lvgl.h"

#include "src/gui/nowplaying/cover.h"
#include "src/gui/library/browser.h"
#include "src/gui/settings/screensaver.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/gui.h"
#include "src/system/audio/audio.h"
#include "src/system/playback/device_state.h"


// The ADB init script (S440adb) builds its own gadget under this directory
// and binds it to the device's one USB controller. That matters here: while it
// is bound the card reader's own gadget can never bind (the controller is
// busy), so the two take turns, as on the stock firmware (adbon/adboff swap
// them). With ADB on, its gadget has the controller except while the card is
// with a computer: from "file transfer" being tapped until the cable is out or
// the computer ejects it (see usbchoice.h).
#define ADB_GADGET "/sys/kernel/config/usb_gadget/adb_demo"

// VBUS detection. The first node is what the stock binary polls; the second
// is the charger's own (the stock reads that one too). Which of them actually
// flips to 1 on this hardware differs between drivers, so *all* of them are
// polled and any reading 1 means a cable -- the same any-supply logic the
// battery scan uses, which is why the charge icon worked while a single-node
// poll here saw nothing.
static const char *const VBUS_CANDIDATES[] = {
	"/sys/class/power_supply/usb/online",
	"/sys/class/power_supply/mp2731-charger/online",
};

// How often the cable is looked at. Attaching feels immediate at one second;
// the check is two sysfs reads.
#define POLL_SECONDS 1
#define POLL_SECONDS_STANDBY 4
#define SETTLE_POLLS 4
#define HELD_POLLS 15
#define HELD_EXPORTS_MAX 3

static char sd_device[128];
static char sd_mount[256];

static volatile bool storage_active;

// Export and restore run on the watcher thread, and a restore is also asked for
// by the threads that start DAC mode and switch ADB. One at a time: a restore
// landing in the middle of an export would remount the card under a host that
// is about to be handed it.
static pthread_mutex_t storage_lock = PTHREAD_MUTEX_INITIALIZER;

// Counts the times the controller has changed hands (DAC mode, ADB). The
// watcher forgets what it knew about the cable when it moves: an eject done by
// the host before the handover says nothing about the device after it, and a
// card taken back by someone else is no longer exported.
static unsigned owner_serial;

static void owner_changed(void) { __atomic_add_fetch(&owner_serial, 1, __ATOMIC_SEQ_CST); }

// What the PC should see in its "device connected" notification: these two
// ids, and the strings below, named after the model this player is running on.
#define USB_ID_VENDOR "0x32BB"
// The product id the stock firmware gives its storage gadget (config.json calls
// it usb_pid, and keeps 0x0004 for the DAC's dac_pid). They were the same number
// here, so a host that had already met this device as a sound card was being
// shown a card reader wearing the same identity.
#define USB_ID_PRODUCT "0x0101"
#define USB_MANUFACTURER "HiBy"

// The product string: the model's name without the maker's, "R3 Pro II" or
// "R1", which is what the stock firmware of each writes.
const char *usb_product(void) {
	const sysinfo_model_t *model = sysinfo_model();
	if (!model) {
		return "R3 Pro II";
	}
	const char *name = model->name;
	return strncasecmp(name, "HiBy ", 5) == 0 ? name + 5 : name;
}

// What the LUN answers to a SCSI INQUIRY: vendor (8), product (16), revision
// (4), "HiBy    R3 Pro II U-DISK0100" on the R3. Without it the mass-storage
// function reports "Linux / File-Stor Gadget", which is what a bare gadget
// looks like; the stock writes its own, and some hosts -- Android among them --
// are fussier about a card reader than a PC is.
static void usb_inquiry_string(char *out, size_t out_size) {
	char product[40];
	snprintf(product, sizeof(product), "%s U-DISK", usb_product());
	snprintf(out, out_size, "%-8s%-16.16s0100", USB_MANUFACTURER, product);
}

#define STORAGE_GADGET "/sys/kernel/config/usb_gadget/android0"

bool usb_storage_active(void) { return storage_active; }

static int card_holds;

bool usb_card_hold(void) {
	// Raised before the look at the export, which raises its flag before it looks
	// here: one of the two always gives way.
	__sync_add_and_fetch(&card_holds, 1);
	if (storage_sd_ready() && storage_sd_writable()) {
		return true;
	}
	usb_card_release();
	return false;
}

void usb_card_release(void) { __sync_sub_and_fetch(&card_holds, 1); }

// ---------------------------------------------------------------------------
// UI notifications: the worker thread must not touch LVGL, so everything the
// user sees goes through gui_post onto the interface thread.
// ---------------------------------------------------------------------------

static void popup_connected_cb(void *unused) {
	(void)unused;
	gui_notify_popup("usb_storage_shared");
}

static void popup_waiting_cb(void *unused) {
	(void)unused;
	gui_notify_popup("usb_storage_waiting");
}

static void popup_disconnected_cb(void *unused) {
	(void)unused;
	// Covers the unplug and the PC-side eject alike.
	gui_notify_popup("usb_storage_available_again");
	browser_refresh(); // the PC may have changed the card content
}

// The question a computer raises while ADB is on. The watcher makes it due and
// calls it off, the interface thread shows it.
static enum { QUESTION_NONE, QUESTION_DUE, QUESTION_SHOWN } question;
static volatile bool files_wanted;

static void files_wanted_cb(void *unused) {
	(void)unused;
	files_wanted = true;
}

// Posted at every look at the cable while the question is due, so that one that
// has to wait, for the screen, the lock or another question, needs no timer of
// its own. Only "file transfer" is an answer: anything else leaves things as
// they are, and that is ADB.
static void question_show_cb(void *unused) {
	(void)unused;
	if (!power_screen_is_on() || screensaver_is_visible() || confirm_is_open() || gui_modal_visible()) {
		return;
	}
	if (__sync_bool_compare_and_swap(&question, QUESTION_DUE, QUESTION_SHOWN)) {
		confirm_choose("usb_choice_title", "usb_choice_note", "usb_choice_files", "devoptions_adb", files_wanted_cb, NULL);
	}
}

static void question_withdraw_cb(void *unused) {
	(void)unused;
	confirm_withdraw(files_wanted_cb);
}

static bool vbus_present(void) {
	for (size_t i = 0; i < sizeof(VBUS_CANDIDATES) / sizeof(VBUS_CANDIDATES[0]); i++) {
		char *content = read_file_content(VBUS_CANDIDATES[i]);
		if (!content) {
			continue;
		}
		bool on = content[0] == '1';
		free(content);
		if (on) {
			return true;
		}
	}
	return false;
}

// True while a gadget exists and is bound to the USB controller (its UDC file
// holds the controller's name). Bound means the controller is busy and no other
// gadget could attach.
static bool gadget_bound(const char *udc_file) {
	char *content = read_file_content(udc_file);
	if (!content) {
		return false;
	}
	content[strcspn(content, "\r\n")] = '\0';
	bool bound = content[0] != '\0';
	free(content);
	return bound;
}

static bool adb_gadget_bound(void) { return gadget_bound(ADB_GADGET "/UDC"); }

// Set while DAC mode owns the USB controller: nothing in this file may touch
// the gadget then. Without it the watcher thread sees a cable, calls
// ensure_storage_gadget() and rebuilds the mass-storage gadget straight over
// the audio one, taking the stream with it and handing the computer a card it
// should not have. Honoured in the two places that build or bind anything.
static volatile bool dac_owns_usb;

// Entering and leaving DAC mode moves the card back and forth exactly the way
// a cable being plugged in does, which would announce "Memoria di nuovo
// disponibile" or "Collegato al PC" for something the user did not do and
// cannot see. The popups are silenced for the duration of the transition.
static volatile bool suppress_popups;
static void ensure_storage_gadget(void);
static void take_card_back(const char *why);

void usb_set_dac_mode(bool on) {
	// The flag goes up before anything else: setting it afterwards leaves a
	// window in which the watcher thread can wake, see a cable and re-export
	// the card this call is in the middle of taking back.
	suppress_popups = true;
	if (on) {
		dac_owns_usb = true;
		// Take the card back from the computer. In DAC mode the player is a
		// sound card and nothing else: handing over the microSD at the same
		// time is not a bonus, it is the card being pulled out from under the
		// player while it works.
		//
		// Only when it was handed over. A restore with nothing exported still
		// unmounts and remounts the card the player is reading from.
		take_card_back("DAC mode takes the controller");
	}
	dac_owns_usb = on;
	owner_changed();
	fprintf(stderr, "usb: controller %s\n", on ? "handed to DAC mode" : "back from DAC mode");
	if (!on) {
		// Entering DAC mode took the controller from ADB's gadget as well. With
		// ADB on it goes back to that one (adb_keep_controller(), at the next
		// poll): binding the card reader first would only be undone a second
		// later.
		if (adb_switched_on() && adb_is_running()) {
			fprintf(stderr, "usb: ADB is on; its gadget gets the controller back\n");
		} else {
			ensure_storage_gadget();
		}
	}
	suppress_popups = false;
}

bool usb_dac_mode(void) {
	return dac_owns_usb;
}

// ---------------------------------------------------------------------------
// The Type-C role
//
// This is a dual-role port: the board carries a FUSB302B on the CC lines
// (module_driver/fusb302b.sh loads it with otg_id_gpio=PB24) and an MP2731 that
// can push 5 V back out, so the socket can be either end of a cable. Left to
// itself the controller advertises both and negotiates, which against a PC is
// no contest -- a PC only ever sources -- and this device lands as the
// peripheral every time.
//
// Against a phone it is a contest, and one this device tends to win. A phone is
// dual-role too and Android implements Try.SNK, meaning it would rather be the
// sink; so the two agree that the DAP is the host, the boost turns on, the DAP
// charges the phone, and the card is never offered to anything. From the user's
// side: "nothing happens". The stock player has exactly one function for this
// (set_usb_working_mode at 0x481f20 in hiby_player): it writes "sink" or "dual"
// to /sys/class/typec/port0/port_type and re-applies the saved choice at every
// boot, which is the "USB working mode: Device / Host" item in its menu.
//
// The host half is in use as well: USB-C headphones and USB DACs live on it
// (usbaudio.c). So the role is not pinned -- it is arbitrated, in
// arbitrate_port() over there, and the rule is that the port is dual while it
// is empty and becomes sink again a few seconds after something attaches that
// does not turn into a sound card. A phone is exactly that case; a port pinned
// dual for good could never connect to one.
//
// This function is the sink half of that rule, kept here because it also runs
// before the gadget is bound: it is the role that decides whether the
// controller has a gadget side at all.
//
// The R1 has none of this: no FUSB302B and no Type-C class, but a TCS1421 set
// through its own platform attribute. Its role is looked after entirely by the
// arbitration in usbaudio.c, and this function does nothing there.
// ---------------------------------------------------------------------------
static void typec_force_sink(void) {
	static bool announced;

	// Not while a DAC is being driven. This one line is the whole of the "the
	// sound stops a few seconds after the screen comes back on" bug: waking the
	// panel makes the loop below rebuild the storage gadget, rebuilding the
	// gadget writes "sink" here, and writing "sink" ends the host session the
	// headphones are living in. The port belongs to usbaudio.c while there is
	// something on it.
	if (usbaudio_active()) {
		return;
	}

	for (int port = 0; port < 4; port++) {
		char path[64];
		snprintf(path, sizeof(path), "/sys/class/typec/port%d/port_type", port);
		if (access(path, W_OK) != 0) {
			continue;
		}

		FILE *f = fopen(path, "w");
		if (!f) {
			continue;
		}
		bool ok = fputs("sink", f) >= 0;
		if (fclose(f) != 0) {
			ok = false;
		}
		if (!announced) {
			announced = true;
			fprintf(stderr, "usb: %s <- sink (%s)\n", path, ok ? "ok" : strerror(errno));
		}
		return;
	}

	if (!announced) {
		announced = true;
		fprintf(stderr, "usb: no writable /sys/class/typec/portN/port_type; leaving the role alone\n");
	}
}

// Builds the storage gadget -- descriptors with this device's real name, a
// mass-storage function with no medium in it -- and binds it to the USB
// controller. Idempotent: every step checks before it acts, so this both
// creates the gadget at startup and rebuilds it after ADB tore the configfs
// down.
//
// It is bound with an empty medium rather than only while exporting because a
// bound gadget is what lets the controller's state tell a PC from a wall
// charger: a PC enumerates the medium-less card reader and the UDC state reads
// CONFIGURED, a charger only supplies power and never does. The stock player
// makes the same distinction the same way, with its UAC gadget. Exporting is
// then just writing the block device into lun.0/file (the medium clicks in);
// un-exporting writes it empty again. The gadget itself never unbinds.
static void ensure_storage_gadget(void) {
	if (dac_owns_usb || usbaudio_active()) {
		return;
	}

	// The role first, every time: the gadget below is only worth binding to a
	// controller that is going to be the peripheral end of the cable.
	typec_force_sink();

	char inquiry[32];
	usb_inquiry_string(inquiry, sizeof(inquiry));
	const char *product = usb_product();

	char cmd[2048];
	// The descriptors are written every time the gadget is about to be bound,
	// not only when it is created. DAC mode builds its audio function in this
	// same gadget (usbdac.c) and leaves its own class, configuration name and
	// power draw behind; a card reader bound over those looks to the host like
	// an audio device with a disk in it, and a phone gives up on it.
	snprintf(cmd, sizeof(cmd),
			 "[ -d /sys/kernel/config/usb_gadget ] || mount -t configfs none /sys/kernel/config; "
			 "mkdir -p %s/strings/0x409 %s/configs/c.1/strings/0x409 && cd %s && "
			 "if ! grep -q '[a-zA-Z0-9]' UDC; then "
			 "echo 0x00 > bDeviceClass; "
			 "echo 0x00 > bDeviceSubClass; "
			 "echo 0x00 > bDeviceProtocol; "
			 "echo 0x0200 > bcdUSB; "
			 "echo 0x0100 > bcdDevice; "
			 "echo %s > idVendor; "
			 "echo %s > idProduct; "
			 "echo '%s' > strings/0x409/manufacturer; "
			 "echo '%s' > strings/0x409/product; "
			 "echo '%s %s' > strings/0x409/serialnumber; "
			 "echo 500 > configs/c.1/MaxPower; "
			 "echo 0x80 > configs/c.1/bmAttributes; "
			 "echo storage > configs/c.1/strings/0x409/configuration; "
			 "for l in configs/c.1/*; do "
			 "[ -L \"$l\" ] && [ \"$l\" != configs/c.1/mass_storage.0 ] && rm -f \"$l\"; "
			 "done; "
			 "fi; "
			 "if [ ! -d functions/mass_storage.0 ]; then "
			 "mkdir functions/mass_storage.0; "
			 "echo 0 > functions/mass_storage.0/lun.0/ro; "
			 "echo 1 > functions/mass_storage.0/lun.0/removable; "
			 "echo 1 > functions/mass_storage.0/lun.0/nofua; "
			 "echo 0 > functions/mass_storage.0/lun.0/cdrom; "
			 "echo '' > functions/mass_storage.0/lun.0/file; "
			 "echo '%s' > functions/mass_storage.0/lun.0/inquiry_string 2>/dev/null; "
			 "fi; "
			 "[ -e configs/c.1/mass_storage.0 ] || ln -s functions/mass_storage.0 configs/c.1; "
			 "grep -q '[a-zA-Z0-9]' UDC || echo $(ls /sys/class/udc/ | head -n1) > UDC",
			 STORAGE_GADGET, STORAGE_GADGET, STORAGE_GADGET, USB_ID_VENDOR, USB_ID_PRODUCT, USB_MANUFACTURER,
			 product, USB_MANUFACTURER, product, inquiry);
	int rc = system(cmd);
	(void)rc;
}

// Makes the host enumerate the gadget again, without rebuilding it: the same
// soft-disconnect toggle DAC mode uses (usbdac.c). Silently does nothing on a
// controller with no such node, where the medium simply appears the way it
// always has.
static void storage_reenumerate(void) {
	static const char *const PATHS[] = {
		"/sys/class/usb_gadget/android0/soft_disconnect",
		STORAGE_GADGET "/soft_disconnect",
		NULL,
	};

	for (int i = 0; PATHS[i]; i++) {
		if (access(PATHS[i], W_OK) != 0) {
			continue;
		}
		char cmd[256];
		snprintf(cmd, sizeof(cmd), "echo 1 > %s", PATHS[i]);
		int rc = system(cmd);
		(void)rc;
		usleep(300 * 1000);
		snprintf(cmd, sizeof(cmd), "echo 0 > %s", PATHS[i]);
		rc = system(cmd);
		(void)rc;
		fprintf(stderr, "usb: re-enumerated with the medium in, via %s\n", PATHS[i]);
		return;
	}
}

// True when a HOST has actually enumerated the bound gadget -- the check that
// tells a PC apart from a wall charger. VBUS alone cannot: a charger raises
// it too, and exporting on VBUS meant every plug-in-to-charge stopped the
// music and unmounted the card mid-listen.
// The name of the one USB device controller, or false when there is none.
static bool first_udc(char *out, size_t out_size) {
	DIR *dir = opendir("/sys/class/udc");
	if (!dir) {
		return false;
	}
	bool found = false;
	struct dirent *de;
	while (!found && (de = readdir(dir)) != NULL) {
		if (de->d_name[0] == '.') {
			continue;
		}
		snprintf(out, out_size, "%s", de->d_name);
		found = true;
	}
	closedir(dir);
	return found;
}

static bool udc_configured(void) {
	char *content = read_file_content("/sys/class/udc/13500000.otg_new/state");
	if (!content) {
		// Firmware revision with another controller name: take the first one.
		//
		// By hand, not with popen. This runs once a second for as long as the
		// screen is on and there is no cable, and popen forks the whole player
		// to run a shell -- fifty-odd megabytes of page tables on a device with
		// fifty-six, once a second, next to a thread that has to hand the card
		// a period of audio on time. A directory and a small read cost nothing.
		char name[NAME_MAX + 1];
		if (!first_udc(name, sizeof(name))) {
			return false;
		}
		char path[NAME_MAX + 32];
		snprintf(path, sizeof(path), "/sys/class/udc/%s/state", name);
		content = read_file_content(path);
		if (!content) {
			return false;
		}
		content[strcspn(content, "\r\n")] = '\0';
		bool configured = strcasecmp(content, "configured") == 0;
		free(content);
		return configured;
	}
	content[strcspn(content, "\r\n")] = '\0';
	bool configured = strcasecmp(content, "configured") == 0;
	free(content);
	return configured;
}

// Takes the storage gadget off the USB controller. Used both to hand the
// controller to ADB and to stop paying for the PHY while the device sits in
// standby with no cable.
// Binds the gadget to the controller, or lets go of it. Two writes to one file:
// the controller's name to take it, an empty line to give it back.
//
// Written straight, not through a shell, and for the same reason as first_udc()
// above: this pair runs on the standby and wake path, which is exactly when
// music is playing with the screen dark. A fork here is heard.
static bool gadget_write_udc(const char *udc_file, const char *text) {
	FILE *f = fopen(udc_file, "w");
	if (!f) {
		return false;
	}
	bool ok = fprintf(f, "%s\n", text) >= 0;
	if (fclose(f) != 0) {
		ok = false; // the driver refusing the bind surfaces here, at close
	}
	return ok;
}

static void gadget_unbind(void) { gadget_write_udc(STORAGE_GADGET "/UDC", ""); }

// Puts the gadget back on the controller. False when there is no gadget to put
// back -- it has never been built, or something removed it -- and the caller
// falls back to building one.
static bool gadget_rebind(void) {
	char udc[NAME_MAX + 1];
	if (access(STORAGE_GADGET "/UDC", W_OK) != 0 || !first_udc(udc, sizeof(udc))) {
		return false;
	}
	return gadget_write_udc(STORAGE_GADGET "/UDC", udc);
}

// Puts the card reader's gadget on the controller in place of ADB's. adbd and
// its gadget stay as they are, which is how they are found at a boot where the
// card reader was first: adb_keep_controller() gives them the controller back.
//
// The two writes follow each other at once, and more than one try is made,
// because adbd is in it too: losing the controller makes it open its endpoints
// again and then bind its gadget by itself (/sbin/usb_adb_enable.sh on the R1),
// which fails once the card reader is there and wins if it is quicker.
static bool controller_from_adb(void) {
	for (int attempt = 0; attempt < 10 && !dac_owns_usb; attempt++) {
		if (attempt) {
			usleep(200 * 1000);
		}
		gadget_write_udc(ADB_GADGET "/UDC", "");
		if (gadget_bound(STORAGE_GADGET "/UDC") || gadget_rebind()) {
			fprintf(stderr, "usb: the card reader has the controller, ADB waits (try %d)\n", attempt + 1);
			return true;
		}
	}
	return false;
}

// Called right before ADB's init script starts: two gadgets cannot bind at
// once.
//
// A card handed to the host comes back first. With ADB on the card stays with
// the player (see the watcher), and unbinding under an exported medium left it
// unmounted here and gone from the host, until the cable was pulled.
void usb_gadget_yield_to_adb(void) {
	take_card_back("ADB is starting");
	owner_changed();
	gadget_unbind();
}

// Called after ADB shuts down. Its stop script also unmounts the whole
// configfs, so the gadget is rebuilt from nothing.
//
// A card the host has through the card reader stays there: ADB's end does not
// touch that gadget. Without the gadget the card comes back first; the watcher
// then hands it over again, if a host is there.
void usb_gadget_reclaim_from_adb(void) {
	if (!gadget_bound(STORAGE_GADGET "/UDC")) {
		take_card_back("ADB stopped");
	}
	// With adbd gone its gadget has nothing left to carry, and must not hold
	// the controller.
	if (!adb_is_running()) {
		FILE *f = fopen(ADB_GADGET "/UDC", "w");
		if (f) {
			fputs("\n", f);
			fclose(f);
		}
	}
	owner_changed();
	ensure_storage_gadget();
}

// ADB switched on and adbd up, and yet its gadget is not on the controller:
// the card reader's is, or nothing is. Hands the controller over.
//
// It happens at boot. With the switch left on, adbd is started first, by the
// firmware's script, and it binds its gadget on its own a moment later (on
// the R1 adbd runs /sbin/usb_adb_enable.sh once its endpoints are open). The
// card reader's gadget is built during that moment, takes the one controller,
// and adbd's bind fails for good: a PC then finds an empty card reader and no
// ADB, until the switch is turned off and on again.
//
// Checked on every poll, and cheap when all is well: one read of the ADB
// gadget's UDC file. adbd is looked for in /proc only when that is empty, and
// nothing is written unless the gadget is ready to bind (its functionfs is
// mounted, which adbd needs before it can write its descriptors).
//
// Not while the card is with a computer: it is there through the card reader's.
static void adb_keep_controller(void) {
	if (storage_active || !adb_switched_on() || adb_gadget_bound() || access(ADB_GADGET "/functions/ffs.adb", F_OK) != 0) {
		return;
	}
	if (!adb_is_running()) {
		return;
	}

	char udc[NAME_MAX + 1];
	if (!first_udc(udc, sizeof(udc))) {
		return;
	}
	gadget_unbind(); // the card reader lets go; failing when it holds nothing is fine

	bool ok = false;
	FILE *f = fopen(ADB_GADGET "/UDC", "w");
	if (f) {
		ok = fprintf(f, "%s\n", udc) >= 0;
		if (fclose(f) != 0) {
			ok = false;
		}
	}

	// Once per outcome: adbd not yet ready is retried every poll.
	static int said = -1;
	if (said != (int)ok) {
		said = ok;
		fprintf(stderr, "usb: ADB is on but its gadget was not bound; %s\n",
				ok ? "handed it the controller" : "adbd is not ready yet, retrying");
	}
}

// ---------------------------------------------------------------------------
// Around a system suspend
//
// The storage gadget is deliberately kept bound to the USB controller at all
// times (see above: a bound gadget is what lets the controller tell a PC from
// a wall charger). That is fine while the board is awake and fatal when it
// tries to sleep: suspending with a live gadget on the controller makes the
// device answer with a reset instead of a resume, and the player starts from
// scratch.
//
// So the controller is handed nothing at all before the SoC goes down, and the
// gadget is rebuilt on the way back. The stock player does not need this: it
// only builds a gadget while a host is actually attached.
// ---------------------------------------------------------------------------

// The cable, as the USB subsystem itself sees it -- not as the battery poll's
// five-second-old "charging" reading sees it. The suspend rule needs the
// truthful answer: a PC that enumerates the card must never have the gadget
// pulled out from under it.
bool usb_vbus_present(void) { return vbus_present(); }

void usb_suspend_prepare(void) {
	if (!sd_device[0]) {
		return; // USB mode was never started (host build, or no card)
	}
	// Every gadget, not just ours: with ADB on it is adbd's gadget that holds
	// the controller.
	int rc = system("for u in /sys/kernel/config/usb_gadget/*/UDC; do echo '' > $u 2>/dev/null; done");
	(void)rc;
	fprintf(stderr, "usb: gadgets unbound for suspend\n");
}

void usb_resume_restore(void) {
	if (!sd_device[0]) {
		return;
	}
	ensure_storage_gadget();
	fprintf(stderr, "usb: storage gadget rebound after resume\n");
}

// True while something is mounted on sd_mount (paths resolved, because the
// firmware reaches the card through symlinks and /proc/mounts lists the
// canonical one).
static bool mount_still_up(void) {
	// realpath() takes a buffer of PATH_MAX: given less it may write past it.
	char wanted[PATH_MAX];
	if (!realpath(sd_mount, wanted)) {
		return false;
	}

	FILE *f = fopen("/proc/mounts", "r");
	if (!f) {
		return false;
	}

	char device[256], point[256];
	bool found = false;
	while (fscanf(f, "%255s %255s %*[^\n]", device, point) == 2) {
		if (strcmp(point, wanted) == 0) {
			found = true;
			break;
		}
	}

	fclose(f);
	return found;
}

// Whether nothing here has the card any more. The mount list alone does not say
// so: a mount taken off its folder while a file is open lives on without a name,
// and so does the card's second name. The kernel answers for all of them: it
// refuses an exclusive open of a device that is still mounted anywhere.
static bool card_let_go(void) {
	if (mount_still_up()) {
		return false;
	}
	int fd = open(sd_device, O_RDONLY | O_EXCL | O_CLOEXEC);
	if (fd < 0) {
		return errno != EBUSY;
	}
	close(fd);
	return true;
}

// Set by an export that found the card, or ADB's controller, would not come free.
static bool card_held;

// True when the host has ejected the medium: on a removable lun the "safely
// remove" on the PC closes the gadget's backing file, so lun.0/file reads
// empty. That is the signal to take the card back -- otherwise the player
// sits saying "no card" until the cable is physically pulled.
static bool host_ejected(void) {
	char *content = read_file_content(STORAGE_GADGET "/functions/mass_storage.0/lun.0/file");
	if (!content) {
		return false; // node unreadable: assume still exported, do nothing rash
	}
	content[strcspn(content, "\r\n")] = '\0';
	bool ejected = content[0] == '\0';
	free(content);
	return ejected;
}

// Whether the player is saving something the computer has to wait for: a job of
// the file manager's, an episode or a firmware being downloaded, a file coming in
// over the Wi-Fi transfer, or whatever has usb_card_hold(). The unmount below
// would only hide the card from it, and it would write on beside the computer.
static bool card_in_use(void) {
	return filetree_busy() || podcastdl_busy() || ota_busy() || wifitransfer_working() ||
		   __sync_add_and_fetch(&card_holds, 0) > 0;
}

// What only feeds playback is not waited for, since playback stops anyway: an
// episode or a DLNA track being streamed is cut off. False when one does not let
// go in time, stuck in a connection being opened.
static bool streams_let_go(void) {
	streamturn_abandon_all();
	dlna_fetch_abandon();
	for (int i = 0; i < 100 && !dac_owns_usb && (streamturn_busy() || dlna_fetching()); i++) {
		usleep(100 * 1000);
	}
	return !streamturn_busy() && !dlna_fetching();
}

// Opens again what the export closed on the card.
static void card_files_reopen(void) {
	char db_path[512];
	const char *db_root = storage_db_root(sd_mount);
	snprintf(db_path, sizeof(db_path), "%s/.local/library.db", db_root);
	library_open(db_path);
	snprintf(db_path, sizeof(db_path), "%s/.local/audiobooks.db", db_root);
	audiobookdb_open(db_path);
	if (mount_still_up()) {
		radio_store_open(sd_mount);
		podcaststate_set_root(sd_mount);
		pathmove_finish();
	}
	logging_resume_after_usb();
	btlog_card_attach(sd_mount);
}

static void storage_restore(bool handed_over);

// Hands the card to the host. Ordering is what the stock player does: stop
// touching the filesystem, unmount, then export the raw device.
static void storage_export(void) {
	fprintf(stderr, "usb: host attached, exporting %s\n", sd_device);

	// Said first, not last.
	//
	// The card supervisor stands down while this flag is up (see
	// storage_recheck_card): a card handed to a PC on purpose must not be taken
	// back from under it. Everything below -- stopping playback, closing the
	// databases, up to three unmount attempts a second apart, the
	// re-enumeration -- takes longer than the supervisor's four-second poll, and
	// all the supervisor needs to see is the moment after the unmount: no mount,
	// nobody claiming the card, so it mounts the card again. From then on the PC
	// and the player write to the same medium, and the player reads a stale
	// snapshot of the filesystem.
	storage_active = true;

	// Looked at again now that the flag is up: each of them raises its own first
	// and then looks at this one, so one of the two always gives way.
	if (card_in_use()) {
		storage_active = false;
		return;
	}

	// Playback reads from the card; the library and the audiobook index hold
	// open databases on it; the log usually *is* on it -- and an open
	// descriptor makes the unmount fail. Release everything before trying.
	//
	// Where the track was, first of all: the stop below is what the next press
	// of play would otherwise read as "the track ended, start it again".
	device_state_note_storage_gone();
	audio_stop();
	// That can take seconds, in which DAC mode may have taken the controller or a
	// file started coming in over Wi-Fi. Nothing is closed yet, so it is only put
	// off; the watcher comes back to it.
	if (!streams_let_go() || dac_owns_usb || card_in_use()) {
		fprintf(stderr, "usb: the card is still in use; trying again\n");
		storage_active = false;
		return;
	}
	if (audio_get_status() != AUDIO_STATUS_STOPPED) { // play was pressed meanwhile
		device_state_note_storage_gone();
		audio_stop();
	}
	if (!wifitransfer_let_go()) {
		fprintf(stderr, "usb: the Wi-Fi transfer still writes to the card; trying again\n");
		storage_active = false;
		return;
	}
	podcaststate_set_root(NULL);
	library_close();
	cover_set_cache_dir(NULL);
	audiobookdb_close();
	radio_store_open(NULL);
	logging_suspend_for_usb();
	btlog_card_release();

	if (sysserver_available()) {
		sysserver_umount(sd_mount);
	} else {
		char cmd[512];
		snprintf(cmd, sizeof(cmd), "umount %s", sd_mount);
		int urc = system(cmd);
		(void)urc;
	}

	// Handing the raw device to a PC while the card is still mounted here would
	// corrupt the filesystem. If the first unmount did not take (a straggler
	// still holding a file), it is asked again but not forced: a lazy unmount
	// takes the name away and leaves the straggler writing.
	//
	// The loop also gives up if DAC mode takes the controller meanwhile:
	// carrying on would insert the medium into what is by then the audio
	// gadget, and the card would appear on the PC in DAC mode.
	bool let_go = card_let_go();
	for (int attempt = 0; attempt < 4 && !let_go && !dac_owns_usb; attempt++) {
		fprintf(stderr, "usb: the card is still held; asking again\n");
		if (mount_still_up()) {
			char cmd[512];
			snprintf(cmd, sizeof(cmd), "umount %s", sd_mount);
			int urc = system(cmd);
			(void)urc;
		}
		sleep(1);
		let_go = card_let_go();
	}
	if (dac_owns_usb || !let_go) {
		fprintf(stderr, "usb: %s; export abandoned\n",
				dac_owns_usb ? "DAC mode took the controller" : "something here still has the card");
		card_held = !let_go;
		if (card_held) {
			storage_log_open_files();
		}
		// Never unmounted, so the supervisor will see nothing to put back.
		if (mount_still_up()) {
			card_files_reopen();
			cover_set_cache_dir(sd_mount);
		}
		storage_active = false; // the supervisor is wanted again
		return;
	}

	// The player's own gadget gets the medium inserted: one write into
	// lun.0/file. With ADB on that gadget is off the controller, if it was ever
	// built, so it is made ready first (the bind at the end of that fails while
	// ADB's is there) and takes the controller once the medium is in. Last of
	// all, so that an export given up further up has not touched ADB.
	bool from_adb = !gadget_bound(STORAGE_GADGET "/UDC");
	if (from_adb) {
		ensure_storage_gadget();
	}
	char cmd[512];
	snprintf(cmd, sizeof(cmd), "echo %s > " STORAGE_GADGET "/functions/mass_storage.0/lun.0/file", sd_device);
	int rc = system(cmd);
	fprintf(stderr, "usb: medium inserted (%s), exit code %d\n", sd_device, rc);
	if (from_adb && !controller_from_adb()) {
		fprintf(stderr, "usb: the controller does not come free from ADB; the card stays here\n");
		card_held = true;
		storage_restore(false);
		return;
	}

	// And then the host is asked to look again. It enumerated a card reader
	// with no card in it -- that emptiness is what tells a PC apart from a
	// wall charger -- and a PC will poll until the medium turns up, but a
	// phone reads the LUN once, at attach, and never comes back to it. A
	// short soft-disconnect is a re-plug as far as the host is concerned,
	// and this time there is a card in the slot.
	storage_reenumerate();

	// What the controller thinks now, for the log: "CONFIGURED" means the PC
	// accepted the device.
	int lrc = system("for u in /sys/class/udc/*/state; do echo \"usb: udc $u: $(cat $u)\" >&2; done");
	(void)lrc;

	if (!suppress_popups) {
		gui_post(popup_connected_cb, NULL);
	}
}

// Takes the card back from the host and puts everything the export tore down
// back in place. Not `handed_over`: it never got there, so nothing on it has
// changed and there is nothing to tell.
static void storage_restore(bool handed_over) {
	fprintf(stderr, "usb: host detached, reclaiming %s\n", sd_device);

	// Take the medium out; the gadget stays bound (the PC now sees a card
	// reader with no card, which is exactly the truth). With ADB on its gadget
	// gets the controller back at the watcher's next look.
	int rc = system("echo '' > " STORAGE_GADGET "/functions/mass_storage.0/lun.0/file");
	fprintf(stderr, "usb: medium removed, exit code %d\n", rc);
	// A host may lock the medium while it uses it, and the kernel then refuses
	// to take it out. Mounted here all the same, both would write to the card:
	// the cable is let go of, which ends the lock, and it is taken out then.
	if (!host_ejected() && access(STORAGE_GADGET "/UDC", W_OK) == 0) {
		gadget_unbind();
		usleep(200 * 1000);
		rc = system("echo '' > " STORAGE_GADGET "/functions/mass_storage.0/lun.0/file");
		fprintf(stderr, "usb: the host had it locked; medium removed off the cable, exit code %d\n", rc);
		if (!dac_owns_usb) {
			gadget_rebind();
		}
	}

	// Whatever is mounted now is a stale view of the card and has to go.
	//
	// The kernel cached that filesystem's metadata before handing the raw
	// device to the host; everything the PC wrote since is invisible through
	// it. Usually there is nothing left mounted, because the export unmounted
	// it -- but not always, since the export gives up after three attempts and
	// exports anyway. The loop below would then find the mount point "already
	// up" and leave it alone, and the player would carry on reading a directory
	// that no longer describes the card.
	//
	// So: drop it first, then mount. Unmounting a mount point that reads fine
	// costs a syscall; reading a card through a stale one costs the user their
	// firmware update.
	if (mount_still_up()) {
		fprintf(stderr, "usb: dropping the pre-export mount before reading the card again\n");
		if (sysserver_available()) {
			sysserver_umount(sd_mount);
		}
		if (mount_still_up()) {
			char cmd[2 * sizeof(sd_mount) + 64];
			snprintf(cmd, sizeof(cmd), "umount %s 2>/dev/null || umount -l %s", sd_mount, sd_mount);
			int urc = system(cmd);
			(void)urc;
		}
	}

	// Mount it back, and check rather than hope: a remount that fails silently
	// leaves the player with no card until a reboot. Try the daemon, then the
	// syscall, then busybox, until the mount point actually reads.
	for (int attempt = 0; attempt < 6 && !mount_still_up(); attempt++) {
		if (attempt) {
			sleep(1);
		}
		if (sysserver_available() && sysserver_mount(sd_device, sd_mount) == 0) {
			continue;
		}
		// The same order as at startup (mount_sd_directly in system.c): NTFS
		// last, and ntfs-3g before the kernel's ntfs module, which mounts
		// read-only and would leave the card browsable and nothing else after
		// every USB session. The types are named rather than guessed: busybox
		// guessing tries ntfs like any other type.
		char remount[1600];
		snprintf(remount, sizeof(remount),
				 "mount -t exfat,vfat,ext4,ext3,ext2,ntfs3 %s %s 2>/dev/null || "
				 "ntfs-3g %s %s -o big_writes,noatime 2>/dev/null || mount -t ntfs %s %s",
				 sd_device, sd_mount, sd_device, sd_mount, sd_device, sd_mount);
		int mrc = system(remount);
		(void)mrc;
	}
	fprintf(stderr, "usb: card remounted on %s: %s\n", sd_mount, mount_still_up() ? "yes" : "NO");

	// The databases and the log live on the card that just came back.
	card_files_reopen();

	storage_active = false;

	// What the computer changed is looked for now, in the background.
	if (mount_still_up()) {
		cover_set_cache_dir(sd_mount);
		if (handed_over) {
			library_card_returned(sd_mount);
		}
	}
	if (handed_over && !suppress_popups) {
		gui_post(popup_disconnected_cb, NULL);
	}
}

// Takes the card back from the host if it was handed over, from any thread.
static void take_card_back(const char *why) {
	pthread_mutex_lock(&storage_lock);
	if (storage_active) {
		fprintf(stderr, "usb: %s; taking the card back from the host\n", why);
		storage_restore(true);
	}
	pthread_mutex_unlock(&storage_lock);
}

// The watcher's own export and restore, under the same lock.
static void locked_export(void) {
	pthread_mutex_lock(&storage_lock);
	storage_export();
	pthread_mutex_unlock(&storage_lock);
}

static void locked_restore(void) {
	pthread_mutex_lock(&storage_lock);
	if (storage_active) {
		storage_restore(true);
	}
	pthread_mutex_unlock(&storage_lock);
}

// Where the watcher is with that question, and the question itself made due or
// called off as it moves on.
static usb_choice_t choice;

static void choice_step(bool cable, bool adb) {
	// The walk through /proc last, and only while there is still something to
	// ask. ADB's own gadget has to be the one the computer has set up: at boot
	// the card reader's can be there first.
	bool host = choice == USB_CHOICE_OPEN && cable && adb && adb_gadget_bound() && udc_configured() &&
				storage_card_attached() && adb_is_running();
	usb_choice_t next = usb_choice_next(choice, cable, adb, host, files_wanted);
	if (next != choice) {
		if (next == USB_CHOICE_ASKED) {
			files_wanted = false;
			__atomic_store_n(&question, QUESTION_DUE, __ATOMIC_SEQ_CST);
			fprintf(stderr, "usb: a computer, and ADB is on; asking what the cable is for\n");
		} else if (choice == USB_CHOICE_ASKED) {
			__atomic_store_n(&question, QUESTION_NONE, __ATOMIC_SEQ_CST);
			gui_post(question_withdraw_cb, NULL);
			fprintf(stderr, "usb: %s\n", next == USB_CHOICE_FILES ? "file transfer chosen" : "question called off");
		}
		choice = next;
	}
	if (__atomic_load_n(&question, __ATOMIC_SEQ_CST) == QUESTION_DUE) {
		gui_post(question_show_cb, NULL);
	}
}

static void *usb_thread(void *arg) {
	(void)arg;
	thread_be_background("usb watcher");

	bool exported = false;
	// Set after the PC ejects the medium: the card is back but the cable is
	// still in, and re-exporting now would undo the eject the user just asked
	// for. Cleared when VBUS finally drops.
	bool await_unplug = false;

	// Said once, not once a second.
	bool said_adb = false;

	// The gadget is unbound from the controller while the device sits in
	// standby with no cable (see below).
	bool parked = false;

	// How many more looks must find the card free before it goes to the host.
	int settle = 0;

	// Exports in a row that found the card held. Each one stops the music, so
	// after a few the cable has to be plugged in again.
	int held_exports = 0;

	unsigned seen_owner = __atomic_load_n(&owner_serial, __ATOMIC_SEQ_CST);

	for (;;) {
		// DAC mode owns the controller: stand completely down. Not just "do
		// not rebuild" -- do not look, do not export, do not park. Everything
		// this loop does ends in a write to the gadget, and every one of those
		// writes would land on the audio gadget instead.
		if (dac_owns_usb) {
			choice_step(true, false);
			sleep(1);
			continue;
		}

		// And the same for a DAC or a pair of headphones on the port: the
		// controller is the host's then, and everything below ends in a write
		// to a gadget that has no business existing while it is.
		if (usbaudio_active()) {
			choice_step(false, false);
			sleep(1);
			continue;
		}

		// Slower while the panel is dark. A cable being plugged in is
		// something the user just did, so a second's resolution is worth
		// having with the screen on; in standby it is one more thread waking
		// the CPU every second for the whole night.
		sleep(power_screen_is_on() ? POLL_SECONDS : POLL_SECONDS_STANDBY);

		// The controller changed hands since the last look: whatever was
		// known about the cable belongs to the gadget before. And a card
		// taken back by DAC mode or ADB is not exported any more, whatever
		// this loop last did with it: believing otherwise read the emptied
		// medium as an eject by the host, and the card was not offered again
		// until the cable was pulled.
		unsigned owner = __atomic_load_n(&owner_serial, __ATOMIC_SEQ_CST);
		if (owner != seen_owner) {
			seen_owner = owner;
			await_unplug = false;
			said_adb = false;
		}
		if (exported && !storage_active) {
			exported = false;
		}

		adb_keep_controller();

		// A host that has enumerated this device is a cable, whatever the
		// charger says. On a phone the two can disagree: the power role and the
		// data role are separate on Type-C, so a phone can act as the host
		// while the charger node reads nothing at all -- and treating that as
		// "no cable" is how the gadget ended up being unbound from under a host
		// that was talking to it.
		bool vbus = vbus_present() || udc_configured();

		choice_step(vbus, adb_switched_on());

		if (!vbus) {
			if (exported) {
				locked_restore();
				exported = false;
			}
			await_unplug = false;
			settle = 0;
			held_exports = 0;

			// No cable, panel dark: take the gadget off the controller. A
			// bound gadget keeps the USB PHY and the OTG block clocked --
			// /sys/kernel/debug/clk/clk_summary shows gate_usbphy and
			// gate_otg alive a minute into standby with nothing plugged in --
			// and that is current spent waiting for a cable that is not there.
			// The stock player only ever builds a gadget once a host has
			// turned up; this is the same idea, but only in standby, so
			// nothing about plugging a cable into a device in use changes.
			//
			// Never while ADB is running: the controller is ADB's then, and
			// reclaiming it would cut the connection.
			//
			// And not while audio is open either. Both of these are
			// housekeeping for a cable that is not attached: nothing is
			// waiting for the gadget, so there is no reason to touch the
			// controller in the middle of a track -- a rebind runs the whole
			// gadget script, shell and all, and costs a hole in the sound.
			// Both happen at the next poll after playback stops, and a cable
			// turning up is handled below whatever this decided.
			if (audio_device_is_open()) {
				continue;
			}

			if (!parked && !power_screen_is_on() && !adb_is_running()) {
				gadget_unbind();
				parked = true;
				fprintf(stderr, "usb: no cable and the screen is dark; gadget unbound\n");
			} else if (parked && power_screen_is_on()) {
				// Unless ADB has been switched on meanwhile: the controller is
				// its gadget's now, and adb_keep_controller() sees to it.
				if (!adb_switched_on() && !gadget_rebind()) {
					ensure_storage_gadget();
				}
				parked = false;
				fprintf(stderr, "usb: awake again; gadget rebound\n");
			}
			continue;
		}

		// A cable turned up while the gadget was parked: put it back before
		// anything else, or the host will never see this device.
		if (parked) {
			// Here there is a host waiting, so this happens whatever playback
			// is doing -- but by the cheap route first: the gadget was only
			// unbound, not taken apart, so putting it back is one write.
			typec_force_sink();
			if (!adb_switched_on() && !gadget_rebind()) {
				ensure_storage_gadget();
			}
			parked = false;
			fprintf(stderr, "usb: cable in; gadget rebound\n");
			continue; // give the controller a poll to enumerate
		}

		if (exported) {
			if (host_ejected()) {
				fprintf(stderr, "usb: host ejected the medium, reclaiming the card\n");
				locked_restore();
				exported = false;
				await_unplug = true;
				choice = usb_choice_ejected(choice);
			}
			continue;
		}

		if (await_unplug) {
			continue;
		}

		// ADB is on: the cable is here to carry a shell, not to be a card
		// reader. Exporting the card now unmounts it from under that shell --
		// which is why /mnt/sd_0 came back "Read-only file system" over ADB --
		// and the stock firmware does not do it either. Leave the card where
		// it is, unless "file transfer" was the answer.
		if (choice != USB_CHOICE_FILES && adb_is_running()) {
			if (!said_adb) {
				fprintf(stderr, "usb: ADB is running; the card stays mounted (no mass storage)\n");
				said_adb = true;
			}
			continue;
		}
		said_adb = false;

		// VBUS alone is not a PC -- a wall charger raises it too, and taking
		// the card away (stopping the music with it) for a power brick was
		// exactly the "track would not start while charging" bug. Only a host
		// that has enumerated the gadget counts.
		if (!udc_configured()) {
			continue;
		}

		// What is being saved ends first. And a few looks more after that: files
		// sent over Wi-Fi come one by one, with a gap between them.
		if (card_in_use()) {
			if (settle == 0 && !suppress_popups) {
				gui_post(popup_waiting_cb, NULL);
			}
			settle = SETTLE_POLLS;
			continue;
		}
		if (settle > 0 && --settle > 0) {
			continue;
		}

		card_held = false;
		locked_export();
		exported = storage_active;
		if (card_held) {
			if (held_exports == 0 && !suppress_popups) {
				gui_post(popup_waiting_cb, NULL);
			}
			settle = HELD_POLLS;
			await_unplug = ++held_exports >= HELD_EXPORTS_MAX;
		}
	}

	return NULL;
}

void usb_start(const char *device, const char *mount_point) {
	if (!device || !device[0] || !mount_point || !mount_point[0]) {
		fprintf(stderr, "usb: no card device/mount known; USB mode disabled\n");
		return; // host build, or no card: nothing to export
	}

	bool any_vbus = false;
	for (size_t i = 0; i < sizeof(VBUS_CANDIDATES) / sizeof(VBUS_CANDIDATES[0]); i++) {
		bool have = access(VBUS_CANDIDATES[i], R_OK) == 0;
		fprintf(stderr, "usb: vbus node %s: %s\n", VBUS_CANDIDATES[i], have ? "present" : "missing");
		any_vbus |= have;
	}
	if (!any_vbus) {
		fprintf(stderr, "usb: no VBUS node found; USB mode disabled\n");
		return;
	}
	if (access("/sys/kernel/config", F_OK) != 0) {
		fprintf(stderr, "usb: no configfs on this kernel; USB mode disabled\n");
		return;
	}

	// The port is a peripheral from here on, whatever is at the other end of
	// the cable. The stock player re-applies its own saved choice at every boot
	// for the same reason: the role is not remembered across one.
	typec_force_sink();

	snprintf(sd_device, sizeof(sd_device), "%s", device);
	snprintf(sd_mount, sizeof(sd_mount), "%s", mount_point);

	// The empty-medium gadget goes up right away, unless ADB owns the
	// controller -- then its gadget provides the enumeration signal instead.
	// "Owns" includes the moment before adbd has bound it: started just
	// before this, it may not have got that far, and a card reader bound now
	// would keep it off the controller (see adb_keep_controller()).
	if (!adb_gadget_bound() && !(adb_switched_on() && adb_is_running())) {
		ensure_storage_gadget();
	}

	pthread_t thread;
	if (pthread_create(&thread, NULL, usb_thread, NULL) == 0) {
		pthread_detach(thread);
		fprintf(stderr, "usb: watching for a USB host (exporting %s)\n", sd_device);
	}
}
