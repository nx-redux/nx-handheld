#!/bin/sh
# The wizard's host and joiner as two processes talking over 127.0.0.1 (wiz_peer.c).
#
#   test_wiz_net.sh                 this tree with itself
#   test_wiz_net.sh <all dir>       also with the wizard of another checkout's
#                                   workspace/all, in both roles, as an update
#                                   that only one of two devices has
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
export WIZ_PEER_SAVES="$W/saves"
mkdir "$W/saves"
echo save > "$W/saves/nxsave.srm"

build() { # $1 = a workspace/all, $2 = output
	N="$1/netplay-wizard"
	cc -std=gnu99 -Wall -Wno-unused-result -D_GNU_SOURCE -g ${WIZ_NET_CFLAGS--fsanitize=address} \
		-I"$D/tests/stubs" -I"$N" -I"$1/netplay" -I"$1/cores/gba_wifi_link" \
		"$D/tests/wiz_peer.c" "$N/wizard_net_host.c" "$N/wizard_net_client.c" "$N/wizard_net_io.c" \
		"$N/wiz_proto.c" "$N/wiz_caps.c" "$N/wiz_modes.c" "$1/cores/gba_wifi_link/gwl_mode.c" \
		"$1/netplay/network_common.c" -o "$2"
}
fail() {
	echo "FAIL: $1"
	echo "--- host"; cat "$W/host"
	echo "--- joiner"; cat "$W/joiner"
	exit 1
}
has() { grep -qF -- "$2" "$W/$1" || fail "$CASE: $1 did not show '$2'"; }
hasnot() { ! grep -qF -- "$2" "$W/$1" || fail "$CASE: $1 showed '$2'"; }
# $1 = host binary, $2 = joiner binary, $3/$4 = their caps, $5 = joiner's extra arguments
pair() {
	"$1" host "Sonic (USA)" "$3" --serve > "$W/host" 2>&1 &
	HOST_PID=$!
	# shellcheck disable=SC2086
	"$2" client "Sonic (Europe)" "$4" --serve ${5:-} > "$W/joiner" 2>&1
}
finish() { wait "$HOST_PID"; }

build "$D/.." "$W/new"
A="core=picodrive,tag=MD,pad=3,rc=1111"
B="core=picodrive,tag=MD,pad=3,rc=2222"

CASE="same game"
pair "$W/new" "$W/new" "$A" "$A"; finish
has host "result: 0 players=2 peer=127.0.0.1 caps=$A"
has joiner "result: 0 players=2 peer=127.0.0.1 caps=$A"
has joiner "fetched: nxsave.srm"
hasnot joiner "question:"

CASE="two versions, the joiner continues"
pair "$W/new" "$W/new" "$A" "$B"; finish
has joiner "question: Your game versions are different, the match may not stay in sync"
has host "The game versions are different."
has host "result: 0 "
has joiner "result: 0 "

CASE="two BIOS files"
pair "$W/new" "$W/new" "$A,bc=aabbcc" "$A,bc=aabbcd"; finish
has joiner "question: Your BIOS files are different, the match may not stay in sync"
has host "result: 0 "

CASE="a joiner that sends no value"
pair "$W/new" "$W/new" "$A" "core=picodrive,tag=MD,pad=3"; finish
hasnot joiner "question:"
has joiner "result: 0 "

CASE="two versions, the joiner goes back"
WIZ_PEER_LIMIT=6 pair "$W/new" "$W/new" "$A" "$B" --back; finish
has joiner "result: -2 "
hasnot joiner "fetched:"
has host "result: -2 players=0" # still waiting until its time is up
hasnot host "serving:"

CASE="the joiner drops at the start, the next one gets in"
"$W/new" host Sonic "$A" > "$W/host" 2>&1 &
HOST_PID=$!
"$W/new" raw "HELLO 3 Sonic client caps=$A" - JOIN - bye > "$W/joiner" 2>&1
has joiner "host: START 2"
"$W/new" client Sonic "$A" > "$W/joiner" 2>&1
finish
has host "The other player left."
has host "result: 0 players=2 peer=127.0.0.1 caps=$A"
has joiner "result: 0 "

CASE="the host sends nothing before JOIN"
WIZ_PEER_LIMIT=4 "$W/new" host Sonic "$A" --serve > "$W/host" 2>&1 &
HOST_PID=$!
"$W/new" raw "HELLO 3 Sonic client caps=$A" - - > "$W/joiner" 2>&1
finish
has joiner "host: (closed)"
hasnot joiner "host: SYNC-READY"

CASE="a version 2 joiner"
"$W/new" host Sonic "$A" > "$W/host" 2>&1 &
HOST_PID=$!
"$W/new" raw "HELLO 2 Sonic client caps=$A" - - > "$W/joiner" 2>&1
has joiner "host: REJECT version"
"$W/new" client Sonic "$A" > "$W/joiner" 2>&1
finish
has host "status: The two devices have different netplay versions.  Update NX Redux on both devices."
has host "result: 0 " # and the updated one still gets in

if [ -n "${1:-}" ]; then
	build "$(cd "$1" && pwd)" "$W/old"
	CASE="new host, old joiner"
	WIZ_PEER_LIMIT=8 pair "$W/new" "$W/old" "$A" "core=picodrive,tag=MD,pad=3"; finish
	has host "Update NX Redux on both devices."
	has joiner "different netplay version"
	hasnot joiner "fetched:"
	hasnot joiner "result: 0"
	CASE="old host, new joiner"
	WIZ_PEER_LIMIT=8 pair "$W/old" "$W/new" "core=picodrive,tag=MD,pad=3" "$A"; finish
	has joiner "Update NX Redux on both devices."
	hasnot host "result: 0"
	hasnot joiner "result: 0"
fi
echo "test_wiz_net: OK${1:+ (also with $1)}"
