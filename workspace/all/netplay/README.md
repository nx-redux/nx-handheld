# Minarch netplay (link engines + pre-launch wizard flow)

All netplay setup happens in the pre-launch wizard
(`netplay.elf`, see `workspace/all/netplay-wizard/`): Y / "Launch with
Netplay" in the game list, pair, then the emulator boots with the session
already connected. There is no in-game netplay UI — quitting the game ends
the session. `netplay_boot.c` turns the wizard's env handoff
(`NETPLAY_ROLE`/`NETPLAY_PEER_IP`/`NETPLAY_MODE`, exported by
`netplay-prelaunch.sh`) into an engine session before the first frame.

Minarch selects one of three link backends per core (`checkCoreLinkSupport`);
DC is a separate path: the netplay runs inside the core, and the
pre-launch wizard is used for rendezvous only (`core_netplay.c`,
`NX_CORE_NETPLAY=1`; minarch runs no link engine of its own for it):

| Backend | Cores | TCP port |
|---|---|---|
| Netplay (frame-sync lockstep) | fbneo, fceumm, snes9x, mednafen_supafaust, picodrive, genesis_plus_gx, pcsx_rearmed, swanstation, mupen64plus_next | 55435 |
| GBA Link (gpSP RFU/serial, mGBA real link cable over USB Cable, or a Wi-Fi link mode for the games that have one; libretro netpacket) | gpsp, mgba | 55437 |
| GB Link (gambatte serial) | gambatte | 56400 |
| DC core netplay (flycast GGPO rollback) | flycast (`DC.pak`, `nx_dc_netplay.sh`) | — |

DC's wizard just brokers role + peer IP and the session goes to the core in
`NX_GGPO_*`: the host serves its memory cards / settings, the client plays on
copies in `/tmp`.

Every option of a lockstep core that changes what the game can read (timing, region,
registers, memory, the pad) is forced to one value for the session, the same on both
sides and on NX Redux Mobile (`NetplayRules_forcedOption`, `netplay_core_rules.c`):
`Config_forceNetplayOptions` (`ma_config_netplay.c`) sets and locks them, and the user's
own values stay in the saved config. Options for the picture and the sound only stay the
player's. A new core option that a game can notice belongs in that list, and in the
phone's. PlayStation games get the DualShock on both ports, cheats stay off, and the
joiner's achievement tracking restarts once it has the host's state.

**Session start.** The host sends its state (header, bytes), the joiner answers when it
has all of it, the host says READY and the joiner loads it. The joiner waits for the
header without blocking, so MENU and Power work; the host's keepalives (its menu is
open) keep it waiting, 10 s of silence ends it. FBNeo is asked for its netplay state
layout around these calls only (`ma_netplay.c`): it carries the EEPROM, leaves out high
scores and the clock, and has the size the phone's has.

**Session end.** `Netplay_takeEnd` gives the reason once and `ma_netplay.c` shows it; the
game plays on alone. Sleep leaves the session at once.

**Link cable sessions** (GBA Link, GB Link) are two games on their own saves, so the
periodic save write runs in them, and sleep closes the link and leaves an ordinary game.
The GBA link pauses the other side while a menu is open, also for a joiner that connects
meanwhile. The Game Boy wire has no such message. `gambatte_gb_link_*` options belong to
the session: minarch neither reads them from a cfg nor saves them, and `gblink.c` sets
mode, port and address in one batch, on the host too (the core lets only that address in).

N64 (mupen64plus_next) runs on the lockstep engine, two players, with three
differences from the other lockstep cores:
- **Presync:** the core refuses `retro_unserialize` until it has run, so both
  sides run 30 frames on their own before the connect-time state sync
  (`Netplay_setPresyncFrames`, set in `netplay_boot.c`).
- **Forced options:** every option that changes the emulation is forced to one
  value, the same set NX Redux Mobile forces. GLideN64's Copy Color/Depth To
  RDRAM are Off (each device would write a different image where the game reads
  it) and its threaded renderer is off (timing-dependent). Rice ↔ GLideN64
  stays in sync; only the framebuffer region of RDRAM differs.
- **Display:** with the copies off, GLideN64 doesn't draw Mario Kart 64's 2P
  split-screen HUD; Rice does.

## Gotchas

### GBA Link heartbeats — why clients echo them

The game generates NO wireless (RFU) traffic until its wireless features are
actually engaged (e.g. Pokémon FireRed only talks to the adapter once you
reach the Union Room attendant). With boot-time pairing, that idle stretch
routinely exceeds `GBALINK_CONNECTION_TIMEOUT_MS` (60 s). The host sends
`CMD_HEARTBEAT` every 500 ms, which keeps the CLIENT alive; the client echoes
each one (`gbalink_rfu_joybus.c`, `CMD_HEARTBEAT` branch) — one echo per 500 ms, no
amplification. Without the echo nothing flows client→host, and the HOST's
receive timeout drops the link (back to LISTEN, no UI) before the players
ever meet in-game. Timeout disconnects are logged.

### Cloned saves break Pokémon wireless discovery

Two devices running byte-identical saves present identical Trainer ID/SID —
the games will NEVER see each other in the Union Room even over a perfectly
healthy link (discovery dedupes / a trainer cannot pair with itself). The
transport looks fine (TCP ESTABLISHED, heartbeats flowing) while the game
shows an empty room. Use distinct saves on the two devices.

### Cold-boot for netplay; don't resume states

A save state snapshots the emulated link hardware's state from a moment when
no session existed; resuming it into a fresh session is a desync source
(same gotcha class as the DC switcher-resume note). The auto-resume state
also silently overrides a swapped `.srm` — if you replace a save file to get
a distinct trainer, remove/rename the matching `.state.auto` too or the old
trainer comes back.

### Sticks travel with the buttons

Each lockstep input packet carries the player's buttons and both sticks (left
X/Y, right X/Y; `InputPacket`), and the frame
buffer keeps them per player: host sticks on port 0, client sticks on port 1
(`netplay_port_analog`). The wizard's HELLO carries a version
(`WIZ_PROTO_VERSION`), so a peer on an incompatible build is refused at pairing,
with "update both devices" on screen, instead of desyncing or stalling mid-game.

### Different titles: the joiner's override

The wizard's only game gate compares ROM file names (the same name, or the same
once normalized: tags in ()/[] dropped, non-alphanumerics dropped, lowercased)
in the HELLO handshake.
Sister versions (FireRed/LeafGreen, Ruby/Sapphire) normalize differently, so
the joiner is prompted (`wiz_client_confirm_other_game`) and, on A, sends
`HELLO 3 <game> client any`; a host that sees `any` skips its name check. On
hotspot the joiner listens ~2.5 s for the host's discovery broadcast to learn
the title before connecting (`wiz_client_hotspot_peek`); silence falls back
to the plain gate. That peek only works because `NET_sendDiscoveryBroadcast`
sends to the interface's subnet-directed address (10.0.0.255): the hotspot
host has no default route (wlan0 is cycled for hostapd), so a limited
broadcast to 255.255.255.255 fails with ENETUNREACH and never leaves the
host. Lockstep sides also trade a check value of the game file and the BIOS
(`rc=`, `bc=`, `wiz_game_check.h`): the USA and Europe versions pass the name
gate, so when the values differ the joiner is asked whether to continue.
Nothing below the wizard re-checks names or CRCs: gbalink
only compares `gpsp_serial` strings, netplay.c/gblink.c compare nothing.

### gpsp_serial / link_mode

`gpsp_serial` (`auto|disabled|rfu|mul_poke|mul_aw1|...`) is resolved by the
core at ROM load; `auto` picks the right mode from the built-in game table
(FireRed → RFU). The wizard flow passes the HOST's setting in the handshake;
on mismatch the client adopts the host's mode in-band
(`GBALINK_CONNECT_NEEDS_RELOAD` → adopt for the session + core reload +
reconnect, `netplay_boot.c`). The adopted mode is never saved: the joiner's
cfg keeps its own mode (`Config_setSessionOption`), so its next launch is back
on it, and the option is hidden from its menu for the session. The string
values are compared verbatim — "auto" on a FireRed host and "rfu" on the client
is a mismatch even though they resolve to the same hardware.

## USB cable link

The wizard's first connection mode, **USB Cable** (`NETPLAY_MODE=usb`), runs
the same session over a plain USB-C ↔ USB-C data cable: one device's
**second (top) port** to the other device's **main (bottom) port**, either
way round. The top port is a host-only controller (`ehci1`/`ohci1`); the
bottom port is the OTG/gadget port adb also uses. Which end is USB host has
nothing to do with which end is netplay host — the role menu decides that.
2 players only (one cable; the host clamps `max_players` to 2).

Typical link latency: ~1 ms RTT, p99 ≈ 1.5 ms, max ≈ 2.6 ms, 0 loss
(vs Wi-Fi to a router: p99 73 ms, max 189 ms, 4 % loss). Frame-sync netplay and
the wizard's rsync save sync run over it unchanged.

```
 wizard (netplay.elf)                 game (minarch / N64 / DC)
   │ start/stop + state file             │  plain TCP/UDP to peer IP
   ▼                                     ▼
 usblink.elf daemon  ──── TUN nxlink0 (10.99.0.1 ↔ 10.99.0.2, point-to-point)
   ├─ gadget side: FunctionFS ffs.net on main port (bulk OUT/IN)
   └─ host side:   usbfs on second port, claims the peer's ffs.net interface
```

`usblink.elf` (`workspace/all/usblink/`, installed next to `netplay.elf`) runs
the same on both handhelds and does not know which end of the cable it is on:
it always exposes a vendor interface (class 0xff, subclass 0x4e, "nxlink") on
its gadget port and, at the same time, scans its host port for that interface
every 250 ms. The USB-host side sends `HELLO{ver}` (250 ms until linked, then
1 s keepalives); the gadget side answers `HELLO_ACK{ver}`. A version mismatch
is `USBLINK_ERROR=version` ("Both devices need the same NXRedux version.").
If the gadget cannot attach (stock gadget not bound to a UDC, configfs or
FunctionFS refusing), the daemon logs it and runs **host-only**: it publishes
`down`, scans its host port and links when the peer's gadget appears there.
3 s without a frame, or `ENODEV`/`ESHUTDOWN`/`EPROTO`/`ENOENT` on the host side
(a real cable pull reports `EPROTO`), drops the link
and the address; scanning continues, so a re-plug relinks (~1 s, same
addresses). Everything above the TUN is plain IP — nothing in minarch,
netplay or the link backends knows about USB.

- **Addressing**: USB-host side `10.99.0.1`, USB-gadget side `10.99.0.2`, /30,
  MTU 1500. Point-to-point means no subnet broadcast: in usb mode the host's
  discovery packets go unicast to the peer (`NET_sendDiscoveryTo`), and the
  client connects to `NETPLAY_PEER_IP` = `USBLINK_PEER_IP` (the hotspot
  "known host address" arm). `netplay_boot.c` needs nothing special.
- **CLI**: `start` (daemonize, return once the daemon publishes its first
  state — not once linked), `stop` (SIGTERM, ≤ 2 s, SIGKILL, then **repair**;
  always exit 0, safe when nothing is up), `status` (print the state file),
  `run` (foreground, ignores SIGHUP for adb debugging).
- **Files**: `/tmp/usblink.pid`, `/tmp/usblink.state` (shell-sourceable,
  atomic rename: `USBLINK_LINK=up|down|error`, `USBLINK_SIDE=host|device|`,
  `USBLINK_LOCAL_IP`, `USBLINK_PEER_IP`, `USBLINK_ERROR` = `version` (peer
  protocol mismatch, while running), `tun` or `thread` (startup failures; the
  daemon exits). A gadget failure is not an error value — see host-only above.
  A startup error makes `start` exit 1, which the wizard shows as "USB link
  could not start."; an error state read while waiting shows "USB link
  unavailable on this device." for every value but `version`),
  `/tmp/usblink.udc`
  (the UDC name saved before the rebind; proves our attach unbound it).
  Log: `$LOGS_PATH/usblink.txt`, else `/tmp/usblink.log`.
- **Teardown**: `wiz_teardown()` runs `usblink.elf stop`; `--cleanup` and the
  wizard's start-up heal also stop it whenever `/tmp/usblink.pid` exists (live
  or not — a SIGKILLed daemon's leftovers are exactly what `stop` repairs).

### The gadget-unlink invariant

`usblink` adds `functions/ffs.net` next to `ffs.adb` in configfs gadget `g1`
(UDC unbind → symlink into `configs/c.1` → rebind; adb survives, dropping for
1–3 s). **The function MUST be unlinked from `c.1` before the process's ep0
closes**: a linked FunctionFS function whose ep0 is gone makes the whole
gadget fail to bind → adb dead. The daemon detaches the gadget first on every
exit path (SIGTERM/SIGINT/SIGHUP, fatal error). SIGKILL can't be caught: the
kernel unbinds the gadget and adb stays down until `usblink.elf stop` (or the
next daemon start) runs `usblink_gadget_repair()` — unlink `ffs.net`, rebind
the saved UDC, unmount `/dev/usb-ffs/net`. A daemon killed mid-game freezes
the game, then the in-game menu shows (the normal netplay disconnect).

### The role-node trap

**Never read** `/sys/devices/platform/soc*/usbc0/usb_host` (tg5050:
`soc@3000000/10.usbc0/`), nor `usb_device`, `usb_null` or `usb_otg` in the same
directory. These are trigger nodes: a plain `cat` flips the port role —
`usb_host` puts the main port into host mode and kills adb at once. On the
Smart Pro S the host role **latched across reboots** (no adb, no charging
from a PC). Only `otg_role` is safe to read. Nothing in usblink touches the
role nodes; don't `grep -r` or tab-complete through that directory.

Recovery without a shell: mount the SD card on a computer and create
`.userdata/tg5050/auto.sh` containing

```sh
echo usb_device > /sys/devices/platform/soc@3000000/10.usbc0/otg_role
```

One boot clears the latch; delete `auto.sh` afterwards.

### tg5050 `tun.ko`

The tg5040 kernel (4.9.191) has TUN built in; the stock tg5050 kernel
(5.15.147) does not. We ship `SYSTEM/tg5050/lib/modules/tun.ko`, which the
daemon loads with `finit_module` when `/dev/net/tun` is missing (path:
`$SYSTEM_PATH/lib/modules/tun.ko`) and leaves loaded until the next boot.
A load failure is `USBLINK_ERROR=tun` (a startup error: "USB link could not
start."). The module is mainline `drivers/net/tun.c` from linux-5.15.147
(tarball sha256-checked) built as an external module against the device
config committed as `workspace/tg5050/other/kernel/config-5.15.147`; the
kernel has no MODVERSIONS or signing, so only the vermagic
(`5.15.147 SMP preempt mod_unload aarch64`) must match and the script checks
it. Build: `make build-prebuilt PLATFORM=tg5050 PREBUILT=tun-ko` (script
`workspace/all/prebuilts/tun-ko.sh`, part of `build-prebuilts` for tg5050).
GPL-2.0 notice: `licenses/linux-tun.txt`.

### Power

The host port supplies VBUS: the device on the **top-port** end powers and
charges the other device for the whole session. Accepted for v1 (no draw
limit).
