#!/bin/sh
# Host-side test for the standalone N64.pak save import. Run from anywhere.
set -e
D=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/test_legacy_save.XXXXXX")
trap 'rm -rf "$T"' EXIT
mkdir "$T/saves"
cc -std=gnu99 -Wall -Wextra -Werror -I"$D/nx" "$D/nx/nx_legacy_save.c" "$D/tests/test_legacy_save.c" -o "$T/test"
"$T/test" "$T/saves"
