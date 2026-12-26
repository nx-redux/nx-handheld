#!/usr/bin/env bash
# Host test for the MinUI.zip install/update branch of each platform's
# install/boot.sh (.tmp_update/<platform>.sh): a zip that cannot be installed
# (corrupt, another device's, too big for the card) must never cost the system
# on the card, and the zip goes only after a complete install. The branch is
# extracted from boot.sh and run under sh against a fake card, with host unzip
# standing in for the bundled one, df and sync stubbed, splash messages recorded
# and sleeps removed. The .pakz package loop above it is tested the same way.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$PWD"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

# stand-ins for the bundled unzip, one folder each
HOST_TOOL="$(command -v unzip)"
TOOLS_OK="$TMP/tools"; mkdir -p "$TOOLS_OK"; ln -s "$HOST_TOOL" "$TOOLS_OK/unzip"
tool() { # name; body on stdin, the host unzip takes the calls it does not end
	mkdir -p "$TMP/$1"
	{ echo '#!/bin/sh'; cat; echo "exec '$HOST_TOOL' \"\$@\""; } > "$TMP/$1/unzip"
	chmod +x "$TMP/$1/unzip"
}
echo 'exit 127' | tool tools-broken
# the main pass reports a full disk, with $FAIL_KB left on the card
tool tools-cut <<EOF
case " \$* " in *" -x "*) '$HOST_TOOL' "\$@"; echo "\$FAIL_KB" > "\$CARD/../free-kb"; exit 50 ;; esac
EOF
# the boot files' pass reports a full disk
tool tools-stage-cut <<EOF
case " \$* " in *" -x "*) ;; *" -o "*) '$HOST_TOOL' "\$@"; exit 50 ;; esac
EOF

# df answers from a file; sync records whether the zip is still there
STUBS="$TMP/stubs"; mkdir -p "$STUBS"
cat > "$STUBS/df" <<'EOF'
#!/bin/sh
echo "Filesystem 1024-blocks Used Available Capacity Mounted on"
echo "/dev/card 999999999 1 $(cat "$CARD/../free-kb") 1% /mnt/SDCARD"
EOF
cat > "$STUBS/sync" <<'EOF'
#!/bin/sh
if [ -e "$CARD/MinUI.zip" ]; then echo zip; else echo nozip; fi >> "$CARD/../syncs"
EOF
chmod +x "$STUBS"/*

# a payload zip: a new system plus its install.sh hook, which records whether
# the zip is still on the card
P="$TMP/payload"
mkdir -p "$P/.system/bin" "$P/.system/paks/MinUI.pak" "$P/.system/shared/bin" "$P/.system/res" "$P/.system/osd-brick"
echo new > "$P/.system/paks/MinUI.pak/launch.sh"
cat > "$P/.system/bin/install.sh" <<'EOF'
#!/bin/sh
card="$(dirname "$0")/../.."
if [ -f "$card/MinUI.zip" ]; then echo zip; else echo nozip; fi > "$card/install-ran"
EOF
chmod +x "$P/.system/bin/install.sh"
head -c 2000000 /dev/urandom > "$P/.system/bin/blob"
for f in shared/bin/tool res/art osd-brick/a; do echo new > "$P/.system/$f"; done
(cd "$P" && zip -qr "$TMP/good.zip" .system)
head -c 100000 "$TMP/good.zip" > "$TMP/bad.zip"
for m in tg5040-brick tg5050-smartpros; do # the same with a device marker
	mkdir "$TMP/$m"; : > "$TMP/$m/$m"
	cp "$TMP/good.zip" "$TMP/${m%%-*}.zip"; (cd "$TMP/$m" && zip -q "$TMP/${m%%-*}.zip" "$m")
done

# a small system with a large file outside it, which is replaced in place
G="$TMP/grown"; mkdir -p "$G/.system/paks/MinUI.pak" "$G/Emus/shared"
echo new > "$G/.system/paks/MinUI.pak/launch.sh"
head -c 8388608 /dev/urandom > "$G/Emus/shared/big.bin"
(cd "$G" && zip -qr "$TMP/grown.zip" .system Emus)

# packages: one with a post_install.sh, one without, one cut short
mkdir -p "$TMP/pkg/Tools"; echo x > "$TMP/pkg/Tools/plain"
head -c 100000 /dev/urandom > "$TMP/pkg/Tools/blob"
(cd "$TMP/pkg" && zip -qr "$TMP/plain.pakz" Tools)
printf '#!/bin/sh\necho own >> "$CARD/../posts"\n' > "$TMP/pkg/post_install.sh"; chmod +x "$TMP/pkg/post_install.sh"
(cd "$TMP/pkg" && zip -qr "$TMP/own.pakz" Tools post_install.sh)
head -c 50000 "$TMP/plain.pakz" > "$TMP/cut.pakz"

card() { # name, zip or none, [sys]; sets C to a card with plenty of space
	C="$TMP/$PLAT-$1/card"; mkdir -p "$C"; TOOLS="$TOOLS_OK"; FAIL_KB=0
	echo 9999999 > "$C/../free-kb"; : > "$C/../said"; : > "$C/../syncs"; : > "$C/../posts"
	[ "$2" = none ] || cp "$TMP/$2.zip" "$C/MinUI.zip"
	if [ "${3:-}" = sys ]; then
		mkdir -p "$C/.system/bin" "$C/.system/paks/MinUI.pak"
		echo old > "$C/.system/paks/MinUI.pak/launch.sh"
		echo old > "$C/.system/bin/tool"
	fi
}
said() { grep -q "$1" "$C/../said"; }
launcher() { cat "$C/.system/paks/MinUI.pak/launch.sh" 2>/dev/null; }
installed() { [ "$(launcher)" = new ] && [ ! -e "$C/MinUI.zip" ]; }
untouched() { [ "$(launcher)" = old ] && [ -f "$C/.system/bin/tool" ] && [ ! -e "$C/install-ran" ]; }
zip_kept() { [ -f "$C/MinUI.zip" ] && [ ! -e "$C/MinUI.zip.failed" ]; }
zip_aside() { [ ! -e "$C/MinUI.zip" ] && [ -f "$C/MinUI.zip.failed" ]; }

install_block() { sed -n '/^# install\/update$/,/^LAUNCH_PATH=/{/^LAUNCH_PATH=/!p;}' "$ROOT/workspace/$1/install/boot.sh"; }
[ "$(install_block tg5040)" = "$(install_block tg5050)" ] || fail "the install blocks of the two platforms differ"

for PLAT in tg5040 tg5050; do
	[ "$PLAT" = tg5040 ] && OTHER=tg5050 || OTHER=tg5040
	grep -q "^OTHER_PLATFORM=\"$OTHER\"" "$ROOT/workspace/$PLAT/install/boot.sh" || fail "$PLAT: OTHER_PLATFORM is not $OTHER"
	host() { sed -e 's#cd \$(dirname "\$0")/\$PLATFORM#cd "$TOOLS"#' -e 's#sleep [0-9]*#true#'; }
	BLOCK="$(install_block "$PLAT" | host)"
	[ -n "$BLOCK" ] || { fail "$PLAT: install/update block not found"; continue; }
	PAKZ_BLOCK="$(sed -n '/^# generic NextUI package install$/,/^# install\/update$/{/^# install\/update$/!p;}' "$ROOT/workspace/$PLAT/install/boot.sh" | host)"
	[ -n "$PAKZ_BLOCK" ] || { fail "$PLAT: package block not found"; continue; }
	run() { # [block]; boots card $C with the unzip in $TOOLS
		CARD="$C" SDCARD_PATH="$C" SYSTEM_PATH="$C/.system" UPDATE_PATH="$C/MinUI.zip" \
			PAKZ_PATH="$C/*.pakz" PLATFORM="$PLAT" OTHER_PLATFORM="$OTHER" TOOLS="$TOOLS" FAIL_KB="$FAIL_KB" \
			PATH="$STUBS:$PATH" sh -c 'say() { echo "$1" >> "$CARD/../said"; }
boot_stamp() { :; }
'"${1:-$BLOCK}" >/dev/null 2>&1 </dev/null || true
	}

	# no zip: nothing done, nothing said
	card none none sys; run
	untouched && [ ! -s "$C/../said" ] && [ ! -s "$C/../syncs" ] || fail "$PLAT: a boot without a zip did something"

	# corrupt zip over a working system: system untouched, zip set aside
	card bad bad sys; run
	untouched || fail "$PLAT: corrupt zip wiped the system"
	zip_aside || fail "$PLAT: corrupt zip not set aside"

	# good zip over a working system: replaced, install.sh ran before the zip
	# went, and the card was flushed before and after that
	card good good sys; run
	installed || fail "$PLAT: good zip not installed and consumed"
	[ "$(cat "$C/install-ran" 2>/dev/null)" = zip ] || fail "$PLAT: install.sh not run before the zip was deleted"
	[ "$(uniq "$C/../syncs" | tr '\n' ' ')" = "zip nozip " ] || fail "$PLAT: no sync on each side of deleting the zip"

	# FUSE leftovers from earlier boots are cleared before unzip
	card hidden good sys; mkdir -p "$C/.tmp_update/$PLAT"
	for n in 1 2 3 4 5 6 7 8 9 a; do
		: > "$C/.tmp_update/.fuse_hidden000000040000000$n"
		: > "$C/.tmp_update/$PLAT/.fuse_hidden000000050000000$n"
	done
	run
	[ -z "$(find "$C/.tmp_update" -type f)" ] || fail "$PLAT: .fuse_hidden leftovers not cleared"

	# corrupt zip on a fresh card: nothing to keep, zip kept for the retry
	card fresh bad; run
	zip_kept || fail "$PLAT: fresh-card corrupt zip not kept"

	# the other platform's zip: refused; set aside only when a system can boot
	card other "$OTHER" sys; run
	untouched || fail "$PLAT: another device's zip touched the system"
	zip_aside || fail "$PLAT: another device's zip not set aside"
	said "^MinUI.zip is for another device$" || fail "$PLAT: another device's zip refused without a message"
	card other-fresh "$OTHER"; run
	[ ! -e "$C/.system" ] && zip_kept || fail "$PLAT: another device's zip not refused and kept on a fresh card"
	card own "$PLAT" sys; run
	installed || fail "$PLAT: this device's own zip not installed"

	# full card: nothing deleted, zip kept; the same card installs once there is room
	card full good sys; echo 0 > "$C/../free-kb"; run
	untouched || fail "$PLAT: an update without room touched the system"
	zip_kept || fail "$PLAT: an update without room did not keep the zip"
	said "^SD card full - free up [1-9][0-9]* MB$" || fail "$PLAT: full card without a message"
	echo 9999999 > "$C/../free-kb"; run
	installed || fail "$PLAT: update not installed after space was freed"

	card full-fresh good; echo 1000 > "$C/../free-kb"; run
	[ ! -e "$C/.system" ] && zip_kept || fail "$PLAT: a first install without room unpacked or lost the zip"
	said "^SD card full" || fail "$PLAT: first install on a full card without a message"

	# a file replaced in place costs its growth, not its size
	card grow grown sys; mkdir -p "$C/Emus/shared"
	head -c 3145728 /dev/urandom > "$C/Emus/shared/big.bin"; echo 6000 > "$C/../free-kb"; run
	untouched && zip_kept || fail "$PLAT: growth of a replaced file not charged"
	card grow-none grown sys; mkdir -p "$C/Emus/shared"
	head -c 8388608 /dev/urandom > "$C/Emus/shared/big.bin"; echo 6000 > "$C/../free-kb"; run
	installed || fail "$PLAT: a file of the same size charged in full: $(cat "$C/../said")"

	# a zip set aside earlier goes when a new one is here
	card aside good sys; echo x > "$C/MinUI.zip.failed"; run
	installed && [ ! -e "$C/MinUI.zip.failed" ] || fail "$PLAT: an old MinUI.zip.failed not removed"

	# a same-size update needs next to no space
	card same good sys; cp -R "$P/.system" "$C/"
	echo old > "$C/.system/paks/MinUI.pak/launch.sh"; echo 5120 > "$C/../free-kb"; run
	installed || fail "$PLAT: same-size update refused with 5 MB free: $(cat "$C/../said")"

	# boot files: a changed one is renamed into place, an unchanged one is not
	# touched. A second hard link to each old file shows both.
	B="$TMP/boot-$PLAT"; mkdir -p "$B/.tmp_update/$PLAT/new"
	echo new > "$B/.tmp_update/$PLAT.sh"; echo same > "$B/.tmp_update/updater"
	echo same > "$B/.tmp_update/$PLAT/show2.elf"; echo new > "$B/.tmp_update/$PLAT/new/file"
	cp "$TMP/good.zip" "$B.zip"; (cd "$B" && zip -qr "$B.zip" .tmp_update)
	boot_card() { # name
		card "$1" "boot-$PLAT" sys; mkdir -p "$C/.tmp_update/$PLAT" "$C/../was"
		echo old > "$C/.tmp_update/$PLAT.sh"
		echo same > "$C/.tmp_update/updater"; echo same > "$C/.tmp_update/$PLAT/show2.elf"
		for f in "$PLAT.sh" updater "$PLAT/show2.elf"; do ln "$C/.tmp_update/$f" "$C/../was/${f##*/}"; done
	}
	boot_card boot; run
	installed || fail "$PLAT: zip with boot files not installed"
	[ "$(cat "$C/.tmp_update/$PLAT.sh")" = new ] || fail "$PLAT: changed boot script not replaced"
	[ "$(cat "$C/../was/$PLAT.sh")" = old ] || fail "$PLAT: the running boot script was written into"
	[ "$C/.tmp_update/updater" -ef "$C/../was/updater" ] || fail "$PLAT: unchanged updater was rewritten"
	[ "$C/.tmp_update/$PLAT/show2.elf" -ef "$C/../was/show2.elf" ] || fail "$PLAT: unchanged splash was rewritten"
	[ "$(cat "$C/.tmp_update/$PLAT/new/file" 2>/dev/null)" = new ] || fail "$PLAT: new boot file in a new folder missing"
	[ ! -e "$C/.tmp_update.new" ] || fail "$PLAT: boot file staging left behind"

	# boot files that did not unpack whole: the live ones stay, the update stands
	boot_card boot-cut; TOOLS="$TMP/tools-stage-cut"; run
	installed || fail "$PLAT: a boot file problem failed the update"
	[ "$(cat "$C/.tmp_update/$PLAT.sh")" = old ] || fail "$PLAT: boot files of a failed unpack swapped in"
	[ ! -e "$C/.tmp_update.new" ] || fail "$PLAT: failed boot file staging left behind"

	# a damaged unzip says nothing about the zip
	card broken good sys; TOOLS="$TMP/tools-broken"; run
	untouched || fail "$PLAT: a damaged unzip cost the system"
	zip_kept || fail "$PLAT: a damaged unzip condemned the zip"
	said "^Update tool damaged" || fail "$PLAT: damaged unzip without a message"

	# failed unpack: the one-time steps do not run, the zip stays, and the
	# message names a full card only when it is one
	card cut good sys; TOOLS="$TMP/tools-cut"; FAIL_KB=100; run
	[ -f "$C/.system/bin/install.sh" ] || fail "$PLAT: the failed unpack left no install.sh to test with"
	[ ! -e "$C/install-ran" ] || fail "$PLAT: install.sh run after a failed unpack"
	zip_kept || fail "$PLAT: zip not kept after a failed unpack"
	said "^Install failed - SD card is full$" || fail "$PLAT: failed unpack on a full card not said"
	card cut-room good sys; TOOLS="$TMP/tools-cut"; FAIL_KB=999999; run
	said "^Install failed - re-copy MinUI.zip$" || fail "$PLAT: failed unpack with room not said"

	# files a release no longer ships go; per-device OSD and user files stay
	card stale good sys
	mkdir -p "$C/.system/shared/bin" "$C/.system/res" "$C/.system/osd-brick" "$C/Emus/MINE.pak"
	for f in .system/shared/bin/stale .system/res/stale .system/osd-brick/kept Emus/MINE.pak/launch.sh; do echo x > "$C/$f"; done
	run
	[ ! -e "$C/.system/shared/bin/stale" ] && [ ! -e "$C/.system/res/stale" ] || fail "$PLAT: old files left in a replaced folder"
	[ -f "$C/.system/osd-brick/kept" ] && [ -f "$C/Emus/MINE.pak/launch.sh" ] || fail "$PLAT: a kept file was wiped"

	# packages: only a package's own post_install.sh runs
	card pkg none; cp "$TMP/plain.pakz" "$C/"
	printf '#!/bin/sh\necho stale >> "$CARD/../posts"\n' > "$C/post_install.sh"; chmod +x "$C/post_install.sh"; run "$PAKZ_BLOCK"
	[ -f "$C/Tools/plain" ] && [ ! -e "$C/plain.pakz" ] || fail "$PLAT: package not installed and consumed"
	[ ! -s "$C/../posts" ] || fail "$PLAT: a leftover post_install.sh ran for another package"
	card pkg-own none; cp "$TMP/own.pakz" "$C/"; run "$PAKZ_BLOCK"
	[ "$(cat "$C/../posts")" = own ] && [ ! -e "$C/own.pakz" ] && [ ! -e "$C/post_install.sh" ] || fail "$PLAT: a package's post_install.sh not run once and removed"
	card pkg-cut none; cp "$TMP/cut.pakz" "$C/"; run "$PAKZ_BLOCK"
	[ -f "$C/cut.pakz.failed" ] && [ ! -e "$C/cut.pakz" ] || fail "$PLAT: corrupt package not set aside"
	said "^Bad package skipped: cut.pakz$" || fail "$PLAT: corrupt package without a message"
	card pkg-tool none; cp "$TMP/plain.pakz" "$C/"; TOOLS="$TMP/tools-broken"; run "$PAKZ_BLOCK"
	[ -f "$C/plain.pakz" ] && [ ! -e "$C/plain.pakz.failed" ] || fail "$PLAT: a damaged unzip condemned a package"
	said "^Update tool damaged" || fail "$PLAT: damaged unzip on a package without a message"
done
[ "$FAIL" = 0 ] && echo "PASS: boot-update-zip-check" || exit 1
