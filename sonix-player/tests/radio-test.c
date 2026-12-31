// Changing station while the one before does not answer, on a server of our own.
#include <arpa/inet.h>
#include <assert.h>
#include <netdb.h>
#include <signal.h>
#include <sys/socket.h>

#include "src/system/streaming/radio.c"

static _Atomic int outputs, writes;
bool audio_external_begin(int rate, int channels, int bits) {
	(void)rate, (void)channels, (void)bits;
	assert(++outputs == 1); // one card, one writer
	return true;
}
void audio_external_end(void) { outputs--; }
int audio_external_write(const void *pcm, int frames) {
	(void)pcm, (void)frames;
	assert(outputs == 1);
	writes++;
	usleep(20000);
	return frames;
}
void audio_stop(void) {}
void eq_process(int16_t *pcm, int frames, int channels, int rate) { (void)pcm, (void)frames, (void)channels, (void)rate; }
void eq_process_s32(int32_t *pcm, int frames, int channels, int rate) { (void)pcm, (void)frames, (void)channels, (void)rate; }
void playhistory_left(void) {}
void thread_be_background(const char *name) { (void)name; }
const char *tr(const char *key) { return key; }
const char *config_get(const char *section, const char *key, const char *fallback) { return (void)section, (void)key, fallback; }
const char *config_path(void) { return ""; }
void file_identity_read(const char *path, file_identity_t *out) { (void)path, (void)out; }
bool file_identity_changed(const char *path, const file_identity_t *known) { return (void)path, (void)known, false; }
void onair_clean(char *title, size_t size) { (void)title, (void)size; }
bool tls_available(void) { return false; }
tls_conn_t *tls_client(int fd, const char *host, char *err, size_t size) { return (void)fd, (void)host, (void)err, (void)size, NULL; }
int tls_read(tls_conn_t *c, void *buf, int len) { return (void)c, (void)buf, (void)len, -1; }
int tls_write(tls_conn_t *c, const void *buf, int len) { return (void)c, (void)buf, (void)len, -1; }
void tls_free(tls_conn_t *c) { (void)c; }
void drmp3dec_init(drmp3dec *dec) { (void)dec; }
int drmp3dec_decode_frame(drmp3dec *dec, const drmp3_uint8 *data, int size, void *pcm, drmp3dec_frame_info *info) {
	(void)dec, (void)data, (void)size, (void)pcm;
	info->frame_bytes = 0;
	return 0;
}
radioflac_t *radioflac_open(bool ogg, radioflac_read_fn read, void *user) { return (void)ogg, (void)read, (void)user, NULL; }
int radioflac_read(radioflac_t *f, int32_t *pcm, int max) { return (void)f, (void)pcm, (void)max, -1; }
void radioflac_format(const radioflac_t *f, int *rate, int *channels, int *bits) { (void)f, (void)rate, (void)channels, (void)bits; }
bool radioflac_take_title(radioflac_t *f, char *out, size_t size) { return (void)f, (void)out, (void)size, false; }
void radioflac_close(radioflac_t *f) { (void)f; }

// A decoder that makes a frame of every 64 bytes.
static int aac_held;
aacdec_t *aacdec_open_adts(void) { return aac_held = 0, (aacdec_t *)&aac_held; }
int aacdec_fill(aacdec_t *d, const unsigned char *data, int len) {
	(void)d, (void)data;
	int take = aac_held ? 0 : len < 64 ? len : 64;
	aac_held += take;
	return take;
}
int aacdec_pull(aacdec_t *d, short *pcm, int capacity) {
	(void)d, (void)pcm, (void)capacity;
	int frames = aac_held ? 1024 : 0;
	aac_held = 0;
	return frames;
}
int aacdec_sample_rate(const aacdec_t *d) { return (void)d, 44100; }
int aacdec_channels(const aacdec_t *d) { return (void)d, 2; }
void aacdec_close(aacdec_t *d) { (void)d; }

// "slow" takes three seconds to be looked up, and is then not found.
int getaddrinfo(const char *host, const char *service, const struct addrinfo *hints, struct addrinfo **out) {
	(void)hints;
	if (strcmp(host, "slow") == 0) {
		sleep(3);
		return EAI_NONAME;
	}
	struct sockaddr_in *address = calloc(1, sizeof(*address));
	address->sin_family = AF_INET;
	address->sin_port = htons((uint16_t)atoi(service));
	address->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	struct addrinfo *a = calloc(1, sizeof(*a));
	a->ai_family = AF_INET;
	a->ai_socktype = SOCK_STREAM;
	a->ai_addr = (struct sockaddr *)address;
	a->ai_addrlen = sizeof(*address);
	*out = a;
	return 0;
}
void freeaddrinfo(struct addrinfo *a) { free(a->ai_addr), free(a); }

static int listener;

static void *client_main(void *arg) {
	int fd = (int)(intptr_t)arg;
	char request[2048];
	ssize_t n = recv(fd, request, sizeof(request) - 1, 0);
	request[n > 0 ? n : 0] = '\0';
	if (strstr(request, "GET /live")) {
		const char *head = "HTTP/1.0 200 OK\r\nContent-Type: audio/aac\r\n\r\n";
		send(fd, head, strlen(head), 0);
		unsigned char frame[64] = {0xFF, 0xF1, 0x50, 0x80, 0x08, 0x1F, 0xFC};
		while (send(fd, frame, sizeof(frame), 0) > 0) {
		}
	} else { // takes the request and says nothing
		while (recv(fd, request, sizeof(request), 0) > 0) {
		}
	}
	close(fd);
	return NULL;
}

static void *server_main(void *arg) {
	(void)arg;
	for (;;) {
		int fd = accept(listener, NULL, NULL);
		pthread_t t;
		pthread_create(&t, NULL, client_main, (void *)(intptr_t)fd);
		pthread_detach(t);
	}
	return NULL;
}

static double now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + t.tv_nsec / 1e9;
}

static bool plays_within(double seconds) {
	for (double end = now() + seconds; now() < end; usleep(20000)) {
		radio_now_t state;
		radio_get_now(&state);
		if (state.playing) {
			return true;
		}
	}
	return false;
}

int main(void) {
	signal(SIGPIPE, SIG_IGN);

	// A name that ends in the middle of an escape is read to its end only.
	char *cut = strdup("\"ab\\u12"), text[32];
	unescape_into(cut, text, sizeof(text));
	assert(strncmp(text, "ab", 2) == 0);
	free(cut);
	unescape_into("\"\\u00e8!\"", text, sizeof(text));
	assert(strcmp(text, "\xC3\xA8!") == 0);

	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t size = sizeof(address);
	listener = socket(AF_INET, SOCK_STREAM, 0);
	assert(bind(listener, (struct sockaddr *)&address, size) == 0 && listen(listener, 8) == 0);
	getsockname(listener, (struct sockaddr *)&address, &size);
	pthread_t t;
	pthread_create(&t, NULL, server_main, NULL);

	radio_station_t live = {0}, silent = {0}, silent_hls = {0}, slow = {0};
	int port = ntohs(address.sin_port);
	snprintf(live.url, sizeof(live.url), "http://here:%d/live", port);
	snprintf(silent.url, sizeof(silent.url), "http://here:%d/silent", port);
	snprintf(silent_hls.url, sizeof(silent_hls.url), "http://here:%d/silent.m3u8", port);
	snprintf(slow.url, sizeof(slow.url), "http://slow/live");

	const radio_station_t *before[] = {&silent, &silent_hls, &slow, &live};
	for (int i = 0; i < 4; i++) {
		assert(radio_play(before[i]));
		usleep(300000);
		double start = now();
		assert(radio_play(&live));
		assert(now() - start < 0.5); // the interface is waiting
		assert(plays_within(5));
		radio_now_t state;
		radio_get_now(&state);
		assert(!state.error[0]);

		start = now();
		radio_stop();
		assert(now() - start < 0.5);
		assert(outputs == 0);
		int then = writes;
		usleep(100000);
		assert(writes == then && !radio_is_playing());
	}

	puts("radio tests passed");
	return 0;
}
