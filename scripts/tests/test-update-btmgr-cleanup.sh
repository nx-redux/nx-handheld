#!/usr/bin/env bash
# Host test for each platform's post-update script (workspace/<plat>/install/
# update.sh, shipped as .system/bin/install.sh and run by <plat>.sh right
# after a MinUI.zip install): it must delete what the bluez upgrade pakz
# used to leave in the card root - the btmgr_<date> stock-stack backup
# (.tar on Smart Pro S, a tar.gz named .zip on tg5040) and the unpacked
# .update_bluez/ payload - and must not touch anything else. The same run covers
# the other one-time clean-ups: the temp folder of a cut Xtras install, the
# platform's Emulator Options lists and, on tg5040, the stock services.
#
# Runs the real script under busybox sh in a container with a fake
# /mnt/SDCARD (no /etc/version there, so the firmware gate is skipped).
# Needs docker.
set -euo pipefail
cd "$(dirname "$0")/../.."

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

cat > "$TMP/run.sh" <<'EOF'
#!/bin/sh
set -e
EXT="$1"; PLAT="$2"
fail() { echo "FAIL ($EXT): $*"; exit 1; }
SD=/mnt/SDCARD
mkdir -p $SD
rm -f /etc/version
: > $SD/btmgr_19700331_123737.$EXT
: > $SD/btmgr_20260912_081500.$EXT
: > $SD/btmgr_notes.txt            # not a backup: must survive
: > "$SD/my btmgr_1.$EXT"          # prefix must anchor at the name start
mkdir -p $SD/.update_bluez/usr/bin && : > $SD/.update_bluez/usr/bin/bluetoothd
mkdir -p $SD/.extras_tmp/x && : > $SD/.extras_tmp/x/part
for p in tg5040 tg5050; do
	mkdir -p $SD/.userdata/$p/GB-gambatte
	: > $SD/.userdata/$p/GB-gambatte/options.json
	: > $SD/.userdata/$p/GB-gambatte/minarch.cfg
done
printf 'before\n/usr/sbin/pic2fb /etc/splash.png\nafter\n' > /etc/init.d/runtrimui
: > /etc/LedControl
for s in lcservice sshd; do printf '#!/bin/sh\necho "$0 $1" >> /tmp/services\n' > /etc/init.d/$s; chmod +x /etc/init.d/$s; done
mkdir -p $SD/Saves && : > $SD/Saves/keep.srm

sh /update.sh > /tmp/out.txt 2>&1 || fail "update.sh exited non-zero: $(cat /tmp/out.txt)"

[ ! -e $SD/btmgr_19700331_123737.$EXT ] || fail "old bluez backup still present"
[ ! -e $SD/btmgr_20260912_081500.$EXT ] || fail "second backup still present"
[ ! -e $SD/.update_bluez ] || fail "unpacked .update_bluez payload still present"
[ -e $SD/btmgr_notes.txt ] || fail "unrelated btmgr_ file was deleted"
[ -e "$SD/my btmgr_1.$EXT" ] || fail "file merely containing btmgr_ was deleted"
[ ! -e $SD/.extras_tmp ] || fail "temp folder of a cut Xtras install still present"
[ ! -e $SD/.userdata/$PLAT/GB-gambatte/options.json ] || fail "old option list still present"
[ -e $SD/.userdata/$PLAT/GB-gambatte/minarch.cfg ] || fail "settings beside the option list deleted"
[ "$(ls $SD/.userdata/*/GB-gambatte/options.json | wc -l)" = 1 ] || fail "the other platform's option list touched"
if [ "$PLAT" = tg5040 ]; then
	[ "$(cat /etc/init.d/runtrimui)" = "$(printf 'before\nafter')" ] || fail "splash line not removed alone"
	[ ! -e /etc/LedControl ] && [ ! -e /etc/init.d/lcservice ] || fail "old LED daemon still present"
	[ "$(cat /tmp/services)" = "$(printf '/etc/init.d/lcservice disable\n/etc/init.d/sshd disable')" ] || fail "services not disabled: $(cat /tmp/services)"
fi
[ -e $SD/Saves/keep.srm ] || fail "user data touched"
echo "PASS ($EXT): stale bluez leftovers removed, everything else kept"
EOF

for PLAT_EXT in tg5040:zip tg5050:tar; do
	PLAT="${PLAT_EXT%%:*}"
	cp "workspace/$PLAT/install/update.sh" "$TMP/update-$PLAT.sh"
	docker run --rm -v "$TMP/update-$PLAT.sh:/update.sh:ro" -v "$TMP/run.sh:/run.sh:ro" \
		alpine:3.19 sh /run.sh "${PLAT_EXT##*:}" "$PLAT"
done
