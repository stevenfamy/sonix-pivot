// The Wi-Fi transfer and the card handed to a computer. Linux, as root: it
// mounts a card and runs programs under the server's names.
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "src/system/net/webcgi.c"
#include "src/system/net/wifitransfer.c"

#define CARD "/mnt/sd_0"

static bool with_computer;
bool usb_storage_active(void) { return with_computer; }
const char *storage_sd_root(void) { return CARD; }
const char *tr(const char *key) { return key; }
void logging_child_stdio(void) {}
void webmove_start(void) {}
const char *lang_current(void) { return "English"; }
bool config_get_bool(const char *section, const char *key, bool fallback) { return section && key && fallback; }
void config_set_bool(const char *section, const char *key, bool value) { (void)section, (void)key, (void)value; }
bool config_save(void) { return true; }
bool mdns_start(const char *name, uint16_t port) { return name && port; }
void mdns_stop(void) {}
bool mdns_running(void) { return false; }
void mdns_hostname(char *out, int size) { snprintf(out, (size_t)size, "%s", ""); }
bool wifi_interface_address(char *out, size_t size) { return out && !size; }

static pid_t start_program(const char *path, const char *arg) {
	pid_t pid = fork();
	if (pid == 0) {
		execl(path, path, arg, (char *)NULL);
		_exit(127);
	}
	usleep(200 * 1000);
	return pid;
}

static int mounts_of_card(void) {
	FILE *f = fopen("/proc/mounts", "r");
	char line[512];
	int n = 0;
	while (fgets(line, sizeof(line), f)) {
		n += strncmp(line, "testcard ", 9) == 0;
	}
	fclose(f);
	return n;
}

int main(void) {
	assert(system("mkdir -p " CARD " /t && mount -t tmpfs testcard " CARD) == 0);
	assert(system("cp /bin/sleep /t/upload.cgi && cp /bin/sleep /t/thttpd && ln -s upload.cgi /t/upload") == 0);
	// the firmware's own switch-off, for want of killall here
	assert(system("printf '#!/bin/sh\\nfor p in /proc/[0-9]*; do read n < $p/comm; "
				  "case $n in thttpd|*.cgi) kill ${p#/proc/};; esac; done 2>/dev/null\\nexit 0\\n' > " CGIC_DISABLE
				  " && chmod +x " CGIC_DISABLE) == 0);

	// a program at work, and one that has ended and was not collected
	assert(!wifitransfer_working());
	pid_t upload = start_program("/t/upload", "60");
	assert(wifitransfer_working());
	kill(upload, SIGKILL);
	usleep(200 * 1000);
	assert(!wifitransfer_working());
	waitpid(upload, NULL, 0);

	// the card has two names, and letting go takes the server's away
	signal(SIGCHLD, SIG_IGN); // the server here has nobody else to collect it
	g_served_code = 0;
	start_program("/t/thttpd", "60");
	start_program("/t/upload", "60"); // cgic_disable does not know this name
	start_program("/t/upload.cgi", "60");
	assert(start_server());
	assert(mounts_of_card() == 2);
	signal(SIGCHLD, SIG_DFL);
	assert(wifitransfer_let_go());
	assert(!process_running("thttpd") && !wifitransfer_working());
	assert(mounts_of_card() == 1);
	assert(umount(CARD) == 0 && mounts_of_card() == 0);

	// a delete is not killed, and the card is not let go of while it runs
	assert(system("ln -s upload.cgi /t/delete") == 0);
	pid_t delete = start_program("/t/delete", "60");
	assert(!wifitransfer_let_go());
	kill(delete, SIGKILL);
	waitpid(delete, NULL, 0);
	assert(wifitransfer_let_go());

	// nothing starts while the computer has the card
	with_computer = true;
	assert(!start_server());
	assert(!g_card_bound);

	// a start that arrives after the switch has gone off again starts nothing
	with_computer = false;
	g_enabled = false;
	apply_thread((void *)1);
	assert(!g_card_bound);

	// a server that was started without a code does not stay up for one with it,
	// and what is served then has nothing of the firmware's in it
	signal(SIGCHLD, SIG_IGN);
	g_served_code = 0;
	start_program("/t/thttpd", "60");
	g_ask_code = true;
	assert(!start_server()); // there is no thttpd to start here
	assert(!process_running("thttpd"));
	signal(SIGCHLD, SIG_DFL);
	assert(same_directory(WEB_CODE_DIR "/upload", "/proc/self/exe"));
	assert(access(WEB_CODE_DIR "/index.html", R_OK) == 0 && access(WEB_CODE_DIR "/cgi-bin", F_OK) != 0);
	stop_server();
	assert(access(WEB_CODE_DIR "/index.html", F_OK) != 0);

	// a new code every time it is switched on, the same one until it goes off
	char code[7], again[7];
	bool locked;
	assert(!wifitransfer_code(code, &locked));
	wifitransfer_set_enabled(true);
	assert(wifitransfer_code(code, &locked) && !locked);
	wifitransfer_set_enabled(true); // the watchdog
	assert(wifitransfer_code(again, &locked) && strcmp(code, again) == 0);
	wifitransfer_set_enabled(false);
	assert(!wifitransfer_code(again, &locked));
	wifitransfer_set_enabled(true);
	assert(wifitransfer_code(again, &locked) && strcmp(code, again) != 0); // one in a million
	wifitransfer_set_enabled(false);

	puts("wifitransfer card test passed");
	return 0;
}
