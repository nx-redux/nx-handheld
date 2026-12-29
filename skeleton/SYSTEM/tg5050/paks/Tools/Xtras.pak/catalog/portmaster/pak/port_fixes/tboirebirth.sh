#!/bin/sh
# NX Redux port fix for PortMaster's The Binding of Isaac: Rebirth
# (tboirebirth.zip), sourced by ports_launch.sh (see run_port_fixes there)
# with the launcher's ROM_PATH set.

# The same helper as in ports_launch.sh. Repeated here because the copy of that
# launcher in Emus/PORTS.pak can be older than this file and lack it.
nx_edit() {
    local f="$1" new="${1%/*}/.nxtmp_${1##*/}" tmp="/tmp/nx_edit.$$" rc=0
    shift
    if ! "$@" "$f" | cat >"$tmp" || [ ! -s "$tmp" ]; then
        rc=1
    elif ! cmp -s "$tmp" "$f"; then
        cp -f "$tmp" "$new" && cmp -s "$tmp" "$new" && mv -f "$new" "$f" || rc=1
        [ "$rc" = 0 ] || rm -f "$new"
    fi
    rm -f "$tmp"
    [ "$rc" = 0 ] || echo "nx_edit: could not write $f, left as it was"
    return "$rc"
}

# The game lowercases the whole path when it reads its save files
# (persistentgamedata<n>.dat, gamestate<n>.dat) but writes them with the path
# as given. The port keeps them in $GAMEDIR/conf, under /mnt/SDCARD, so every
# read looked in /mnt/sdcard, found nothing, and each launch started with
# empty progress and no Continue (options.ini, read another way, kept
# working). Point the port's CONFDIR at an all-lowercase link in /tmp to the
# same folder. The edit lives in the port's script, so it keeps working
# between launches; a port update restores the script and this re-applies it.
tboirebirth_pre() {
    grep -q 'GAMEDIR=.*/ports/tboirebirth' "$ROM_PATH" 2>/dev/null || return 0
    grep -q '^CONFDIR="\$GAMEDIR/conf/"' "$ROM_PATH" || return 0
    nx_edit "$ROM_PATH" sed 's|^CONFDIR="\$GAMEDIR/conf/"|mkdir -p "$GAMEDIR/conf"; ln -sfn "$GAMEDIR/conf" /tmp/nx_tboirebirth_conf; CONFDIR="/tmp/nx_tboirebirth_conf/"  # NX Redux: the game lowercases its save path|'
}
