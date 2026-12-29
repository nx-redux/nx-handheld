#!/bin/sh
# NX Redux port fix for PortMaster's Moonlight New (moonlightnew.zip), sourced
# by ports_launch.sh (see run_port_fixes there) with the launcher's ROM_PATH
# and PORTS_DIR set.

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

# Its Love2D launcher runs moonlight (pair, list) with LD_LIBRARY_PATH replaced
# by "moonlight/libs:/usr/lib/compat", where muOS and Knulli keep the ffmpeg 58
# it links against. Here that ffmpeg is PortMaster's lib/, on the inherited
# path the launcher dropped, so pairing failed with "libavcodec.so.58: cannot
# open shared object file". Keep the inherited path after theirs (the line goes
# through sh, which expands it). Re-applied each launch: an update restores it.
moonlight_new_pre() {
    local lua="$PORTS_DIR/moonlightnew/gui/main.lua"
    [ -f "$lua" ] || return 0
    grep -q 'moonlight/libs:/usr/lib/compat %s' "$lua" || return 0
    nx_edit "$lua" sed 's|moonlight/libs:/usr/lib/compat %s|moonlight/libs:/usr/lib/compat:$LD_LIBRARY_PATH %s|'
}
