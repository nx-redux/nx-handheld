#include "usblink_state.h"
#include "../common/file_util.h"
#include "../common/settings_kv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOST_IP "10.99.0.1"
#define DEVICE_IP "10.99.0.2"

void usblink_state_from_link(const UsbLink* l, const char* error, UsbLinkState* out) {
	memset(out, 0, sizeof(*out));
	snprintf(out->error, sizeof(out->error), "%s", error ? error : "");
	if (l->phase == USBLINK_ERROR) {
		strcpy(out->link, "error");
		return;
	}
	if (l->phase != USBLINK_UP) {
		strcpy(out->link, "down");
		return;
	}
	strcpy(out->link, "up");
	bool host = (l->side == USBLINK_SIDE_HOST);
	strcpy(out->side, host ? "host" : "device");
	strcpy(out->local_ip, host ? HOST_IP : DEVICE_IP);
	strcpy(out->peer_ip, host ? DEVICE_IP : HOST_IP);
}

// Written to a temp file and renamed, so a reader (the wizard polls this every
// frame) never sees half a file.
int usblink_state_write(const char* path, const UsbLinkState* s) {
	char tmp[PATH_MAX + 8];
	FILE* f = file_atomic_open(path, tmp, sizeof(tmp));
	if (!f)
		return -1;
	bool ok = fprintf(f, "USBLINK_LINK=%s\nUSBLINK_SIDE=%s\nUSBLINK_LOCAL_IP=%s\nUSBLINK_PEER_IP=%s\nUSBLINK_ERROR=%s\n",
					  s->link, s->side, s->local_ip, s->peer_ip, s->error) >= 0;
	return file_atomic_finish(f, tmp, path, ok) ? 0 : -1;
}

int usblink_state_read(const char* path, UsbLinkState* s) {
	memset(s, 0, sizeof(*s));
	FILE* f = fopen(path, "r");
	if (!f)
		return -1;
	char line[128];
	while (fgets(line, sizeof(line), f)) {
		const char *key, *val;
		if (!settings_kv_split(line, &key, &val))
			continue;
		if (strcmp(key, "USBLINK_LINK") == 0)
			snprintf(s->link, sizeof(s->link), "%s", val);
		else if (strcmp(key, "USBLINK_SIDE") == 0)
			snprintf(s->side, sizeof(s->side), "%s", val);
		else if (strcmp(key, "USBLINK_LOCAL_IP") == 0)
			snprintf(s->local_ip, sizeof(s->local_ip), "%s", val);
		else if (strcmp(key, "USBLINK_PEER_IP") == 0)
			snprintf(s->peer_ip, sizeof(s->peer_ip), "%s", val);
		else if (strcmp(key, "USBLINK_ERROR") == 0)
			snprintf(s->error, sizeof(s->error), "%s", val);
	}
	fclose(f);
	return s->link[0] ? 0 : -1;
}

const char* usblink_state_error_message(const UsbLinkState* s) {
	return !strcmp(s->error, "version") ? "Both devices need the same\nNXRedux version."
										: "USB link unavailable\non this device.";
}

int usblink_ctl_start(void) {
	return system("usblink.elf start >/dev/null 2>&1");
}

void usblink_ctl_stop(void) {
	system("usblink.elf stop >/dev/null 2>&1");
}
