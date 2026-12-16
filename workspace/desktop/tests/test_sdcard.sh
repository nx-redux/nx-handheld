#!/bin/bash
# make -C workspace/desktop test
# Prepare SD card (sdcard.sh) and Import from card (import-card.sh) on temp trees.
# Fonts: NXDESKTOP_SKIP_FONTS=1 keeps these runs off the network; one case uses a fake
# repo root (skeleton symlink + stub .cache/misans fonts) to check the font copy.
# Runs once per rsync found (/usr/bin/rsync is openrsync on macOS; Homebrew's is 3.x).
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
DESKTOP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$DESKTOP/../.." && pwd)
SDCARD="$DESKTOP/sdcard.sh"
IMPORT="$DESKTOP/import-card.sh"

FAILS=0
fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
ok() { echo "ok: $*"; }
check() { # check <desc> <command...>
	local desc=$1; shift
	if "$@"; then ok "$desc"; else fail "$desc"; fi
}

[ -x "$SDCARD" ] || { echo "FAIL: $SDCARD missing or not executable"; exit 1; }
[ -x "$IMPORT" ] || { echo "FAIL: $IMPORT missing or not executable"; exit 1; }

TMP=$(mktemp -d "${TMPDIR:-/tmp}/test_sdcard.XXXXXX")
trap 'rm -rf "$TMP"' EXIT

size_of() { stat -f %z "$1"; }
tree_sum() { # every path + file checksum, sorted
	(cd "$1" && find . | LC_ALL=C sort && find . -type f -exec shasum {} + | LC_ALL=C sort)
}

make_source() {
	local s=$1
	mkdir -p "$s/Roms/Game Boy Advance (GBA)/.media" "$s/Collections" "$s/.userdata/shared/.minui" \
		"$s/Saves/GBA" "$s/.system/tg5040" "$s/.userdata/tg5040/logs" "$s/Bios/GBA"
	head -c 102400 /dev/urandom > "$s/Roms/Game Boy Advance (GBA)/a.gba"
	head -c 2048 /dev/urandom > "$s/Roms/Game Boy Advance (GBA)/.media/a.png"
	printf '/Roms/Game Boy Advance (GBA)/a.gba\n' > "$s/Collections/fav.txt"
	printf '/Roms/Game Boy Advance (GBA)/a.gba\tA\n' > "$s/.userdata/shared/.minui/recent.txt"
	head -c 512 /dev/urandom > "$s/Saves/GBA/a.sav"
	echo x > "$s/.system/tg5040/x"
	echo cfg > "$s/.userdata/tg5040/minarch.cfg"
	echo log > "$s/.userdata/tg5040/logs/nextui.txt"
	echo bios > "$s/Bios/GBA/gba_bios.bin"
	# a cue sheet is metadata (copied), its bin is a ROM (placeholder)
	mkdir -p "$s/Roms/Sony PlayStation (PS)/Game"
	echo 'FILE "Game.bin" BINARY' > "$s/Roms/Sony PlayStation (PS)/Game/Game.cue"
	head -c 4096 /dev/urandom > "$s/Roms/Sony PlayStation (PS)/Game/Game.bin"
	head -c 64 /dev/urandom > "$s/Roms/Sony PlayStation (PS)/Game/cover.JPG"
	# symlinks on the card must not be mirrored (nextui could write through them)
	ln -s /etc "$s/.userdata/shared/etc"
	ln -s /etc/hosts "$s/Collections/hosts.txt"
	ln -s /etc "$s/Roms/Game Boy Advance (GBA)/linkdir"
}

run_suite() {
	local rsync_bin=$1
	export NXDESKTOP_RSYNC=$rsync_bin
	export NXDESKTOP_SKIP_FONTS=1
	echo "== rsync: $rsync_bin"
	local w
	w="$TMP/$(basename "$rsync_bin")-$RANDOM"
	local src="$w/source" dst="$w/desk"
	mkdir -p "$w"
	make_source "$src"
	local before after
	before=$(cd "$src" && find . -type f -exec shasum {} + | LC_ALL=C sort)

	# --- import (own TMPDIR, to check the file list is not leaked) ---
	local tmpd="$w/tmpd"
	mkdir -p "$tmpd"
	if TMPDIR=$tmpd "$IMPORT" "$src" "$dst" tg5040 >"$w/import1.log" 2>&1; then ok "import exits 0"; else fail "import exits 0 ($(cat "$w/import1.log"))"; fi
	local gba="$dst/Roms/Game Boy Advance (GBA)"
	check "a.gba exists" test -f "$gba/a.gba"
	check "a.gba is a zero-byte placeholder" test "$(size_of "$gba/a.gba" 2>/dev/null || echo x)" = 0
	check "a.png byte-identical" cmp -s "$src/Roms/Game Boy Advance (GBA)/.media/a.png" "$gba/.media/a.png"
	check "Game.cue copied" cmp -s "$src/Roms/Sony PlayStation (PS)/Game/Game.cue" "$dst/Roms/Sony PlayStation (PS)/Game/Game.cue"
	check "cover.JPG copied" cmp -s "$src/Roms/Sony PlayStation (PS)/Game/cover.JPG" "$dst/Roms/Sony PlayStation (PS)/Game/cover.JPG"
	check "Game.bin placeholder" test "$(size_of "$dst/Roms/Sony PlayStation (PS)/Game/Game.bin" 2>/dev/null || echo x)" = 0
	check "fav.txt copied" cmp -s "$src/Collections/fav.txt" "$dst/Collections/fav.txt"
	check "recent.txt copied" cmp -s "$src/.userdata/shared/.minui/recent.txt" "$dst/.userdata/shared/.minui/recent.txt"
	check ".userdata/tg5040 settings copied" cmp -s "$src/.userdata/tg5040/minarch.cfg" "$dst/.userdata/tg5040/minarch.cfg"
	check "no .userdata/tg5040/logs" test ! -e "$dst/.userdata/tg5040/logs"
	check "no Saves/GBA/a.sav" test ! -e "$dst/Saves/GBA/a.sav"
	check "no Bios/GBA/gba_bios.bin" test ! -e "$dst/Bios/GBA/gba_bios.bin"
	check ".system/res present (Prepare ran)" test -d "$dst/.system/res"
	check ".system/paks present (plat contents merged)" test -d "$dst/.system/paks/MinUI.pak"
	check ".system/shared present" test -d "$dst/.system/shared"
	check "no .system/tg5040/x" test ! -e "$dst/.system/tg5040/x"
	check "no .system/x" test ! -e "$dst/.system/x"
	check "no .keep files" test -z "$(find "$dst" -name .keep)"
	check "marker written" test -f "$dst/.nxdesktop"
	check ".userdata/shared exists" test -d "$dst/.userdata/shared"
	check "no import temp file left in TMPDIR" test -z "$(ls -A "$tmpd")"
	check "symlinked dir in .userdata/shared not copied" test ! -e "$dst/.userdata/shared/etc" -a ! -L "$dst/.userdata/shared/etc"
	check "symlinked file in Collections not copied" test ! -e "$dst/Collections/hosts.txt" -a ! -L "$dst/Collections/hosts.txt"
	check "symlink in Roms not mirrored" test ! -e "$gba/linkdir" -a ! -L "$gba/linkdir"
	check "BASE top-level folders" test -d "$dst/Bios" -a -d "$dst/Saves" -a -d "$dst/Recently Played" -a -d "$dst/Tools"

	after=$(cd "$src" && find . -type f -exec shasum {} + | LC_ALL=C sort)
	check "source checksums unchanged" test "$before" = "$after"
	check "source has no marker or new files" test ! -e "$src/.nxdesktop"

	# --- second import: same tree, placeholders kept ---
	local t1 t2
	t1=$(tree_sum "$dst")
	if "$IMPORT" "$src" "$dst" tg5040 >"$w/import2.log" 2>&1; then ok "second import exits 0"; else fail "second import exits 0 ($(cat "$w/import2.log"))"; fi
	t2=$(tree_sum "$dst")
	check "second import leaves the same tree" test "$t1" = "$t2"
	after=$(cd "$src" && find . -type f -exec shasum {} + | LC_ALL=C sort)
	check "source unchanged after second import" test "$before" = "$after"

	# an existing non-empty file at a ROM path is never truncated
	echo keep > "$gba/b.gba"
	head -c 100 /dev/urandom > "$src/Roms/Game Boy Advance (GBA)/b.gba"
	"$IMPORT" "$src" "$dst" tg5040 >/dev/null 2>&1 || fail "third import"
	check "existing file at ROM path not truncated" test "$(cat "$gba/b.gba")" = keep
	rm -f "$src/Roms/Game Boy Advance (GBA)/b.gba"

	# --- refusals ---
	local rc
	set +e
	"$SDCARD" /Volumes/Fake tg5040 >/dev/null 2>"$w/err"; rc=$?
	set -e
	check "sdcard.sh /Volumes/Fake exits 2" test "$rc" = 2
	check "refusal is one stderr line" test "$(wc -l < "$w/err" | tr -d ' ')" = 1

	if [ -d /System/Volumes/Data/Volumes ]; then
		set +e
		"$SDCARD" --check /System/Volumes/Data/Volumes/Fake >/dev/null 2>&1; rc=$?
		set -e
		check "firmlink alias /System/Volumes/Data/Volumes/Fake exits 2" test "$rc" = 2
	fi
	set +e
	"$SDCARD" --check "$w/nonexist/../../../../../../../../../../../../../../../../Volumes/Fake" >/dev/null 2>&1; rc=$?
	set -e
	check "'..' through a missing prefix to /Volumes exits 2" test "$rc" = 2
	set +e
	"$SDCARD" "$w/a/../b" tg5040 >/dev/null 2>&1; rc=$?
	set -e
	check "any '..' component exits 2" test "$rc" = 2 -a ! -e "$w/b"
	set +e
	"$SDCARD" --check "$w/okdir" >/dev/null 2>&1; rc=$?
	set -e
	check "--check on a plain scratch folder exits 0" test "$rc" = 0

	# a Prepare that fails part-way leaves the marker, so it can be re-run
	set +e
	NXDESKTOP_RSYNC=/usr/bin/false "$SDCARD" "$w/pp" tg5040 >/dev/null 2>&1; rc=$?
	set -e
	check "prepare with a failing rsync fails" test "$rc" != 0
	check "marker written before copying" test -f "$w/pp/.nxdesktop"
	"$SDCARD" "$w/pp" tg5040 >/dev/null 2>&1 && ok "re-run after a partial prepare exits 0" || fail "re-run after a partial prepare exits 0"

	# the marker records every platform the folder was prepared for
	check "marker lists platform=tg5040" test "$(cat "$w/pp/.nxdesktop")" = "$(printf 'nxdesktop\nplatform=tg5040')"
	"$SDCARD" "$w/pp" tg5040 >/dev/null 2>&1
	check "re-prepare same platform: listed once" test "$(grep -c '^platform=' "$w/pp/.nxdesktop")" = 1
	"$SDCARD" "$w/pp" tg5050 >/dev/null 2>&1 && ok "prepare for a second platform exits 0" || fail "prepare for a second platform exits 0"
	check "marker lists both platforms" test "$(cat "$w/pp/.nxdesktop")" = "$(printf 'nxdesktop\nplatform=tg5040\nplatform=tg5050')"
	printf 'nxdesktop tg5050\n' > "$w/pp/.nxdesktop"
	"$SDCARD" "$w/pp" tg5040 >/dev/null 2>&1
	check "older 'nxdesktop <plat>' marker is carried over" test "$(cat "$w/pp/.nxdesktop")" = "$(printf 'nxdesktop\nplatform=tg5040\nplatform=tg5050')"

	mkdir -p "$w/foreign/.system"
	set +e
	"$SDCARD" "$w/foreign" tg5040 >/dev/null 2>&1; rc=$?
	set -e
	check ".system without marker exits 2" test "$rc" = 2
	check "foreign folder left alone" test -z "$(ls -A "$w/foreign/.system")" -a ! -e "$w/foreign/.nxdesktop"

	set +e
	"$IMPORT" "$src" "$w/foreign" tg5040 >/dev/null 2>&1; rc=$?
	set -e
	check "import into foreign .system exits 2 before writing" test "$rc" = 2 -a ! -e "$w/foreign/Roms"

	set +e
	"$IMPORT" "$src" /Volumes/Fake tg5040 >/dev/null 2>&1; rc=$?
	set -e
	check "import into /Volumes exits 2" test "$rc" = 2

	set +e
	"$IMPORT" "$src" "$src/desk" tg5040 >/dev/null 2>&1; rc=$?
	set -e
	check "import into a folder inside the source exits 2" test "$rc" = 2 -a ! -e "$src/desk"

	set +e
	"$SDCARD" "$w/p" tg9999 >/dev/null 2>&1; rc=$?
	set -e
	check "unknown platform exits 2" test "$rc" = 2

	set +e
	"$IMPORT" "$w/nonexistent" "$w/d2" tg5040 >/dev/null 2>&1; rc=$?
	set -e
	check "missing source exits 2" test "$rc" = 2

	# --- Prepare on its own: tg5050, re-run ok, keeps user files ---
	"$SDCARD" "$w/p50" tg5050 >/dev/null 2>&1 && ok "prepare tg5050 exits 0" || fail "prepare tg5050 exits 0"
	check "tg5050 .userdata" test -d "$w/p50/.userdata/tg5050" -a -d "$w/p50/.userdata/shared"
	echo mine > "$w/p50/Roms/mine.txt"
	"$SDCARD" "$w/p50" tg5050 >/dev/null 2>&1 && ok "prepare re-run exits 0" || fail "prepare re-run exits 0"
	check "prepare keeps user files" test "$(cat "$w/p50/Roms/mine.txt")" = mine

	# --- fonts from <repo_root>/.cache/misans (fake repo root, no network) ---
	unset NXDESKTOP_SKIP_FONTS
	local fake="$w/fakerepo"
	mkdir -p "$fake/.cache/misans"
	ln -s "$REPO/skeleton" "$fake/skeleton"
	echo F1 > "$fake/.cache/misans/font1.ttf"
	echo FR > "$fake/.cache/misans/font1-regular.ttf"
	echo FA > "$fake/.cache/misans/font1-arabic.ttf"
	"$SDCARD" "$w/pf" tg5040 "$fake" >/dev/null 2>&1 && ok "prepare with fonts exits 0" || fail "prepare with fonts exits 0"
	check "font1.ttf copied" cmp -s "$fake/.cache/misans/font1.ttf" "$w/pf/.system/res/font1.ttf"
	check "font1-regular.ttf copied" cmp -s "$fake/.cache/misans/font1-regular.ttf" "$w/pf/.system/res/font1-regular.ttf"
	check "font1-arabic.ttf copied" cmp -s "$fake/.cache/misans/font1-arabic.ttf" "$w/pf/.system/res/font1-arabic.ttf"

	# fonts missing and the fetch fails: warn, still succeed (fake fetch script exits 1)
	local nofont="$w/nofontrepo"
	mkdir -p "$nofont/scripts"
	ln -s "$REPO/skeleton" "$nofont/skeleton"
	printf 'import sys\nsys.exit(1)\n' > "$nofont/scripts/fetch-misans.py"
	"$SDCARD" "$w/pn" tg5040 "$nofont" >/dev/null 2>"$w/err" && ok "prepare without fonts still exits 0" || fail "prepare without fonts still exits 0"
	check "warning printed when fonts unavailable" grep -qi "warning" "$w/err"
	check "marker written without fonts" test -f "$w/pn/.nxdesktop"
}

RSYNCS=()
[ -x /usr/bin/rsync ] && RSYNCS+=(/usr/bin/rsync)
PATH_RSYNC=$(command -v rsync 2>/dev/null || true)
[ -n "$PATH_RSYNC" ] && [ "$PATH_RSYNC" != /usr/bin/rsync ] && RSYNCS+=("$PATH_RSYNC")
[ ${#RSYNCS[@]} -gt 0 ] || { echo "FAIL: no rsync"; exit 1; }
for r in "${RSYNCS[@]}"; do run_suite "$r"; done

if [ "$FAILS" -ne 0 ]; then echo "test_sdcard: $FAILS failure(s)"; exit 1; fi
echo "test_sdcard: all passed"
