#!/usr/bin/env bash
# Host test for Device Sync's client side (workspace/all/sync/sync_client.c,
# sync_maps.c, sync_backup.c, sync_collections.c) against a real rsync daemon.
#
# In a container, a small harness built from those files runs a whole sync as
# the sync thread does: this device's card is /mnt/SDCARD, the other device's is
# /peer behind a daemon whose config is written by sync_engine.c's own
# write_rsync_config. Checks the alias map merge and the copies of replaced
# saves on both sides.
# Needs docker, and the network (apk add).
set -euo pipefail
cd "$(dirname "$0")/../.."

TMP="$(mktemp -d)"
trap 'rm -rf "${TMP:?}"' EXIT

sed -n '/^static int write_rsync_config(void) {/,/^}/p' workspace/all/sync/sync_engine.c > "$TMP/config.inc"
[ -s "$TMP/config.inc" ] || { echo "FAIL: write_rsync_config not found in sync_engine.c"; exit 1; }

cat > "$TMP/harness.c" <<'EOF'
// harness config        writes the daemon's config to RSYNC_CONF_PATH
// harness sync <0|1>    one sync as the client, ROMs off or on
// harness maps          the alias map merge alone
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "defines.h"
#include "utils.h"
#include "sync_rsyncd.h"
#include "sync_internal.h"

#define RSYNC_CONF_PATH "/tmp/rsyncd.conf"
#define RSYNC_PID_PATH "/tmp/rsyncd.pid"

char peer_ip[64] = "127.0.0.1";
volatile bool peer_filters = true;
volatile bool sync_cancel = false;

void log_add(const char* line) {
	printf("%s\n", line);
	fflush(stdout);
}

const char* sync_rsyncd_bin(void) {
	return "/usr/bin/rsync";
}

#include "config.inc"

int main(int argc, char** argv) {
	if (argc == 2 && !strcmp(argv[1], "config"))
		return write_rsync_config() == 0 ? 0 : 1;
	if (argc == 2 && !strcmp(argv[1], "maps")) {
		int changed, scanned;
		return sync_maps(&changed, &scanned) == 0 ? 0 : 1;
	}
	if (argc != 3)
		return 2;
	int failed = 0;
	sync_backup_begin();
	for (int phase = 1; phase <= sync_phase_count(atoi(argv[2])) && !failed; phase++) {
		int transferred, scanned;
		bool skipped;
		printf("phase %d\n", phase);
		failed = sync_client_phase(phase, &transferred, &scanned, &skipped);
		if (skipped)
			return 3; // the daemon has every module
		if (!failed)
			printf("phase %d: %d changed\n", phase, transferred);
	}
	printf("kept %d\n", sync_backup_end());
	return failed ? 1 : 0;
}
EOF

cat > "$TMP/run.sh" <<'EOF'
#!/bin/sh
set -eu
apk add -q rsync gcc musl-dev linux-headers > /dev/null 2>&1
S=/ws/all/sync
C=/ws/all/common
build() { # output, backup limit
	gcc -std=gnu99 -Wall -Wextra -Werror -DPLATFORM='"tg5040"' "-DSYNC_BACKUP_MAX_BYTES=$2" \
		-I/t -I$S -I$C -I/ws/tg5040/platform -c /t/harness.c \
		$S/sync_client.c $S/sync_maps.c $S/sync_backup.c $S/sync_proto.c
	# -w: collections cuts long names in its log lines on purpose
	gcc -std=gnu99 -w -DPLATFORM='"tg5040"' -I$S -I$C -I/ws/tg5040/platform -c $S/sync_collections.c $C/utils.c $C/file_ops.c
	gcc -o "$1" ./*.o
}
mkdir /build
cd /build
build /harness '(1024LL * 1024)'
build /harness-small 25
cd /

A=/mnt/SDCARD
B=/peer
KEPT=$A/.userdata/tg5040/sync-backup

/harness config
sed -i "s#/mnt/SDCARD#$B#" /tmp/rsyncd.conf
mkdir -p $A $B
rsync --daemon --config=/tmp/rsyncd.conf
sleep 1

CASE=""
fail() {
	echo "FAIL: $CASE: $*"
	cat /tmp/log 2>/dev/null
	exit 1
}
start() { # case name: both cards empty again
	CASE="$1"
	rm -rf /mnt/SDCARD /peer
	for card in $A $B; do
		mkdir -p $card/Saves $card/.userdata/shared $card/Bios $card/Collections $card/Roms
	done
}
put() { # file, content, time ("" = now)
	mkdir -p "$(dirname "$1")"
	printf "$2" > "$1"
	[ -z "${3:-}" ] || touch -d "$3" "$1"
}
is() { # file, content
	[ -f "$1" ] || fail "$1 is missing"
	printf "$2" > /tmp/want
	cmp -s "$1" /tmp/want || fail "$1 holds '$(cat "$1")', want '$(cat /tmp/want)'"
}
gone() { [ ! -e "$1" ] || fail "$1 exists"; }
sync_ok() { /harness sync 1 > /tmp/log 2>&1 || fail "the sync failed"; }
# A copy the one session kept: its path under the session folder.
kept_file() { # path under the session, content
	[ "$(ls $KEPT | wc -l)" = 1 ] || fail "want one session, have: $(ls $KEPT)"
	is "$KEPT/$(ls $KEPT)/$1" "$2"
}
kept_count() { # copies in all sessions
	n=$(find $KEPT -type f -print0 2>/dev/null | tr -cd '\0' | wc -c)
	[ "$n" -eq "$1" ] || fail "$n copies kept, want $1"
}

# ---- alias maps

OLD=2026-12-10
NEW=2026-12-20
GBA="Roms/Game Boy Advance (GBA)"
PORTS="Roms/Ports (PORTS)"

start "each side's names go to both"
put "$A/$GBA/map.txt" 'a.gba\tAlpha\n' $OLD
put "$B/$GBA/map.txt" 'b.gba\tBeta\n' $NEW
sync_ok
is "$A/$GBA/map.txt" 'b.gba\tBeta\na.gba\tAlpha\n'
is "$B/$GBA/map.txt" 'b.gba\tBeta\na.gba\tAlpha\n'
touch -d $OLD "$A/$GBA/map.txt" "$B/$GBA/map.txt"
sync_ok
[ "$(date -r "$A/$GBA/map.txt" +%F)$(date -r "$B/$GBA/map.txt" +%F)" = $OLD$OLD ] ||
	fail "maps that agree were written again"
grep -q "merged" /tmp/log && fail "a second sync merged again"

start "a clash goes to the newer file (here)"
put "$A/$GBA/map.txt" 'x.gba\tMine\n' $NEW
put "$B/$GBA/map.txt" 'x.gba\tTheirs\nb.gba\tBeta\n' $OLD
sync_ok
is "$A/$GBA/map.txt" 'x.gba\tMine\nb.gba\tBeta\n'
is "$B/$GBA/map.txt" 'x.gba\tMine\nb.gba\tBeta\n'

start "a clash goes to the newer file (there)"
put "$A/$GBA/map.txt" 'x.gba\tMine\na.gba\tAlpha\n' $OLD
put "$B/$GBA/map.txt" 'x.gba\tTheirs\n' $NEW
sync_ok
is "$A/$GBA/map.txt" 'x.gba\tTheirs\na.gba\tAlpha\n'
is "$B/$GBA/map.txt" 'x.gba\tTheirs\na.gba\tAlpha\n'

start "MAP.TXT pairs with map.txt"
put "$A/$GBA/MAP.TXT" 'a.gba\tAlpha\n' $NEW
put "$B/$GBA/map.txt" 'b.gba\tBeta\n' $OLD
sync_ok
is "$A/$GBA/MAP.TXT" 'a.gba\tAlpha\nb.gba\tBeta\n'
is "$B/$GBA/map.txt" 'a.gba\tAlpha\nb.gba\tBeta\n'
gone "$A/$GBA/map.txt"
gone "$B/$GBA/MAP.TXT"

start "subfolders, Roms/map.txt and a map on one side only"
put "$A/$GBA/Hacks [x] it's/map.txt" 'h.gba\tHack\n' $NEW
put "$A/$GBA/Hacks [x] it's/h.gba" game $OLD
put "$B/$GBA/Hacks [x] it's/map.txt" 'i.gba\tImp\n' $OLD
put "$A/Roms/map.txt" 'Game Boy Advance (GBA)\tGBA\n' $OLD
put "$B/$GBA/Only/map.txt" 'o.gba\tOnly\n' $OLD
put "$B/$GBA/Only/o.gba" game $OLD
put "$A/$GBA/Mine [y]/map.txt" 'm.gba\tMine\n' $OLD
put "$A/$GBA/Mine [y]/m.gba" game $OLD
sync_ok
is "$A/$GBA/Hacks [x] it's/map.txt" 'h.gba\tHack\ni.gba\tImp\n'
is "$B/$GBA/Hacks [x] it's/map.txt" 'h.gba\tHack\ni.gba\tImp\n'
is "$B/Roms/map.txt" 'Game Boy Advance (GBA)\tGBA\n'
is "$A/$GBA/Only/map.txt" 'o.gba\tOnly\n'
is "$B/$GBA/Mine [y]/map.txt" 'm.gba\tMine\n'

start "of Ports only the top map merges"
put "$A/$PORTS/map.txt" 'a.sh\tAlpha\n' $NEW
put "$B/$PORTS/map.txt" 'b.sh\tBeta\n' $OLD
put "$A/$PORTS/game/map.txt" 'level one\n' $NEW
put "$B/$PORTS/game/map.txt" 'level two\n' $OLD
put "$B/$PORTS/game/data/map.txt" 'deep\n' $OLD
sync_ok
is "$A/$PORTS/map.txt" 'a.sh\tAlpha\nb.sh\tBeta\n'
is "$B/$PORTS/map.txt" 'a.sh\tAlpha\nb.sh\tBeta\n'
is "$B/$PORTS/game/map.txt" 'level one\n'
is "$A/$PORTS/game/map.txt" 'level one\n'
is "$A/$PORTS/game/data/map.txt" 'deep\n'

# The folder game "Set" sits in the console's other emulator folder over there,
# so it isn't sent; its map must not make the folder. The same the other way.
# "Set" with a [ in its name, beside a folder the daemon would take it for as a
# pattern.
start "a map creates no folder"
for set in Set "S[e]t"; do
	put "$A/Roms/Game Boy Advance (GBA)/$set/map.txt" 'd.gba\tDisc\n' $NEW
	put "$A/Roms/Game Boy Advance (GBA)/$set/d.gba" game $OLD
	put "$B/Roms/Game Boy Advance (MGBA)/$set/d.gba" game $OLD
	put "$B/Roms/Game Boy Advance (MGBA)/$set/map.txt" 'e.gba\tE\n' $NEW
done
mkdir -p "$B/$GBA/Set" "$A/Roms/Game Boy Advance (MGBA)/Set"
sync_ok
grep -q "1 games already in another emulator folder" /tmp/log || fail "the games weren't left out"
gone "$B/$GBA/S[e]t"
gone "$A/Roms/Game Boy Advance (MGBA)/S[e]t"

# On a card that ignores the case of every letter, POKÉMON and Pokémon are one
# folder. Here a link stands in for that: the peer's folder opens under both
# names, and the pull brings its map under its own name only. The merge runs
# alone, the ROM push would put a real folder in the link's place.
start "a map isn't pushed over one the pull didn't pair"
put "$A/$GBA/POKÉMON/map.txt" 'a.gba\tAlpha\n' $NEW
put "$B/$GBA/Pokémon/map.txt" 'b.gba\tBeta\n' $OLD
ln -s Pokémon "$B/$GBA/POKÉMON"
/harness maps > /tmp/log 2>&1 || fail "the merge failed"
grep -q "POKÉMON/map.txt: skipped (another one is there)" /tmp/log || fail "no log line for the skipped map"
is "$B/$GBA/POKÉMON/map.txt" 'b.gba\tBeta\n'
is "$B/$GBA/Pokémon/map.txt" 'b.gba\tBeta\n'
is "$A/$GBA/POKÉMON/map.txt" 'a.gba\tAlpha\n'

# ---- copies of replaced saves

start "a save replaced here is kept"
put "$A/Saves/GBA/g.srm" new 1980-02-01
put "$B/Saves/GBA/g.srm" old 2026-12-20
sync_ok
is "$A/Saves/GBA/g.srm" old
is "$B/Saves/GBA/g.srm" old
kept_count 1
kept_file saves/GBA/g.srm new
grep -A1 "1 replaced file kept in" /tmp/log | grep -q "sync-backup/0001_" || fail "no log line for the copy"
sync_ok
kept_count 1

start "a save replaced there is kept"
put "$A/Saves/GBA/g.srm" old 2026-12-20
put "$B/Saves/GBA/g.srm" new 1980-02-01
sync_ok
is "$A/Saves/GBA/g.srm" old
is "$B/Saves/GBA/g.srm" old
kept_count 1
kept_file saves/GBA/g.srm new
[ "$(date -r "$KEPT/$(ls $KEPT)/saves/GBA/g.srm" +%F)" = 1980-02-01 ] || fail "the copy lost its time"

start "states both ways"
put "$A/.userdata/shared/GBA-gpsp/a.st0" old $OLD
put "$B/.userdata/shared/GBA-gpsp/a.st0" new $NEW
put "$A/.userdata/shared/GBA-gpsp/b.st0" new $NEW
put "$B/.userdata/shared/GBA-gpsp/b.st0" old $OLD
put "$A/.userdata/shared/minuisettings.txt" mine $NEW
put "$B/.userdata/shared/minuisettings.txt" theirs $OLD
sync_ok
kept_count 2
kept_file shared/GBA-gpsp/a.st0 old
kept_file shared/GBA-gpsp/b.st0 old
is "$B/.userdata/shared/minuisettings.txt" theirs

start "nothing replaced, nothing kept"
put "$A/Saves/GBA/a.srm" a
put "$B/Saves/GBA/b.srm" b
sync_ok
is "$A/Saves/GBA/b.srm" b
is "$B/Saves/GBA/a.srm" a
[ -z "$(ls $KEPT 2>/dev/null)" ] || fail "a session folder was left"

start "names a shell or rsync reads as more than a name"
NL="two
lines.srm"
for name in "it's \$HOME [1]*?.srm" "$NL" "# note.srm" "; note.srm" "-rf.srm" 'back\#012slash.srm' "Pokémon.srm"; do
	put "$A/Saves/$name" old 2026-12-20
	put "$B/Saves/$name" new 1980-02-01
	put "$A/Saves/GBA/$name" new 1980-02-01
	put "$B/Saves/GBA/$name" old 2026-12-20
done
sync_ok
kept_count 14
for name in "it's \$HOME [1]*?.srm" "$NL" "# note.srm" "; note.srm" "-rf.srm" 'back\#012slash.srm' "Pokémon.srm"; do
	is "$B/Saves/$name" old
	is "$A/Saves/GBA/$name" old
	kept_file "saves/$name" new
	kept_file "saves/GBA/$name" new
done

start "no copy, no replacement"
put "$A/Saves/GBA/g.srm" old 2026-12-20
put "$B/Saves/GBA/g.srm" new 1980-02-01
put "$A/Saves/GBA/h.srm" new 1980-02-01
put "$B/Saves/GBA/h.srm" old 2026-12-20
put "$KEPT" "a file where the backup folder goes"
/harness sync 1 > /tmp/log 2>&1 && fail "the sync went on without its copies"
grep -q "ERROR: Couldn't back up" /tmp/log || fail "no error line"
is "$B/Saves/GBA/g.srm" new
is "$A/Saves/GBA/h.srm" new
# With nothing for the push to replace, the pull must not replace either.
rm "$A/Saves/GBA/g.srm"
/harness sync 1 > /tmp/log 2>&1 && fail "the pull went on without its copies"
is "$A/Saves/GBA/h.srm" new

# /small holds one of the two copies. The states' copy of the push before stays:
# that push did replace the file.
start "a fetch that fails leaves no copies"
mkdir -p "$(dirname "$KEPT")"
ln -s /small "$KEPT"
head -c 60000 /dev/zero | tr '\0' a > /tmp/big-a
head -c 60000 /dev/zero | tr '\0' b > /tmp/big-b
mkdir -p "$B/Saves/GBA"
cp /tmp/big-a "$B/Saves/GBA/a.srm"
cp /tmp/big-b "$B/Saves/GBA/b.srm"
touch -d 1980-02-01 "$B/Saves/GBA/a.srm" "$B/Saves/GBA/b.srm"
put "$A/Saves/GBA/a.srm" mine $NEW
put "$A/Saves/GBA/b.srm" mine $NEW
/harness sync 0 > /tmp/log 2>&1 && fail "the sync went on without its copies"
grep -q "ERROR: SD card is full" /tmp/log || fail "no line for the full card"
grep -q "kept in" /tmp/log && fail "a log line for copies that are gone"
[ -z "$(ls -A /small)" ] || fail "left on the full card: $(find /small)"
cmp "$B/Saves/GBA/a.srm" /tmp/big-a || fail "the peer's a.srm was replaced"
cmp "$B/Saves/GBA/b.srm" /tmp/big-b || fail "the peer's b.srm was replaced"
put "$A/.userdata/shared/GBA-gpsp/a.st0" new $NEW
put "$B/.userdata/shared/GBA-gpsp/a.st0" old $OLD
/harness sync 0 > /tmp/log 2>&1 && fail "the sync went on without its copies"
is "$B/.userdata/shared/GBA-gpsp/a.st0" new
[ "$(find /small -type f | wc -l)" = 1 ] || fail "want the state's copy only: $(find /small -type f)"
kept_file shared/GBA-gpsp/a.st0 old
rm "$KEPT"
rm -rf /small/*

# Three sessions of 10 bytes under a limit of 25: the first goes when the sync
# begins, the others when it ends. The new one stays, over the limit by itself.
start "the oldest sessions go"
for n in 1 2 3; do
	put "$KEPT/000${n}_2026-12-2${n}_1200/saves/a.srm" 1234567890
done
put "$KEPT/my own/a.srm" 'a long file of the user, over the limit'
put "$A/Saves/g.srm" 'a new save of more than 25 bytes' 1980-02-01
put "$B/Saves/g.srm" old 2026-12-20
/harness-small sync 0 > /tmp/log 2>&1 || fail "the sync failed"
gone "$KEPT/0001_2026-12-21_1200"
gone "$KEPT/0002_2026-12-22_1200"
gone "$KEPT/0003_2026-12-23_1200"
is "$(ls -d $KEPT/0004_*)/saves/g.srm" 'a new save of more than 25 bytes'
[ -f "$KEPT/my own/a.srm" ] || fail "a folder that is no session was deleted"

[ -z "$(ls /tmp | grep '^sync-')" ] || fail "left in /tmp: $(ls /tmp)"
echo "PASS: Device Sync's client against a real daemon ($(rsync --version | head -n 1))"
EOF

docker run --rm --tmpfs /small:size=100k -v "$PWD/workspace:/ws:ro" -v "$TMP:/t:ro" alpine:3.22 sh /t/run.sh
