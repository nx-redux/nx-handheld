#!/bin/sh
# check-release-zips.sh <release name> [tag]: fails unless releases/ holds one complete zip
# per device (DEVICES in the Makefile) and nothing else. `zip` only warns about a missing
# input, so a zip without its system would otherwise be published.
# check-release-zips.sh --names <device> <platform>: the files looked for.
set -eu

release_names() { # device, platform
	cat <<-EOT
		MinUI.zip
		README.txt
		nextui.upgrade_bluez.$2.pakz
		trimui/app/.tmp_update/updater
	EOT
}
system_names() { # device, platform: inside MinUI.zip
	cat <<-EOT
		$2-$1
		.tmp_update/updater
		.tmp_update/$2.sh
		.tmp_update/$2/unzip
		.system/version.txt
		.system/bin/install.sh
		.system/bin/keymon.elf
		.system/bin/minarch.elf
		.system/bin/nextui.elf
		.system/bin/osdctl
		.system/lib/libchdr.so.0
		.system/lib/libmsettings.so
		.system/paks/MinUI.pak/launch.sh
		.system/paks/Emus/NDS.pak/libs/libSDL2-2.0.so.0
		.system/paks/Tools/Settings.pak/settings.elf
		.system/res/font1.ttf
		.system/shared/bin/ffplay
		.system/shared/bin/rsync
		.system/shared/glibc/ld.so.1
		Emus/shared/drastic/drastic
	EOT
	if [ "$2" = tg5050 ]; then echo .system/lib/modules/tun.ko; else echo .system/shared/portslib/libsqlite3.so.0; fi
}
if [ "${1:-}" = --names ]; then
	release_names "$2" "$3"
	system_names "$2" "$3"
	exit 0
fi

NAME=$1
TAG=${2:-}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
FAIL=0
fail() {
	echo "error: $*" >&2
	FAIL=1
}

COUNT=0
for ENTRY in $(sed -n 's/^DEVICES = //p' Makefile); do
	DEV=${ENTRY%%=*}
	PLAT=${ENTRY#*=}
	PLAT=${PLAT%%,*}
	ZIP=releases/$NAME-$DEV.zip
	COUNT=$((COUNT + 1))
	[ -f "$ZIP" ] || { fail "$ZIP is missing"; continue; }
	unzip -Z1 "$ZIP" > "$TMP/release"
	unzip -p "$ZIP" MinUI.zip > "$TMP/MinUI.zip" || true
	unzip -Z1 "$TMP/MinUI.zip" > "$TMP/system" || { fail "$ZIP has no readable MinUI.zip"; continue; }
	release_names "$DEV" "$PLAT" | while IFS= read -r F; do
		grep -qxF "$F" "$TMP/release" || echo "$F"
	done > "$TMP/missing"
	system_names "$DEV" "$PLAT" | while IFS= read -r F; do
		grep -qxF "$F" "$TMP/system" || echo "MinUI.zip: $F"
	done >> "$TMP/missing"
	# every core that was built must have been copied
	for SO in "workspace/$PLAT/cores/output"/*.so; do
		[ -f "$SO" ] || continue
		grep -q "/${SO##*/}\$" "$TMP/system" || echo "MinUI.zip: ${SO##*/}"
	done >> "$TMP/missing"
	while IFS= read -r F; do fail "$ZIP lacks $F"; done < "$TMP/missing"
	# line 3 is what the updater on the device compares
	GOT=$(unzip -p "$TMP/MinUI.zip" .system/version.txt 2>/dev/null | sed -n 3p)
	[ -z "$TAG" ] || [ "$GOT" = "$TAG" ] || fail "$ZIP: version.txt says '$GOT', not $TAG"
done
FOUND=$(find releases -type f | wc -l | tr -d ' ')
[ "$FOUND" = "$COUNT" ] || fail "releases/ holds $FOUND files, expected $COUNT"
[ "$FAIL" = 0 ] || exit 1
echo "$COUNT release zips complete"
