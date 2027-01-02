#!/bin/sh
# Fails unless CI passed on the commit a release is made from. Needs gh with GH_TOKEN
# (checks: read), GITHUB_REPOSITORY and GITHUB_SHA. The names are the jobs of ci.yaml.
set -eu

# The newest run of one job. Asked by name: a release run adds about 80 checks of its own.
result() {
	gh api -X GET "repos/$GITHUB_REPOSITORY/commits/$GITHUB_SHA/check-runs" -f check_name="$1" -F per_page=100 --jq \
		'[.check_runs[] | select(.app.slug == "github-actions")] | max_by(.started_at) | .conclusion // .status // "no result"'
}

FAIL=0
while IFS= read -r NAME; do
	RESULT=$(result "$NAME")
	[ "$RESULT" = success ] && continue
	echo "error: '$NAME' on $GITHUB_SHA: $RESULT" >&2
	FAIL=1
done <<'NAMES'
clang-format
Host tests
Device build (tg5040)
Device build (tg5050)
NAMES
if [ "$FAIL" = 1 ]; then
	echo "error: a release needs green CI; run the CI workflow on main again, then start the release" >&2
	exit 1
fi
echo "CI passed on $GITHUB_SHA"
