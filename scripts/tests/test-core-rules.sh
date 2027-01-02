#!/usr/bin/env bash
# Host test for workspace/all/cores/Makefile with a small core: nothing is rebuilt
# without a reason, a changed platform patch stops the build, and after a pin moved the
# license names the new commit.
set -euo pipefail
cd "$(dirname "$0")/../.."
MAKE=make; command -v gmake > /dev/null && MAKE=gmake
if [ "$($MAKE -v | sed -n '1s/.* //p' | cut -d. -f1)" -lt 4 ]; then echo "SKIP: core-rules (needs GNU make 4)"; exit 0; fi
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

U="$TMP/up"; C="$TMP/workspace/tg0/cores"
mkdir -p "$U" "$C/patches" "$TMP/workspace/all"
cp -R workspace/all/cores "$TMP/workspace/all/" 2>/dev/null
git -C "$U" init -q
commit() { git -C "$U" add -A; git -C "$U" -c user.name=t -c user.email=t@t commit -qm "$1"; git -C "$U" rev-parse HEAD; }
printf 'foo_libretro.so: foo.c\n\tcp foo.c $@\n' > "$U/Makefile"; echo one > "$U/foo.c"; echo license > "$U/LICENSE"
H1=$(commit one)
printf -- '--- a/foo.c\n+++ b/foo.c\n@@ -1 +1,2 @@\n one\n+patched\n' > "$C/patches/foo.patch"
pin() { printf 'CORES = foo\nfoo_REPO = %s\nfoo_HASH = %s\nfoo_MAKE = make\ninclude ../../all/cores/Makefile\n' "$U" "$1" > "$C/Makefile"; }
mk() { "$MAKE" -C "$C" PLATFORM=tg0 > "$TMP/out" 2>&1; }

pin "$H1"; mk || { cat "$TMP/out" >&2; fail "build failed"; }
[ "$(cat "$C/output/foo_libretro.so")" = "$(printf 'one\npatched')" ] || fail "platform patch not applied"
grep -q "Commit: $H1" "$C/output/licenses/foo.txt" || fail "license without the commit"
mk || fail "second build failed"
! grep -q 'cp foo.c\|core-license' "$TMP/out" || { cat "$TMP/out" >&2; fail "rebuilt without a change"; }

sleep 1; touch "$C/patches/foo.patch"; mk || fail "a touched patch stopped the build"
! grep -q 'cp foo.c' "$TMP/out" || fail "a touched patch rebuilt the core"
sed -i.bak 's/patched/changed/' "$C/patches/foo.patch"; rm "$C/patches/foo.patch.bak"
! mk || fail "a changed platform patch was accepted"
rm -rf "$C/src/foo"; mk || fail "fresh checkout failed"
grep -q changed "$C/output/foo_libretro.so" || fail "the changed patch is not in the core"

mv "$C/patches/foo.patch" "$TMP/"; ! mk || fail "a removed patch was accepted"
mv "$TMP/foo.patch" "$C/patches/"; mk || fail "the patch put back was refused"

echo more > "$U/new"; H2=$(commit two); pin "$H2"
! mk || fail "a checkout at the old pin was accepted"
sleep 1; rm -rf "$C/src/foo"; mk || { cat "$TMP/out" >&2; fail "build at the new pin failed"; }
grep -q "Commit: $H2" "$C/output/licenses/foo.txt" || fail "the license names the old commit"
[ "$FAIL" = 0 ] && echo "PASS: core-rules" || exit 1
