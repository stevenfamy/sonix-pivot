// What the Bluetooth log writes down of a line, and what it leaves out.
#define _GNU_SOURCE
#include <assert.h>

#include "src/system/bluetooth/btlog.c"

bool config_get_bool(const char *s, const char *k, bool d) { return s && k && d; }
void config_set_bool(const char *s, const char *k, bool v) { (void)s, (void)k, (void)v; }
bool config_save(void) { return true; }
const char *tr(const char *key) { return key; }
void logging_set_line_tap(logging_line_tap_t tap) { (void)tap; }
void bluetooth_daemon_debug_on(void) {}

static void check(const char *line, const char *kept) {
	size_t len = public_length(line, strlen(line));
	if (len != strlen(kept) || strncmp(line, kept, len) != 0) {
		printf("WRONG: \"%s\" -> \"%.*s\"\n", line, (int)len, line);
		exit(1);
	}
}

int main(void) {
	check("        Link key: 00112233445566778899aabbccddeeff", "        Link key:");
	check("        Long term key: 00112233445566778899aabbccddeeff", "        Long term key:");
	check("        Identity Resolving Key: 0011223344556677", "        Identity Resolving Key:");
	check("        PIN code: 0000", "        PIN code:");
	check("        Passkey: 123456", "        Passkey");
	check("bluetooth: passkey 123456 shown", "bluetooth: passkey");
	check("        Key type: Unauthenticated Combination key from P-192 (0x04)",
		  "        Key type: Unauthenticated Combination key from P-192 (0x04)");
	check("> HCI Event: Link Key Notification (0x18) plen 23", "> HCI Event: Link Key Notification (0x18) plen 23");
	check("        Encryption key size: 16", "        Encryption key size: 16");
	check("        Address: 00:11:22:33:44:55 (Sony)", "        Address: 00:11:22:33:44:55 (Sony)");

	// and all the way into the ring
	accepting = true;
	push_text("        Link key: 0011aabb");
	ring[ring_len] = '\0';
	assert(strstr(ring, "Link key: (not logged)\n") && !strstr(ring, "0011aabb"));
	puts("btlog: ok");
	return 0;
}
