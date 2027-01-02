#!/bin/sh
# The release workflow's version and tag steps.
#   release-tag.sh next <patch|minor|major>   prints the version after the highest vX.Y.Z tag
#   release-tag.sh push <tag>                 tags HEAD and pushes the tag
# Devices compare only the tag, so a version must never mean two different builds.
set -eu

versions() { # version tags only, newest first (git tag's options are passed on)
	git tag -l 'v[0-9]*' --sort=-v:refname "$@" | grep -Ex 'v[0-9]+\.[0-9]+\.[0-9]+' || true
}

LATEST=$(versions | head -n 1)
if [ -z "$LATEST" ]; then
	echo "error: no version tag found; the checkout needs the full history and its tags" >&2
	exit 1
fi
need_latest() { # an old run started again would give older code the highest version
	git merge-base --is-ancestor "$LATEST" HEAD && return
	echo "error: this commit does not contain $LATEST; start a new release from main" >&2
	exit 1
}

case "${1:-}" in
next)
	# "Re-run all jobs" after the tag was pushed comes here with the same commit
	DONE=$(versions --points-at HEAD | head -n 1)
	if [ -n "$DONE" ]; then
		echo "error: this commit is already tagged $DONE; to finish that release, use \"Re-run failed jobs\" on its run" >&2
		exit 1
	fi
	need_latest
	LATEST=${LATEST#v}
	MAJOR=${LATEST%%.*}
	PATCH=${LATEST##*.}
	MINOR=${LATEST#*.}
	MINOR=${MINOR%.*}
	case "${2:-}" in
	major) echo "v$((MAJOR + 1)).0.0" ;;
	minor) echo "v$MAJOR.$((MINOR + 1)).0" ;;
	patch) echo "v$MAJOR.$MINOR.$((PATCH + 1))" ;;
	*) echo "error: unknown release type '${2:-}'" >&2; exit 1 ;;
	esac
	;;
push)
	TAG=$2
	if HAVE=$(git rev-parse -q --verify "refs/tags/$TAG^{commit}"); then
		# "Re-run failed jobs" after a failed Release step finds its own tag
		if [ "$HAVE" != "$(git rev-parse HEAD)" ]; then
			echo "error: $TAG is already on another commit ($HAVE)" >&2
			exit 1
		fi
	else
		need_latest
		git tag "$TAG"
		git push origin "$TAG"
	fi
	;;
*)
	echo "usage: release-tag.sh next <patch|minor|major> | push <tag>" >&2
	exit 1
	;;
esac
