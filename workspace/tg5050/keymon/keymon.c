// tg5050
#define FN_SWITCH_GPIO_PATH "/sys/class/gpio/gpio363/value"
#define START_ADJUSTS_COLORTEMP 0
#define HOME_TOGGLE_EDGE PRESSED
#define HOME_TOGGLE_DELAY_MS 0

#include "generic_keymon.c"

static void buzz(int taps) {
	for (int i = 0; i < taps; i++) {
		if (i)
			usleep(100000);
		system("echo 45875 > /sys/class/motor/level"); // 70% of the 16-bit level: 50% is imperceptible
		usleep(100000);
		system("echo 0 > /sys/class/motor/level");
	}
}

static void platform_input(int fd, const struct input_event* ev, int menu_held) {}
static void platform_input_reset(void) {}
