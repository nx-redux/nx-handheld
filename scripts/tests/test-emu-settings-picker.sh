#!/usr/bin/env bash
# Host test for the Emulator Settings pak: the entries (order, names, paths) its launch.sh hands to the picker.
# A fake options.elf on PATH prints its arguments and cancels.
set -euo pipefail
cd "$(dirname "$0")/../.."
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$TMP/bin"
cat > "$TMP/bin/options.elf" <<'EOS'
#!/bin/sh
printf '%s\n' "$@" > "$PICKER_ARGS"
EOS
chmod +x "$TMP/bin/options.elf"

SD="$TMP/sd card"
SYS="$TMP/system"
# script <path> <contents>
script() {
	mkdir -p "$(dirname "$1")"
	printf "$2" > "$1"
}
script "$SD/Emus/AA.pak/options.sh" '#!/bin/sh\n# NAME: Two  Spaces (a\\b) *\n# NAME: Second\n'
script "$SD/Emus/My Pak.pak/options.sh" '#!/bin/sh\necho "# NAME: not at the line start"\n'
script "$SD/Emus/NOEOL.pak/options.sh" '#!/bin/sh\n# NAME: Last Line'
script "$SD/Emus/EMPTY.pak/options.sh" '# NAME: \n# NAME: After an empty one\n'
script "$SD/Emus/PORTS.pak/launch_options.sh" '#!/bin/sh\n# NAME: Ports\n'
script "$SD/Emus/AA.pak/launch_options.sh" '# NAME: Listed by its options.sh\n'
script "$SD/Emus/GB.pak/options.sh" '# NAME: The shipped pak wins\n'
script "$SD/Emus/LO.pak/launch_options.sh" '# NAME: The shipped pak wins\n'
script "$SD/Emus/BARE.pak/options.sh" '# NAME: The shipped pak has no options\n'
for tag in GB LO BARE P8; do script "$SYS/paks/Emus/$tag.pak/launch.sh" '#!/bin/sh\n'; done
script "$SYS/paks/Emus/GB.pak/options.sh" '#!/bin/sh\n# NAME: Game Boy (gambatte)\n'
script "$SYS/paks/Emus/LO.pak/launch_options.sh" '#!/bin/sh\n'
script "$SYS/paks/Emus/P8.pak/options.sh" '#!/bin/sh\n# NAME: Pico-8\n'

cat > "$TMP/want-native" <<EOS
--pick
--entry
Game Boy (gambatte)
$SYS/paks/Emus/GB.pak/options.sh
--entry
Two  Spaces (a\\b) *
$SD/Emus/AA.pak/options.sh
--entry
EMPTY
$SD/Emus/EMPTY.pak/options.sh
--entry
My Pak
$SD/Emus/My Pak.pak/options.sh
--entry
Last Line
$SD/Emus/NOEOL.pak/options.sh
--entry
LO (Launch Options)
$SYS/paks/Emus/LO.pak/launch_options.sh
--entry
Ports (Launch Options)
$SD/Emus/PORTS.pak/launch_options.sh
EOS
# without the user's own PICO-8 the P8 pak is listed too, after GB
awk -v p8="$SYS/paks/Emus/P8.pak/options.sh" '{ print } NR == 4 { print "--entry\nPico-8\n" p8 }' "$TMP/want-native" > "$TMP/want-fake08"

# picker <platform> <want file>
picker() {
	PATH="$TMP/bin:$PATH" PICKER_ARGS="$TMP/got" SDCARD_PATH="$SD" SYSTEM_PATH="$SYS" LOGS_PATH="$TMP" LC_ALL=C \
		SHARED_SYSTEM_PATH="$PWD/skeleton/SYSTEM/shared" \
		sh "skeleton/SYSTEM/$1/paks/Tools/Emulator Settings.pak/launch.sh" 2> /dev/null
	diff -u "$TMP/$2" "$TMP/got" || {
		echo "FAIL: $1 picker entries ($2)" >&2
		exit 1
	}
}
for plat in tg5040 tg5050; do
	rm -rf "$SD/Bios"
	picker "$plat" want-fake08
	script "$SD/Bios/P8/pico8_64" ''
	script "$SD/Bios/P8/pico8.dat" ''
	picker "$plat" want-native
done
echo "emu settings picker: OK"
