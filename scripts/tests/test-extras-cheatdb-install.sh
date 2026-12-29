#!/usr/bin/env bash
# Host test for the THIN cheatdb Xtras installer: it copies the pak payload
# into Tools/ and busts the list caches; it must NOT download or extract.
# shellcheck disable=SC2015,SC2016
set -u
FAILS=0
say()  { printf '%s\n' "$*"; }
pass() { say "PASS: $*"; }
fail() { say "FAIL: $*"; FAILS=$((FAILS+1)); }

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ENTRY="$ROOT/skeleton/SYSTEM/tg5050/paks/Tools/Xtras.pak/catalog/cheatdb"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT

# The thin installer requires BOTH payload files (launch.sh + cheatdb.elf).
# cheatdb.elf is a build artifact (not in git), so work from a temp copy of the
# catalog entry and seed a stub elf into its pak/; point CATALOG_DIR at the copy.
CDIR="$TMP/entry"
cp -R "$ENTRY" "$CDIR"
[ -f "$CDIR/pak/cheatdb.elf" ] || printf '#!/bin/sh\necho stub\n' > "$CDIR/pak/cheatdb.elf"

SD="$TMP/sd"
mkdir -p "$SD/.userdata/tg5050" "$SD/Cheats/GBA"
echo 'user cheat' > "$SD/Cheats/GBA/MyHomebrew.cht"
# seed the list caches so we can prove the install busts them
echo 'stale' > "$SD/.userdata/tg5050/emulist_cache.txt"
echo 'stale' > "$SD/.userdata/tg5050/romindex_cache.txt"
# seed a fake pack manifest + data so uninstall has something to remove
mkdir -p "$SD/.userdata/shared/xtras"
echo 'pack cheat' > "$SD/Cheats/GBA/Advance Wars (USA, Europe) (Code Breaker).cht"
printf '%s\n' "$SD/Cheats/GBA/Advance Wars (USA, Europe) (Code Breaker).cht" > "$SD/.userdata/shared/xtras/cheatdb.manifest"
# damaged lines: a save, a cheat-named file outside Cheats/, a path leaving it, a non-cheat inside it
mkdir -p "$SD/Saves/GBA"
touch "$SD/Saves/GBA/Game.sav" "$SD/Saves/GBA/Game.cht" "$SD/Cheats/GBA/notes.txt"
printf '%s\n' "$SD/Saves/GBA/Game.sav" "$SD/Saves/GBA/Game.cht" "$SD/Cheats/GBA/../../Saves/GBA/Game.cht" \
  "$SD/Cheats/GBA/notes.txt" >> "$SD/.userdata/shared/xtras/cheatdb.manifest"
echo '2026-09-14' > "$SD/.userdata/shared/xtras/cheatdb.db_lastmod"

run_install() {
  PLATFORM=tg5050 SDCARD_PATH="$SD" LOGS_PATH="$SD/.userdata/tg5050" \
  CATALOG_DIR="$CDIR" XTRAS_STATE_DIR="$SD/.userdata/shared/xtras" \
  bash "$CDIR/install.sh"
}
run_uninstall() {
  PLATFORM=tg5050 SDCARD_PATH="$SD" LOGS_PATH="$SD/.userdata/tg5050" \
  CATALOG_DIR="$CDIR" XTRAS_STATE_DIR="$SD/.userdata/shared/xtras" \
  bash "$CDIR/uninstall.sh"
}
PAK="$SD/Tools/Cheat Database.pak"

# ---- 1. thin install copies the pak, no download ----
if run_install > "$TMP/log1.txt" 2>&1; then pass "install exits 0"
else fail "install exited non-zero: $(tail -3 "$TMP/log1.txt")"; fi
[ -x "$PAK/launch.sh" ] && pass "pak launch.sh installed + executable" || fail "pak launch.sh missing"
[ -x "$PAK/cheatdb.elf" ] && pass "pak app installed + executable" || fail "pak app (cheatdb.elf) missing"
! grep -qi 'buildbot\|Downloading' "$TMP/log1.txt" && pass "install did not download" || fail "install attempted a download"
[ ! -e "$SD/.userdata/tg5050/emulist_cache.txt" ] && pass "emulist cache busted" || fail "emulist cache not busted"
[ ! -e "$SD/.userdata/tg5050/romindex_cache.txt" ] && pass "romindex cache busted" || fail "romindex cache not busted"
[ ! -f "$SD/.userdata/shared/xtras/cheatdb.version" ] && pass "install did not write the version marker (extras.c owns it)" || fail "install wrote the marker"

# extras.elf (not install.sh) writes the pak-code marker after a successful
# install; simulate it here so the uninstall has the marker to remove.
echo '2026-09-17' > "$SD/.userdata/shared/xtras/cheatdb.version"

# Enough files for several batches, with the names a shell trips over.
i=0
while [ $i -lt 1200 ]; do
  f="$SD/Cheats/GBA/It's a \"Game\" [$i] (é) \$HOME.cht"
  : > "$f"; printf '%s\n' "$f"; i=$((i + 1))
done >> "$SD/.userdata/shared/xtras/cheatdb.manifest"
mkdir -p "$SD/Cheats/FC"; : > "$SD/Cheats/FC/-rf.cht"
printf '%s\n' "$SD/Cheats/FC/-rf.cht" >> "$SD/.userdata/shared/xtras/cheatdb.manifest"
# The last line has no newline (a list cut short): its file goes too.
: > "$SD/Cheats/FC/last.cht"
printf '%s' "$SD/Cheats/FC/last.cht" >> "$SD/.userdata/shared/xtras/cheatdb.manifest"
mkdir -p "$SD/Cheats/EMPTY" # the user's own empty folder

# ---- 1b. files that can't be removed keep the list that names them ----
SHIM="$TMP/shim"; mkdir -p "$SHIM"
printf '#!/bin/sh\ncase "$*" in *.cht*) exit 1 ;; esac\nexec /bin/rm "$@"\n' > "$SHIM/rm"; chmod +x "$SHIM/rm"
if PATH="$SHIM:$PATH" run_uninstall > "$TMP/log1b.txt" 2>&1; then fail "failed removal reported as success"
else pass "failed removal exits non-zero"; fi
[ -s "$SD/.userdata/shared/xtras/cheatdb.manifest" ] && [ -f "$SD/.userdata/shared/xtras/cheatdb.version" ] && [ -d "$PAK" ] \
  && pass "failed removal keeps the manifest, the marker and the tool" || fail "failed removal lost the manifest, the marker or the tool"
grep -q '^ERROR: ' "$TMP/log1b.txt" && pass "failed removal says so" || fail "failed removal prints no ERROR line"

# ---- 2. uninstall removes pak + data, keeps hand-made ----
if run_uninstall > "$TMP/log2.txt" 2>&1; then pass "uninstall exits 0"
else fail "uninstall exited non-zero: $(tail -3 "$TMP/log2.txt")"; fi
[ ! -d "$PAK" ] && pass "uninstall removed the pak" || fail "pak still present"
[ ! -e "$SD/Cheats/GBA/Advance Wars (USA, Europe) (Code Breaker).cht" ] && pass "uninstall removed pack data" || fail "pack data left"
[ "$(find "$SD/Cheats" -name '*.cht' | wc -l | tr -d ' ')" = 1 ] && pass "uninstall removed every listed file" || fail "listed files left"
[ ! -e "$SD/Cheats/FC/last.cht" ] && pass "uninstall removes a last line without a newline" || fail "last line without a newline skipped"
[ ! -d "$SD/Cheats/FC" ] && [ -d "$SD/Cheats/EMPTY" ] && pass "uninstall removes emptied folders, not the user's" || fail "wrong folders removed"
[ "$(grep -c '^@[0-9]* Removing cheat data' "$TMP/log2.txt")" -ge 3 ] && pass "uninstall shows progress per batch" || fail "no progress while removing cheats"
[ "$(cat "$SD/Cheats/GBA/MyHomebrew.cht" 2>/dev/null)" = 'user cheat' ] && pass "uninstall kept hand-made cheat (content intact)" || fail "hand-made cheat removed or altered"
[ -e "$SD/Saves/GBA/Game.sav" ] && [ -e "$SD/Saves/GBA/Game.cht" ] && [ -e "$SD/Cheats/GBA/notes.txt" ] \
  && pass "uninstall ignores damaged manifest lines" || fail "uninstall removed a file that is not a cheat"
[ ! -e "$SD/.userdata/shared/xtras/cheatdb.manifest" ] && pass "uninstall removed manifest" || fail "manifest left"
[ ! -e "$SD/.userdata/shared/xtras/cheatdb.db_lastmod" ] && pass "uninstall removed db_lastmod" || fail "db_lastmod left"
[ ! -e "$SD/.userdata/shared/xtras/cheatdb.version" ] && pass "uninstall removed the pak-code marker (cheatdb.version)" || fail "cheatdb.version marker left"

say ""; if [ "$FAILS" -eq 0 ]; then say "ALL PASS"; exit 0; else say "$FAILS FAILURE(S)"; exit 1; fi
