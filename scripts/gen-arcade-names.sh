#!/bin/sh
# Regenerate the arcade display-name tables the launcher falls back to when a
# ROM has no map.txt alias (content_arcade.c ArcadeNames). One table per emulator
# tag, written to skeleton/SYSTEM/res/arcade/<TAG>.txt as
# "<zip stem>\t<title>[\t<qualifier>]" lines, sorted by stem. BIOS sets are written with a "." title so hide()
# drops them from game lists, the same way a "."-prefixed map.txt alias does.
# Titles are plain: trailing "(...)"/"[...]" groups (revision, region, date,
# cartridge id) are dropped and only the first of " / " alternate names kept,
# so "1942 (Revision B)" shows as "1942". The trailing bracket groups of the
# full description are kept as the qualifier ("(Revision B)"): clones that
# collapse to the same title in one folder are labelled by region, by the
# whole qualifier, or else by "<title> (<zip stem>)" (ArcadeNames_disambiguate,
# called from Directory_index's run disambiguation).
#
# The tables are committed rather than generated at build time: the FBNeo
# and Flycast core sources are only fetched when cores are compiled.
#
#   FBN.txt  FinalBurn Neo Arcade + Neo Geo DATs (ClrMame Pro XML), the core
#            pinned by fbneo_HASH in workspace/tg5040/cores/Makefile
#   DC.txt   Flycast's Naomi/Naomi 2/Atomiswave/System SP tables
#            (core/hw/naomi/naomi_roms.cpp Games[] and BIOS[]), the core
#            pinned by flycast_HASH in workspace/tg5040/cores/Makefile
#
# usage: scripts/gen-arcade-names.sh [fbneo_src_dir] [flycast_src_dir]
set -eu
cd "$(dirname "$0")/.."

FBNEO=${1:-workspace/tg5040/cores/src/fbneo}
FLYCAST=${2:-workspace/tg5040/cores/src/flycast}
OUT=skeleton/SYSTEM/res/arcade
export LC_ALL=C
# a failing awk or sort inside a pipeline must fail the run (not every
# /bin/sh has pipefail; the inputs check and the empty-output check below
# cover those)
(set -o pipefail) 2>/dev/null && set -o pipefail

FBN_ARCADE="$FBNEO/dats/FinalBurn Neo (ClrMame Pro XML, Arcade only).dat"
FBN_NEOGEO="$FBNEO/dats/FinalBurn Neo (ClrMame Pro XML, Neogeo only).dat"
NAOMI="$FLYCAST/core/hw/naomi/naomi_roms.cpp"
for f in "$FBN_ARCADE" "$FBN_NEOGEO" "$NAOMI"; do
	if [ ! -f "$f" ]; then
		echo "error: $f not found; fetch the core sources first (make build-core CORE=fbneo / flycast) or pass their paths" >&2
		exit 1
	fi
done

mkdir -p "$OUT"
# Tables are built beside the real ones and only moved into place once
# complete, so a failed run never leaves a committed table truncated.
TMP_FBN="$OUT/.FBN.txt.tmp"
TMP_DC="$OUT/.DC.txt.tmp"
trap 'rm -f "$TMP_FBN" "$TMP_DC"' EXIT

# "<stem>\t<title>" in, "<stem>\t<plain title>[\t<qualifier>]" out (see
# above); a title that would be stripped to nothing is kept whole
plain_titles() {
	awk -F '\t' -v OFS='\t' '
		# drop trailing bracket groups, nested ones included:
		# "Dragon Spirit (new version (DS3))" -> "Dragon Spirit"
		function strip_groups(t,    n, close_ch, depth, j, c) {
			for (;;) {
				sub(/[ \t]+$/, "", t)
				n = length(t)
				close_ch = substr(t, n, 1)
				if (close_ch != ")" && close_ch != "]")
					break
				depth = 0
				for (j = n; j > 0; j--) {
					c = substr(t, j, 1)
					if (c == ")" || c == "]")
						depth++
					else if ((c == "(" || c == "[") && --depth == 0)
						break
				}
				if (j <= 1)
					break # unbalanced, or the whole title is one group
				t = substr(t, 1, j - 1)
			}
			return t
		}
		{
			t = $2
			if (t != ".") {
				# the qualifier comes from the whole description, so
				# "A (Japan) / B (Japan)" keeps "(Japan)"
				full = $2
				sub(/[ \t]+$/, "", full)
				base = strip_groups(full)
				q = base == "" ? "" : substr(full, length(base) + 1)
				sub(/^[ \t]+/, "", q)
				i = index(t, " / ")
				if (i > 1)
					t = substr(t, 1, i - 1)
				t = strip_groups(t)
				if (t != "")
					$2 = t
				if (q != "")
					$2 = $2 "\t" q
			}
			print
		}
	'
}

# FBNeo: <game [isbios="yes"] name="stem" ...> followed by <description>
fbneo_dat() {
	awk '
		/<game / {
			name = $0
			sub(/.* name="/, "", name)
			sub(/".*/, "", name)
			bios = ($0 ~ /isbios="yes"/)
			next
		}
		/<description>/ && name != "" {
			d = $0
			sub(/.*<description>/, "", d)
			sub(/<\/description>.*/, "", d)
			gsub(/&lt;/, "<", d)
			gsub(/&gt;/, ">", d)
			gsub(/&quot;/, "\"", d)
			gsub(/&apos;/, "\047", d)
			gsub(/&amp;/, "\\&", d)
			print name "\t" (bios ? "." : d)
			name = ""
		}
	' "$1"
}

{
	fbneo_dat "$FBN_ARCADE"
	fbneo_dat "$FBN_NEOGEO"
} | plain_titles | sort -t "$(printf '\t')" -k1,1 -u >"$TMP_FBN"

# Flycast: each Games[] entry opens with "{", then the name, parent (string or
# nullptr) and description lines, with "//" comment lines interleaved; each
# BIOS[] entry opens with "{", then its name. Games[] ends with a { nullptr } sentinel, which the string match skips.
awk '
	BEGIN { field = -1 }
	/^const BIOS_t BIOS\[\]/ { section = "bios"; next }
	/^const Game Games\[\]/ { section = "games"; next }
	/^};/ { section = ""; next }
	section != "" && /^[ \t]*\{[ \t]*$/ { field = 0; name = ""; next }
	section != "" && field >= 0 {
		line = $0
		sub(/^[ \t]*/, "", line)
		sub(/[ \t]*\/\/.*$/, "", line) # MAME-style "// title" and "// FIXME" notes
		if (line == "")
			next
		field++
		if (field == 1) {
			if (line !~ /^"[^"]*",$/) { field = -1; next }
			name = substr(line, 2, length(line) - 3)
			if (section == "bios") { print name "\t."; field = -1 }
		} else if (field == 3) {
			if (line ~ /^"/) {
				d = line
				sub(/^"/, "", d)
				sub(/",?[ \t]*$/, "", d)
				gsub(/\\"/, "\"", d)
				print name "\t" d
			}
			field = -1
		}
	}
' "$NAOMI" | plain_titles | sort -t "$(printf '\t')" -k1,1 -u >"$TMP_DC"

# an empty table means the source format changed under the parsers
for f in "$TMP_FBN" "$TMP_DC"; do
	if [ ! -s "$f" ]; then
		echo "error: no entries parsed into $f; tables left unchanged" >&2
		exit 1
	fi
done
mv "$TMP_FBN" "$OUT/FBN.txt"
mv "$TMP_DC" "$OUT/DC.txt"

wc -l "$OUT/FBN.txt" "$OUT/DC.txt"
