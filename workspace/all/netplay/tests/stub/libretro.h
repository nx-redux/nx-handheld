// Minimal stand-in for libretro-common's libretro.h, used by run_tests.sh only when minarch/libretro-common (cloned by
// minarch's build, not tracked) is absent. Just the netpacket interface, copied from libretro.h (MIT, libretro team).
#ifndef LIBRETRO_H__
#define LIBRETRO_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RETRO_NETPACKET_BROADCAST 0xFFFF

typedef void (*retro_netpacket_send_t)(int flags, const void* buf, size_t len, uint16_t client_id);
typedef void (*retro_netpacket_poll_receive_t)(void);
typedef void (*retro_netpacket_start_t)(uint16_t client_id, retro_netpacket_send_t send_fn, retro_netpacket_poll_receive_t poll_receive_fn);
typedef void (*retro_netpacket_receive_t)(const void* buf, size_t len, uint16_t client_id);
typedef void (*retro_netpacket_stop_t)(void);
typedef void (*retro_netpacket_poll_t)(void);
typedef bool (*retro_netpacket_connected_t)(uint16_t client_id);
typedef void (*retro_netpacket_disconnected_t)(uint16_t client_id);

struct retro_netpacket_callback {
	retro_netpacket_start_t start;
	retro_netpacket_receive_t receive;
	retro_netpacket_stop_t stop;
	retro_netpacket_poll_t poll;
	retro_netpacket_connected_t connected;
	retro_netpacket_disconnected_t disconnected;
	const char* protocol_version;
};

#endif
