// What a phone pushes, downloaded from a server of our own.
#include <arpa/inet.h>
#include <assert.h>
#include <signal.h>

#include "src/system/net/tls.h"
#include "src/system/remote/dlna.c"

static bool card = true;
bool storage_card_attached(void) { return card; }
bool usb_storage_active(void) { return false; }
void thread_be_background(const char *name) { (void)name; }
const char *tr(const char *key) { return key; }
int sysserver_request(const char *command, char *reply, size_t size) { return (void)command, (void)reply, (void)size, -1; }
int sysserver_request_timeout(const char *command, char *reply, size_t size, int ms) { return (void)command, (void)reply, (void)size, (void)ms, -1; }
bool sysserver_safe_quoted(const char *text, char *out, size_t size) { return (void)text, (void)out, (void)size, false; }
bool tls_available(void) { return false; }
tls_conn_t *tls_client(int fd, const char *host, char *err, size_t size) { return (void)fd, (void)host, (void)err, (void)size, NULL; }
int tls_read(tls_conn_t *c, void *buf, int len) { return (void)c, (void)buf, (void)len, -1; }
int tls_write(tls_conn_t *c, const void *buf, int len) { return (void)c, (void)buf, (void)len, -1; }
void tls_free(tls_conn_t *c) { (void)c; }

static int server, port;
static _Atomic int asked;

// "/silent" never answers, "/huge" says it is 1.5 GB, anything else is a short song.
static void *serve(void *unused) {
	(void)unused;
	for (;;) {
		int fd = accept(server, NULL, NULL);
		char line[1024] = "";
		assert(fd >= 0 && recv(fd, line, sizeof(line) - 1, 0) > 0);
		asked++;
		if (strstr(line, "/silent")) {
			continue; // left open
		}
		const char *answer = strstr(line, "/huge") ? "HTTP/1.1 200 OK\r\nContent-Length: 1610612736\r\n\r\nsong"
												   : "HTTP/1.1 200 OK\r\nContent-Type: audio/flac\r\nContent-Length: 4\r\n\r\nsong";
		send(fd, answer, strlen(answer), 0);
		shutdown(fd, SHUT_WR);
		close(fd);
	}
	return NULL;
}

static void push(const char *what) {
	char cmd[128];
	snprintf(cmd, sizeof(cmd), "set_uri:http://127.0.0.1:%d/%s", port, what);
	handle(-1, cmd);
	handle(-1, "play@0");
}

// Up to `ms` for every download to have ended.
static bool all_ended(int ms) {
	for (usleep(50000); ms > 0 && dlna_fetching(); ms -= 10) {
		usleep(10000);
	}
	return !dlna_fetching();
}

int main(int argc, char **argv) {
	assert(argc == 2);
	signal(SIGPIPE, SIG_IGN);
	struct sockaddr_in at = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t size = sizeof(at);
	server = socket(AF_INET, SOCK_STREAM, 0);
	assert(bind(server, (struct sockaddr *)&at, sizeof(at)) == 0 && listen(server, 8) == 0);
	assert(getsockname(server, (struct sockaddr *)&at, &size) == 0);
	port = ntohs(at.sin_port);
	pthread_t t;
	pthread_create(&t, NULL, serve, NULL);
	snprintf(cache_root, sizeof(cache_root), "%s/dlna", argv[1]);
	dlna_state_t now;
	dlna_command_t play;

	// Without a card nothing is asked for.
	card = false;
	push("song");
	assert(all_ended(1000) && asked == 0 && !dlna_take_command(&play));
	dlna_get_state(&now);
	assert(strcmp(now.error, "dlna_needs_a_microsd_card") == 0);
	card = true;

	push("huge");
	assert(all_ended(1000) && !dlna_take_command(&play));
	dlna_get_state(&now);
	assert(strcmp(now.error, "system_update_no_space") == 0);

	// Skipping through tracks a server is slow with: none waits for its timeout,
	// and the last one plays.
	for (int i = 0; i < 5; i++) {
		push("silent");
		usleep(20000);
	}
	push("song");
	assert(all_ended(1000));
	assert(dlna_take_command(&play) && play.kind == DLNA_CMD_PLAY && access(play.path, F_OK) == 0);
	puts("dlna: all passed");
	return 0;
}
