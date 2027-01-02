#!/bin/bash

show() {
	pushd "$1" >> /dev/null || return
	HASH=$(git rev-parse --short=8 HEAD)
	NAME=$(basename $PWD)
	DATE=$(git log -1 --pretty='%ad' --date=format:'%Y-%m-%d')
	REPO=$(git config --get remote.origin.url)
	REPO=$(sed -E "s,(^git@github.com:)|(^https?://github.com/)|(.git$)|(/$),,g" <<<"$REPO")
	popd >> /dev/null

	printf '\055 %-24s%-10s%-12s%s\n' $NAME $HASH $DATE $REPO
}
rule() {
	echo '----------------------------------------------------------------'	
}
tell() {
	echo $1
	rule
}

# From the pins: the release job gets the cores built and has no checkouts.
cores() {
	awk '
		$1 ~ /_HASH$/ && $2 == "=" { n = $1; sub(/_HASH$/, "", n); hash[n] = $3; order[++count] = n }
		$1 ~ /_REPO$/ && $2 == "=" { n = $1; sub(/_REPO$/, "", n); repo[n] = $3 }
		END {
			for (i = 1; i <= count; i++) {
				n = order[i]
				r = (n in repo) ? repo[n] : "https://github.com/libretro/" n
				sub(/^https?:\/\/github.com\//, "", r)
				sub(/(\.git|\/)$/, "", r)
				printf "- %-24s%-10s%-12s%s\n", n, substr(hash[n], 1, 8), "", r
			}
		}' ./workspace/all/cores/cores.mk
}

bump() {
	printf '\n'
}

{
	printf '%-26s%-10s%-12s%s\n' NEXTUI HASH DATE USER/REPO
	rule
	show ./
	bump
	
	tell TOOLCHAINS
	sed -n 's/^TOOLCHAIN_IMAGE_/- /p' ./toolchains.mk
	bump
	
	tell LIBRETRO
	show ./workspace/all/minarch/libretro-common
	bump

	tell UNZIP
	show ./workspace/tg5040/other/unzip60
	bump

	tell CORES
	cores
	bump

	tell CHECK
	echo https://github.com/USER/REPO/compare/HASH...HEAD
	bump
} | sed 's/\n/ /g'