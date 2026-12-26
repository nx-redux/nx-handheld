#!/usr/bin/env bash
# Host test for the stock-launcher shim skeleton/BOOT/trimui/app/MainUI: it puts
# our start script in place of the stock one, copies .tmp_update to the card and
# starts the updater. Whatever fails, the device must keep a start script that
# leads back here. The script runs with its paths moved into a fake root, with
# cp, sync and poweroff stubbed.
set -euo pipefail
cd "$(dirname "$0")/../.."
APP="$PWD/skeleton/BOOT/trimui/app"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

STUBS="$TMP/stubs"; mkdir -p "$STUBS"
for cmd in sync poweroff; do
	printf '#!/bin/sh\necho %s >> "$R/calls"\n' "$cmd" > "$STUBS/$cmd"
done
# a file copy to a name ending in $CP_FAILS is cut short and fails; a folder copy
# with $FOLDER_COPY set writes only updater, then fails or kills the script (cut)
cat > "$STUBS/cp" <<EOF
#!/bin/sh
for dest; do :; done
if [ "\$1" = -rf ] && [ -n "\$FOLDER_COPY" ]; then
	[ ! -d "\$dest" ] || dest="\$dest/.tmp_update"
	mkdir -p "\$dest"; echo cut > "\$dest/updater"
	[ "\$FOLDER_COPY" = fail ] || kill -9 "\$PPID"
	exit 1
fi
case "\$dest" in *"\${CP_FAILS:-none}") echo cut > "\$dest"; exit 1 ;; esac
exec '$(command -v cp)' "\$@"
EOF
cat > "$STUBS/mv" <<EOF
#!/bin/sh
for dest; do :; done
case "\$dest" in *"\${MV_FAILS:-none}") exit 1 ;; esac
exec '$(command -v mv)' "\$@"
EOF
chmod +x "$STUBS"/*

device() { # name; sets R to a root with the stock script and an unpacked release
	R="$TMP/$1"; CP_FAILS=; FOLDER_COPY=; MV_FAILS=; SD="$R/mnt/SDCARD"; BIN="$R/usr/trimui/bin"
	mkdir -p "$SD/trimui/app/.tmp_update" "$BIN" "$R/etc"
	echo stock > "$BIN/runtrimui.sh"
	cp "$APP/runtrimui.sh" "$APP/main.sh" "$SD/trimui/app/"
	printf '#!/bin/sh\necho updater >> "$R/calls"\n' > "$SD/trimui/app/.tmp_update/updater"
	chmod +x "$SD/trimui/app/.tmp_update/updater"; echo new > "$SD/trimui/app/.tmp_update/tg5040.sh"
	sed -e "s#/mnt/SDCARD#$SD#g" -e "s#/usr/trimui#$R/usr/trimui#g" -e "s#/etc/main#$R/etc/main#g" \
		"$APP/MainUI" > "$SD/trimui/app/MainUI"
}
run() {
	{ R="$R" CP_FAILS="$CP_FAILS" FOLDER_COPY="$FOLDER_COPY" MV_FAILS="$MV_FAILS" PATH="$STUBS:$PATH" \
		sh "$SD/trimui/app/MainUI" >/dev/null 2>&1 || true; } 2>/dev/null
}
hooked() { cmp -s "$BIN/runtrimui.sh" "$APP/runtrimui.sh"; }
script() { cat "$BIN/$1" 2>/dev/null; }
# the updater ran, the installer removed itself, no staged copy or /etc/main stays
finished() {
	grep -qx updater "$R/calls" && [ ! -e "$SD/trimui" ] && [ -f "$SD/.tmp_update/updater" ] &&
		[ -f "$SD/.tmp_update/tg5040.sh" ] && [ ! -e "$SD/.tmp_update.copy" ] &&
		[ "$(tail -n 1 "$R/calls")" = poweroff ] && clean
}
clean() { [ -z "$(find "$BIN" -name '*.new')" ] && [ -z "$(ls -A "$R/etc")" ]; }
# nothing started, and the next start runs this installer again
retried() {
	! grep -qx updater "$R/calls" && [ -f "$SD/trimui/app/MainUI" ] && [ ! -e "$SD/.tmp_update/updater" ] &&
		[ ! -e "$SD/.tmp_update.copy" ] &&
		[ "$(tail -n 1 "$R/calls")" = poweroff ]
}

# first install
device first; run
hooked || fail "first install: our start script not in place"
[ "$(script runtrimui-original.sh)" = stock ] || fail "first install: stock script not backed up"
finished || fail "first install: not finished"

# a firmware update put a newer stock script back: it becomes the backup
device refresh; echo older > "$BIN/runtrimui-original.sh"; run
hooked || fail "stock script back: our start script not in place"
[ "$(script runtrimui-original.sh)" = stock ] || fail "stock script back: backup not retaken"
finished || fail "stock script back: not finished"

# already ours: neither script is written, and no /etc/main appears
device again; echo older > "$BIN/runtrimui-original.sh"
cp "$APP/runtrimui.sh" "$BIN/runtrimui.sh"; echo "# mine" >> "$BIN/runtrimui.sh"; run
grep -q "^# mine" "$BIN/runtrimui.sh" && [ "$(script runtrimui-original.sh)" = older ] || fail "already ours: a start script was rewritten"
finished || fail "already ours: not finished"

# ours without a backup: ours must not become its own fallback
device nobackup; cp "$APP/runtrimui.sh" "$BIN/runtrimui.sh"; run
hooked && [ ! -e "$BIN/runtrimui-original.sh" ] || fail "no backup: start scripts changed"
finished || fail "no backup: not finished"

# the backup or our script cannot be written: the stock script still starts
for f in runtrimui-original.sh runtrimui.sh; do
	device "fail-$f"; CP_FAILS="/usr/trimui/bin/$f.new"; run
	[ "$(script runtrimui.sh)" = stock ] || fail "failed write of $f: stock script lost"
	case "$(script runtrimui-original.sh)" in stock | '') ;; *) fail "failed write of $f: cut backup" ;; esac
	retried || fail "failed write of $f: not left for the next start"
done

# an older .tmp_update on the card is replaced whole
device replace; mkdir "$SD/.tmp_update"; echo old > "$SD/.tmp_update/stale"; echo old > "$SD/.tmp_update/tg5040.sh"; run
[ ! -e "$SD/.tmp_update/stale" ] && [ "$(cat "$SD/.tmp_update/tg5040.sh")" = new ] || fail "older .tmp_update not replaced whole"
finished || fail "older .tmp_update: not finished"

# .tmp_update cannot be copied, or not renamed into place
device fail-copy; FOLDER_COPY=fail; run
retried || fail "failed .tmp_update copy: not left for the next start"
device fail-rename; MV_FAILS="/.tmp_update"; run
retried || fail "failed .tmp_update rename: not left for the next start"

# a power cut while copying: no updater without its platform script, and the
# next start finishes the job
device cut-copy; FOLDER_COPY=cut; run
[ ! -e "$SD/.tmp_update/updater" ] && [ -f "$SD/trimui/app/MainUI" ] || fail "cut .tmp_update copy: an updater without its script is live"
FOLDER_COPY=; run
finished || fail "cut .tmp_update copy: the next start did not finish"

# trimuismart has /etc/main instead
device smart; rm "$BIN/runtrimui.sh"; echo stock > "$R/etc/main"; run
cmp -s "$R/etc/main" "$APP/main.sh" && [ "$(cat "$R/etc/main.original")" = stock ] || fail "smart: /etc/main not hooked"
grep -qx updater "$R/calls" || fail "smart: updater not started"

[ "$FAIL" = 0 ] && echo "PASS: boot-mainui" || exit 1
