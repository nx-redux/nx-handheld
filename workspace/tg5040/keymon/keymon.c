// tg5040
#include <sys/ioctl.h>

#include "emu_shortcuts.h"

#define FN_SWITCH_GPIO_PATH "/sys/class/gpio/gpio243/value"
#define START_ADJUSTS_COLORTEMP 1

// Home (the Brick Pro only; the Brick has no Home button and never emits it): toggle on the RELEASE edge. Once the
// OSD is up, trimui_osdd grabs the virtual pad that carries Home, so keymon never sees the closing press — the daemon
// handles that itself (device/brickpro/trimui_osdd maps Home to its cancel key, acting on button-up). Toggling on the
// press edge would let the daemon grab the pad mid-press and consume the release of the very same press as a cancel:
// the OSD flashes and closes. The release edge alone is not enough either: the daemon also holds the pad open while
// hidden and only discards its copy of the release once its SDL loop has pumped it (it polls every ~10 ms), while it
// polls /tmp/show_osdd every 33 ms — a show written at the release instant usually activates the panel first, and the
// same release then closes it (9 of 10 taps). So the toggle waits until the daemon has discarded the release.
#define HOME_TOGGLE_EDGE RELEASED
#define HOME_TOGGLE_DELAY_MS 80

#include "generic_keymon.c"

// Brick ports: the global "Toggle D-pad Joystick" shortcut. minarch does it
// itself; a port reads the pad directly, so while ports_launch.sh's marker
// exists keymon toggles trimui_inputd's flags, which send the D-pad as the
// left stick (ports_launch.sh clears them and the marker at start and exit).
// The stock inputd needs both: input_dpad_to_joystick alone still sends the
// hat; with input_no_dpad only the stick.
#define PORTS_ACTIVE_PATH "/tmp/nx_ports_active"
#define INPUTD_PATH "/tmp/trimui_inputd"
#define INPUTD_JOYSTICK_PATH INPUTD_PATH "/input_dpad_to_joystick"
#define INPUTD_NO_DPAD_PATH INPUTD_PATH "/input_no_dpad"
// The BTN_ID_* (defines.h) shortcut labels count from; defines.h itself pulls
// in SDL and platform.h's CODE_* names.
enum { PAD_UP,
	   PAD_DOWN,
	   PAD_LEFT,
	   PAD_RIGHT,
	   PAD_L2 = 12,
	   PAD_R2 = 13 };
// TRIMUI Player1 keys by BTN_ID (the JOY_* indices in order), 0 = not a key:
// the D-pad is a hat (ABS_X/ABS_Y while the flag is on), L2/R2 are axes and
// L4/R4 are the Brick Pro's.
static const int pad_codes[SHORTCUT_BUTTON_COUNT] = {
	[4] = BTN_EAST,	   // A
	[5] = BTN_SOUTH,   // B
	[6] = BTN_WEST,	   // X (308, JOY 3)
	[7] = BTN_NORTH,   // Y (307, JOY 2)
	[8] = BTN_START,   // START
	[9] = BTN_SELECT,  // SELECT
	[10] = BTN_TL,	   // L1
	[11] = BTN_TR,	   // R1
	[14] = BTN_THUMBL, // L3 (F1)
	[15] = BTN_THUMBR, // R3 (F2)
};

// Motor strength varies by model, so the confirmation buzz voltage is tuned
// per device; each tap is 100 ms. Levels chosen by A/B on hardware:
//   Brick Pro : 2.0 V  (strong motor; 3.3 V felt too harsh, 0.9 V too soft).
//   Brick     : 3.3 V  (weak motor; 1.5 V / 100 ms was imperceptible).
//   others (Smart Pro on tg5040): 1.5 V, untested.
static void buzz(int taps) {
	const char* device = getenv("DEVICE");
	if (device && strcmp(device, "brickpro") == 0)
		system("echo 2000000 > /sys/class/motor/voltage");
	else if (device && strcmp(device, "brick") == 0)
		system("echo 3300000 > /sys/class/motor/voltage");
	else
		system("echo 1500000 > /sys/class/motor/voltage");
	for (int i = 0; i < taps; i++) {
		if (i)
			usleep(100000);
		system("echo 1 > /sys/class/gpio/gpio227/value");
		usleep(100000);
		system("echo 0 > /sys/class/gpio/gpio227/value");
	}
}

// The bound button (BTN_ID, -1 = none) and whether it needs MENU held, read
// again whenever the marker changes (one port launch).
static int dpad_shortcut_btn = -1;
static int dpad_shortcut_mod = 0;
static struct stat dpad_shortcut_marker;

// 1 when a port runs and the shortcut is bound
static int dpad_shortcut_armed(void) {
	struct stat st;
	if (stat(PORTS_ACTIVE_PATH, &st) != 0)
		return 0;
	if (st.st_ino != dpad_shortcut_marker.st_ino || st.st_mtime != dpad_shortcut_marker.st_mtime) {
		dpad_shortcut_marker = st;
		int labels[SHORTCUT_COUNT];
		char path[256];
		const char* dir = getenv("USERDATA_PATH");
		dpad_shortcut_btn = -1;
		if (dir && EmuShortcuts_getPath(path, sizeof(path), dir, getenv("DEVICE")) && EmuShortcuts_read(path, labels))
			EmuShortcuts_fromLabel(labels[SHORTCUT_TOGGLE_DPAD_JOYSTICK], &dpad_shortcut_btn, &dpad_shortcut_mod);
	}
	return dpad_shortcut_btn >= 0;
}

// A BTN_ID went down: toggle the flags when it completes the shortcut. The
// press still reaches the port (keymon only listens), as in minarch.
static void dpad_shortcut_pressed(int btn_id, int menu_held) {
	if (!dpad_shortcut_armed() || btn_id != dpad_shortcut_btn || menu_held != dpad_shortcut_mod)
		return;
	if (access(INPUTD_JOYSTICK_PATH, F_OK) == 0) {
		unlink(INPUTD_JOYSTICK_PATH);
		unlink(INPUTD_NO_DPAD_PATH);
		buzz(2); // D-pad
	} else {
		mkdir(INPUTD_PATH, 0755);
		close(open(INPUTD_NO_DPAD_PATH, O_CREAT | O_WRONLY, 0644));
		close(open(INPUTD_JOYSTICK_PATH, O_CREAT | O_WRONLY, 0644));
		buzz(1); // Joystick
	}
}

// D-pad directions (bit per BTN_ID) from the hat, or from ABS_X/ABS_Y
// while the flags send the D-pad there, and L2/R2 from their axes; press edges
// go to dpad_shortcut_pressed.
static uint32_t abs_held = 0;
static void dpad_shortcut_abs(int fd, const struct input_event* ev, int menu_held) {
	uint32_t lo, hi;
	int v = ev->value;
	switch (ev->code) {
	case ABS_HAT0X:
	case ABS_X:
		lo = 1 << PAD_LEFT, hi = 1 << PAD_RIGHT;
		break;
	case ABS_HAT0Y:
	case ABS_Y:
		lo = 1 << PAD_UP, hi = 1 << PAD_DOWN;
		break;
	case ABS_Z:
	case ABS_RZ:
		lo = 0, hi = 1 << (ev->code == ABS_Z ? PAD_L2 : PAD_R2);
		break;
	default:
		return;
	}
	// the hat is -1/0/1, the stick and triggers count past half range
	int threshold = 0;
	if (ev->code != ABS_HAT0X && ev->code != ABS_HAT0Y) {
		struct input_absinfo info;
		threshold = ioctl(fd, EVIOCGABS(ev->code), &info) == 0 ? info.maximum / 2 : 0;
	}
	uint32_t held = (v < -threshold ? lo : 0) | (v > threshold ? hi : 0);
	uint32_t pressed = held & ~abs_held;
	abs_held = (abs_held & ~(lo | hi)) | held;
	for (int id = 0; pressed; id++, pressed >>= 1)
		if (pressed & 1)
			dpad_shortcut_pressed(id, menu_held);
}

static int is_brick(void) {
	static int cached = -1;
	if (cached < 0) {
		const char* device = getenv("DEVICE");
		cached = device && strcmp(device, "brick") == 0;
	}
	return cached;
}

static void platform_input(int fd, const struct input_event* ev, int menu_held) {
	if (!is_brick())
		return;
	if (ev->type == EV_ABS)
		dpad_shortcut_abs(fd, ev, menu_held);
	else if (ev->type == EV_KEY && ev->value == PRESSED)
		for (int id = 0; id < SHORTCUT_BUTTON_COUNT; id++)
			if (pad_codes[id] == ev->code)
				dpad_shortcut_pressed(id, menu_held);
}

static void platform_input_reset(void) {
	abs_held = 0;
}
