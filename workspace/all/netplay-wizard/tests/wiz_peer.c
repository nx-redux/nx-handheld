// One side of a netplay pairing as its own process: the wizard's real host and
// joiner code over 127.0.0.1 (its USB Cable mode, whose peer address is known),
// without a screen. Used by test_wiz_net.sh; everything shown goes to stdout.
//
//   wiz_peer host <game> <caps> [--serve]          offer one save
//   wiz_peer client <game> <caps> [--serve] [--back]   --back: B at every question
//   wiz_peer raw <line|-|bye>...                   send lines; "-" prints one line
//                                                  from the host, "bye" closes
#include <arpa/inet.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "wiz_stubs.h"
#include "wizard.h"

SDL_Surface* wiz_screen;
struct Fonts font;
volatile bool app_quit;
char wiz_hotspot_code[8];
static bool go_back;

static void show(const char* what, const char* text) {
	static char last[512];
	char line[512];
	int n = snprintf(line, sizeof(line), "%s: %s", what, text);
	for (int i = 0; i < n && i < (int)sizeof(line); i++)
		if (line[i] == '\n')
			line[i] = ' ';
	if (strcmp(line, last) == 0)
		return;
	snprintf(last, sizeof(last), "%s", line);
	puts(line);
	fflush(stdout);
}

uint32_t SDL_GetTicks(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
void GFX_startFrame(void) {}
void GFX_sync(void) {
	usleep(5000);
}
void GFX_flip(SDL_Surface* s) {
	(void)s;
}
void GFX_clear(SDL_Surface* s) {
	(void)s;
}
void GFX_clearLayers(int layer) {
	(void)layer;
}
void PAD_poll(void) {}
bool PAD_justPressed(int btn) {
	(void)btn;
	return false;
}
void PWR_update(bool* dirty, void* setting, void* before, void* after) {
	(void)dirty, (void)setting, (void)before, (void)after;
}
void mkdir_p(const char* path) {
	(void)path;
}
void UI_renderWaitingScreen(SDL_Surface* s, const char* title, const char* big, const char* instruction, const char* status, char** hints) {
	(void)s, (void)title, (void)big, (void)instruction, (void)hints;
	show("waiting", status);
}
void UI_renderCenteredMessage(SDL_Surface* s, const char* message) {
	(void)s;
	show("status", message);
}
int UI_renderButtonHintBar(SDL_Surface* s, char** hints) {
	(void)s, (void)hints;
	return 0;
}
void UI_noticeModal(SDL_Surface* s, const char* title, const char* message, char** hints, uint32_t ms, const volatile bool* quit) {
	(void)s, (void)title, (void)hints, (void)ms, (void)quit;
	show("error", message);
}
bool UI_confirmModalHints(SDL_Surface* s, const char* title, const char* subtitle, char** hints, const volatile bool* quit, bool clear, bool reset) {
	(void)s, (void)title, (void)hints, (void)quit, (void)clear, (void)reset;
	show("question", subtitle);
	return !go_back;
}
ListViewAction UI_listViewHandleInput(ListView* v) {
	(void)v;
	return (ListViewAction){LISTVIEW_NONE, 0};
}
void UI_listViewReset(ListView* v, int count, const void* id) {
	(void)v, (void)count, (void)id;
}
void UI_listViewRender(ListView* v, SDL_Surface* s) {
	(void)v, (void)s;
}
bool UI_listViewBusy(ListView* v) {
	(void)v;
	return false;
}
void UI_listViewTickIdle(ListView* v) {
	(void)v;
}

int WIFI_direct_getIP(char* ip, size_t size) {
	(void)ip, (void)size;
	return -1;
}
// The files themselves go over rsync, which is not part of this test.
int wiz_sync_serve_start(const char* serve_dir, const char* client_ip) {
	(void)serve_dir;
	show("serving", client_ip);
	return 0;
}
void wiz_sync_serve_stop(void) {}
int wiz_sync_pull(const char* host_ip, const char* fetch_to, char names[][64], int count) {
	(void)host_ip, (void)fetch_to;
	for (int i = 0; i < count; i++)
		show("fetched", names[i]);
	return 0;
}

static int raw_peer(int argc, char** argv) {
	struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(WIZ_TCP_PORT)};
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	int fd = -1;
	for (int i = 0; i < 100; i++) { // the host may still be starting
		fd = socket(AF_INET, SOCK_STREAM, 0);
		if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) == 0)
			break;
		close(fd);
		fd = -1;
		usleep(50000);
	}
	if (fd < 0)
		return 1;
	FILE* f = fdopen(fd, "r+");
	setvbuf(f, NULL, _IONBF, 0);
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "bye") == 0) {
			break;
		} else if (strcmp(argv[i], "-") == 0) {
			char line[512];
			if (!fgets(line, sizeof(line), f)) {
				show("host", "(closed)");
				break;
			}
			line[strcspn(line, "\n")] = '\0';
			show("host", line);
		} else {
			fprintf(f, "%s\n", argv[i]);
		}
	}
	fclose(f);
	return 0;
}

static void on_alarm(int sig) {
	(void)sig;
	app_quit = true;
}

int main(int argc, char** argv) {
	if (argc > 2 && strcmp(argv[1], "raw") == 0)
		return raw_peer(argc - 2, argv + 2);
	if (argc < 4)
		return 2;
	WizArgs args = {.game = argv[2], .caps = argv[3], .max_players = 2};
	for (int i = 4; i < argc; i++) {
		if (strcmp(argv[i], "--back") == 0)
			go_back = true;
		if (strcmp(argv[i], "--serve") == 0) {
			args.serve_dir = getenv("WIZ_PEER_SAVES");
			args.fetch_to = args.serve_dir;
			snprintf(args.patterns[0], sizeof(args.patterns[0]), "nxsave.srm");
			args.pattern_count = 1;
		}
	}
	// a side left alone gives up, like B on its screen
	signal(SIGALRM, on_alarm);
	alarm(getenv("WIZ_PEER_LIMIT") ? (unsigned)atoi(getenv("WIZ_PEER_LIMIT")) : 20);

	WizSession s = {.mode = "usb", .peer_ip = "127.0.0.1"};
	bool host = strcmp(argv[1], "host") == 0;
	snprintf(s.role, sizeof(s.role), "%s", argv[1]);
	int rc = host ? wiz_host_rendezvous(&args, &s) : wiz_client_rendezvous(&args, &s);
	printf("result: %d players=%d peer=%s caps=%s\n", rc, s.num_players, s.peer_ip, s.peer_caps);
	return 0;
}
