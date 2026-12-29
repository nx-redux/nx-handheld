#!/usr/bin/env bash
# Host test for the cheatdb-refresh and gen1recomp-refresh blocks of each
# platform's install/update.sh: the copies Xtras made outside .system are
# refreshed only while the entry is installed, and a copy that fails neither
# marks the Cheat Database up to date nor costs a Gen1Recomp launcher that
# works. Each block is cut out and run under sh against a fake card; PortMaster
# has its own test.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$PWD"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

# a copy to a name ending in $CP_FAILS is cut short and fails
STUBS="$TMP/stubs"; mkdir -p "$STUBS"
cat > "$STUBS/cp" <<EOS
#!/bin/sh
for dest; do :; done
case "\$dest" in *"\${CP_FAILS:-none}") echo cut > "\$dest"; exit 1 ;; esac
exec '$(command -v cp)' "\$@"
EOS
chmod +x "$STUBS/cp"

for PLAT in tg5040 tg5050; do
	block() { sed -n "/^# --- $1-begin/,/^# --- $1-end/p" "$ROOT/workspace/$PLAT/install/update.sh"; }
	card() { # name; sets C to a card with the catalog only
		C="$TMP/$PLAT-$1"; CP_FAILS=; STATE="$C/.userdata/shared/xtras"
		CAT="$C/.system/paks/Tools/Xtras.pak/catalog"; G1="$C/Roms/Xtra Games (EXTRAS)"
		mkdir -p "$STATE" "$CAT/cheatdb/pak" "$CAT/gen1recomp/files" "$G1" "$C/mnt/UDISK"
		echo new > "$CAT/cheatdb/pak/launch.sh"; echo new > "$CAT/cheatdb/pak/cheatdb.elf"
		printf 'version=NEW\r\n' > "$CAT/cheatdb/meta.txt"
		echo new > "$CAT/gen1recomp/files/Gen1recomp.sh"
		for s in swapfile mnt/UDISK/swapfile mnt/UDISK/swapfile.new; do echo swap > "$C/$s"; done
	}
	run() { # block name
		[ -n "$(block "$1")" ] || { fail "$PLAT: block $1 not found"; return; }
		SDCARD_PATH="$C" NX_SWAP_ROOT="$C" CP_FAILS="$CP_FAILS" PATH="$STUBS:$PATH" sh -c "$(block "$1")" >/dev/null 2>&1 ||
			fail "$PLAT: block $1 ended with an error"
	}
	is() { [ "$(cat "$1" 2>/dev/null)" = "$2" ]; }

	# Cheat Database
	CD="Tools/Cheat Database.pak"
	card cd; echo OLD > "$STATE/cheatdb.version"; run cheatdb-refresh
	is "$C/$CD/launch.sh" new && is "$C/$CD/cheatdb.elf" new || fail "$PLAT: Cheat Database not refreshed"
	is "$STATE/cheatdb.version" NEW || fail "$PLAT: Cheat Database marker not refreshed"
	for f in launch.sh cheatdb.elf; do
		card "cd-$f"; echo OLD > "$STATE/cheatdb.version"; CP_FAILS="/$f"; run cheatdb-refresh
		is "$STATE/cheatdb.version" OLD || fail "$PLAT: Cheat Database marked up to date after a failed copy of $f"
	done
	card cd-none; run cheatdb-refresh
	[ ! -e "$C/$CD" ] && [ ! -e "$STATE/cheatdb.version" ] || fail "$PLAT: Cheat Database installed by an update"

	# Gen1Recomp
	swaps() { ls "$C/swapfile" "$C/mnt/UDISK/"* 2>/dev/null | wc -l | tr -d ' '; }
	card g1; echo v9 > "$STATE/gen1recomp.version"; echo old > "$G1/Gen1recomp.sh"; run gen1recomp-refresh
	is "$G1/Gen1recomp.sh" new || fail "$PLAT: Gen1Recomp launcher not refreshed"
	is "$STATE/gen1recomp.version" v9 || fail "$PLAT: the game's version record was changed"
	[ "$(swaps)" = 0 ] || fail "$PLAT: old swap files kept"
	card g1-cut; echo v9 > "$STATE/gen1recomp.version"; echo old > "$G1/Gen1recomp.sh"; CP_FAILS=.nxtmp; run gen1recomp-refresh
	is "$G1/Gen1recomp.sh" old || fail "$PLAT: a failed copy cost the Gen1Recomp launcher"
	[ "$(ls -A "$G1")" = Gen1recomp.sh ] || fail "$PLAT: a failed launcher copy left its temp file"
	card g1-gone; echo v9 > "$STATE/gen1recomp.version"; run gen1recomp-refresh
	[ ! -e "$G1/Gen1recomp.sh" ] && [ "$(swaps)" = 3 ] || fail "$PLAT: Gen1Recomp without a launcher was touched"
	card g1-user; echo old > "$G1/Gen1recomp.sh"; run gen1recomp-refresh
	is "$G1/Gen1recomp.sh" old && [ "$(swaps)" = 3 ] || fail "$PLAT: a launcher without a version record was touched"
done
[ "$FAIL" = 0 ] && echo "PASS: update-xtras-refresh" || exit 1
