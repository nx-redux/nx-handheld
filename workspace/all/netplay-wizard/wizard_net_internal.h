/*
 * Wizard rendezvous — UDP discovery, TCP control channel, handshake.
 *
 * One TCP control connection on WIZ_TCP_PORT carries newline-terminated ASCII
 * lines; the host advertises itself on WIZ_UDP_PORT so the WiFi-mode client can
 * list it. The exchange, in order:
 *
 *     client -> host:  HELLO 3 <game> client [any] [caps=<token>]
 *     host -> client:  HELLO 3 <game> host <n> [caps=<token>]  (or REJECT <reason>, then close)
 *     client -> host:  JOIN                     (or close, when its player goes back)
 *     host -> client:  SYNC-READY <n>           (only when the host serves saves)
 *     host -> client:  FILE <name>              (n times, bare filenames)
 *     client -> host:  SYNC-DONE | SYNC-FAIL
 *     host -> client:  START <players>
 *     client -> host:  START
 *
 * A space separates the fields, so a game title — and a save filename, same
 * reason — travels with each space replaced by \x1f; see the wire protocol
 * helpers. Every line stays parseable with one sscanf.
 *
 * The client's trailing "any" says its player has seen the host's title and
 * chosen to join a differently-named game anyway (FireRed joining LeafGreen);
 * the host then skips its title gate. A host predating the token still reads
 * the line (its fifth field simply fails to parse) and rejects as before.
 *
 * The trailing "caps=<token>" carries the launcher's --caps (wiz_caps.h), so
 * each side learns the other's (e.g. Dreamcast's BIOS fingerprint). Wizards
 * that predate it ignore it, since every HELLO parse reads a fixed field count.
 * When both tokens name an emulator core ("core=<exe>,tag=<pak>", from
 * netplay-prelaunch.sh) and the cores differ, the host answers
 * REJECT core-<core>.<tag> (wiz_caps.h) — the two would never sync — or,
 * when both sent a Wi-Fi link mode that can't carry the pair,
 * REJECT link-<core>.<host wl>.<joiner wl>.
 * A Mega Drive / Sega CD / 32X token also carries "pad=<auto|3|6>", the side's
 * Controller Type: the host echoes its own only to a joiner that sent one, and
 * minarch then plays the host's on both ports (WizCaps_sessionPad).
 *
 * On a same-screen console the token also carries "rc=" and "bc=", short check
 * values of the game file and the BIOS (wiz_game_check.h). When both sides sent
 * one and they differ, the joiner asks its player whether to continue before it
 * answers JOIN; the host shows that it waits.
 *
 * Both HELLOs must carry the same version (WIZ_PROTO_VERSION); any other is
 * refused with REJECT version. The discovery packet's version is not compared.
 *
 * A rejected or dropped client never ends the host's wait: the host closes that
 * connection and returns to its waiting screen. The client is the side that
 * gives up — back to its host list on WiFi, out of the wizard on hotspot.
 */

// Shared by the wizard_net_*.c files only.
#ifndef WIZARD_NET_INTERNAL_H
#define WIZARD_NET_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "network_common.h"
#include "wiz_proto.h"

#define WIZ_NET_SYNC_MAX_FILES 32

// Per-line ceiling on the control channel, as SO_RCVTIMEO and as the wall
// clock the wait loops enforce.
#define WIZ_NET_RECV_TIMEOUT_MS 5000

// Discovery link_mode. Separates this wizard's broadcasts from any other user
// of NET_sendDiscoveryBroadcast that might share the port.
#define WIZ_NET_LINK_MODE "wizard"

// wizard_net_io.c
extern const NET_TCPConfig WIZ_NET_TCP_CONFIG;

void wiz_net_error(const char* message);
void wiz_net_notice(const char* message);
int wiz_send_line(int fd, const char* fmt, ...);
int wiz_wait_line(WizLineReader* r, char* out, size_t out_size,
				  uint32_t timeout_ms, bool cancelable, const char* status);
int wiz_wait_ms(uint32_t ms, bool cancelable, const char* status);
int wiz_connect(const char* ip, uint16_t port, uint32_t timeout_ms,
				const char* status, int* out_fd);

#endif
