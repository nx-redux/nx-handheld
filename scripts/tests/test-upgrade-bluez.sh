#!/usr/bin/env bash
# Host test for each platform's Bluetooth upgrade
# (workspace/<plat>/btmanager/support/upgrade_bluez.sh, the pakz's
# post_install.sh). /usr/lib/libsbc.so.1.3.1 marks a device as upgraded, so it
# must go in last and whole: an upgrade cut short has to run again. The script
# runs with its paths moved into a fake root and strings, sync, cp, mv and ln
# stubbed, with usr/lib64 as a link to lib (the stock firmware) and as a folder.
# The committed pakz holds its own copy, which make never rebuilds: it must be
# the current script.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$PWD"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

STUBS="$TMP/stubs"; mkdir -p "$STUBS"
printf '#!/bin/sh\necho "$MODEL"\n' > "$STUBS/strings"
printf '#!/bin/sh\n:\n' > "$STUBS/sync"
# each logs its call when the marker file is already there; a copy to a name
# ending in $CP_FAILS is cut short and fails
for cmd in cp mv ln; do
	cat > "$STUBS/$cmd" <<EOF
#!/bin/sh
[ ! -e "\$R/usr/lib/libsbc.so.1.3.1" ] || echo "$cmd \$*" >> "\$R/after-marker"
for dest; do :; done
case "$cmd \$dest" in "cp "*"\${CP_FAILS:-none}") echo cut > "\$dest"; exit 1 ;; esac
exec '$(command -v $cmd)' "\$@"
EOF
done
chmod +x "$STUBS"/*

for PLAT in tg5040 tg5050; do for LIB64 in link folder; do
	W="$PLAT, lib64 as a $LIB64"
	[ "$PLAT" = tg5040 ] && MODEL="Trimui Brick" || MODEL="Trimui Smart Pro S"
	SRC="$ROOT/workspace/$PLAT/btmanager/support/upgrade_bluez.sh"
	device() { # name; sets R to a stock root with the package unpacked
		R="$TMP/$PLAT-$LIB64-$1"; CP_FAILS=; PAY="$R/mnt/SDCARD/.update_bluez"
		mkdir -p "$R/usr/lib"
		[ "$LIB64" = folder ] || ln -s lib "$R/usr/lib64"
		for d in usr/bin usr/lib/alsa-lib usr/lib64/alsa-lib etc/dbus-1/system.d usr/share/alsa/alsa.conf.d usr/libexec/bluetooth; do
			mkdir -p "$R/$d" "$PAY/$d"
		done
		for f in $(sed -n 's#^mv \./\([^ $]*\) .*#\1#p' "$SRC") usr/lib/libsbc.so.1.3.1 usr/lib64/libsbc.so.1.3.1 usr/bin/bluetoothd; do
			echo "new $f" > "$PAY/$f"
		done
		sed -e "s#/mnt/SDCARD#$R/mnt/SDCARD#g" -e "s#\([ \"]\)/usr/#\1$R/usr/#g" -e "s#\([ \"]\)/etc/#\1$R/etc/#g" "$SRC" > "$R/script.sh"
	}
	# sourced: the script leaves with a top-level return, which bash refuses in
	# a script run by name (the device's ash does not)
	run() { R="$R" CP_FAILS="$CP_FAILS" MODEL="$MODEL" PATH="$STUBS:$PATH" sh -c '. "$1"' sh "$R/script.sh" >/dev/null 2>&1 || true; }
	marker() { cat "$R/usr/lib/libsbc.so.1.3.1" 2>/dev/null; }
	staged() { ls "$R/usr/lib/" "$R/usr/lib64/" | grep '\.new'; }

	# a full run
	device full; run
	[ "$(marker)" = "new usr/lib/libsbc.so.1.3.1" ] && [ -f "$R/usr/lib64/libsbc.so.1.3.1" ] || fail "$W: marker file not installed"
	! staged >/dev/null || fail "$W: staged marker file left behind"
	for l in lib/libsbc.so.1 lib/libsbc.so lib64/libsbc.so.1 lib/libbluetooth.so.3 lib64/libbluetooth.so.3; do
		[ -L "$R/usr/$l" ] && [ -e "$R/usr/$l" ] || fail "$W: link $l missing or broken"
	done
	[ ! -e "$PAY" ] || fail "$W: package files left on the card"
	# nothing but its own second copy goes in once the marker file is there
	! grep -v '^mv -f [^ ]*/libsbc\.so\.1\.3\.1\.new ' "$R/after-marker" >/dev/null 2>&1 || fail "$W: the marker file was not the last one in"

	# either copy of the marker file fails: not marked, so the next package repeats it
	for n in new64 new; do
		device "cut-$n"; CP_FAILS="/libsbc.so.1.3.1.$n"
		for d in lib lib64; do echo stock > "$R/usr/$d/libsbc.so.1.2.1"; ln -sf libsbc.so.1.2.1 "$R/usr/$d/libsbc.so.1"; done
		run
		[ ! -e "$R/usr/lib/libsbc.so.1.3.1" ] && [ ! -e "$R/usr/lib64/libsbc.so.1.3.1" ] || fail "$W: an upgrade with .$n cut is marked done"
		! staged >/dev/null || fail "$W: a cut .$n left behind"
		for d in lib lib64; do
			[ "$(cat "$R/usr/$d/libsbc.so.1" 2>/dev/null)" = stock ] || fail "$W: .$n cut: $d/libsbc.so.1 no longer leads to the stock library"
		done
	done

	# already upgraded: only the package files go
	device done; echo mine > "$R/usr/lib/libsbc.so.1.3.1"; run
	[ "$(marker)" = mine ] && [ ! -e "$R/usr/bin/bluetoothd" ] || fail "$W: an upgraded device was upgraded again"
	[ ! -e "$PAY" ] || fail "$W: package files left on an upgraded device"
done; done

for PLAT in tg5040 tg5050; do
	unzip -p "$ROOT/workspace/$PLAT/btmanager/nextui.upgrade_bluez.pakz" post_install.sh > "$TMP/post_install.sh"
	cmp -s "$TMP/post_install.sh" "$ROOT/workspace/$PLAT/btmanager/support/upgrade_bluez.sh" || fail "$PLAT: the pakz's post_install.sh is not support/upgrade_bluez.sh"
done
[ "$FAIL" = 0 ] && echo "PASS: upgrade-bluez" || exit 1
