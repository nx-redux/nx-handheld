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
script "$SYS/paks/Emus/AA.pak/options.sh" '# NAME: The SD pak wins\n'
script "$SYS/paks/Emus/AA.pak/launch_options.sh" '# NAME: The SD pak wins\n'
script "$SYS/paks/Emus/GB.pak/options.sh" '#!/bin/sh\n# NAME: Game Boy (gambatte)\n'
script "$SYS/paks/Emus/LO.pak/launch_options.sh" '#!/bin/sh\n'
script "$SYS/paks/Emus/PORTS.pak/launch_options.sh" '# NAME: The SD pak wins\n'

cat > "$TMP/want" <<EOS
--pick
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
Game Boy (gambatte)
$SYS/paks/Emus/GB.pak/options.sh
--entry
Ports (Launch Options)
$SD/Emus/PORTS.pak/launch_options.sh
--entry
LO (Launch Options)
$SYS/paks/Emus/LO.pak/launch_options.sh
EOS

for plat in tg5040 tg5050; do
	PATH="$TMP/bin:$PATH" PICKER_ARGS="$TMP/got" SDCARD_PATH="$SD" SYSTEM_PATH="$SYS" LOGS_PATH="$TMP" LC_ALL=C \
		sh "skeleton/SYSTEM/$plat/paks/Tools/Emulator Settings.pak/launch.sh" 2> /dev/null
	diff -u "$TMP/want" "$TMP/got" || {
		echo "FAIL: $plat picker entries" >&2
		exit 1
	}
done
echo "emu settings picker: OK"
