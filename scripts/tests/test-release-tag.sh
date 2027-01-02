#!/usr/bin/env bash
# Host test for scripts/release-tag.sh: a version number is never used for two
# different builds, whatever was re-run.
set -euo pipefail
cd "$(dirname "$0")/../.."
RT="$PWD/scripts/release-tag.sh"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

git init -q --bare "$TMP/origin"; git init -q "$TMP/r"; cd "$TMP/r"; git remote add origin "$TMP/origin"
commit() { git -c user.name=t -c user.email=t@t commit -q --allow-empty -m "$1"; }
next() { # expected (empty = refused), type, what
	GOT=$(sh "$RT" next "$2" 2>/dev/null) || GOT=
	[ "$GOT" = "$1" ] || fail "$3: got '$GOT', expected '$1'"
}
push() { sh "$RT" push "$1" >/dev/null 2>&1; }

commit a; next "" patch "no tags"
git tag v2.5.1; next "" patch "commit already released"
commit b; next v2.5.2 patch patch; next v2.6.0 minor minor; next v3.0.0 major major; next "" other "unknown type"

push v2.5.2 || fail "first push failed"
[ "$(git -C "$TMP/origin" rev-parse v2.5.2)" = "$(git rev-parse HEAD)" ] || fail "tag not pushed"
push v2.5.2 || fail "re-run failed jobs: same commit refused"
next "" patch "re-run all jobs after the tag push"

commit c
if push v2.5.2; then fail "a tag on another commit was accepted"; fi
[ "$(git rev-parse v2.5.2)" != "$(git rev-parse HEAD)" ] || fail "the tag moved"
next v2.5.3 patch "next commit"
git tag test-build; git tag v2.6.0-beta1; next v2.5.3 patch "tags that are no versions"
git tag v2.5.10 HEAD~1; next v2.5.11 patch "v2.5.10 is above v2.5.2"
# a run of an older commit, started again after a newer release
git checkout -q --detach HEAD~2; commit old-run
next "" patch "older commit than the last release"
if push v2.6.0; then fail "an older commit got a higher version"; fi
[ "$FAIL" = 0 ] && echo "PASS: release-tag" || exit 1
