#!/usr/bin/env bash
# Host test for scripts/release-checks.sh with a stand-in gh: every required CI job
# must be green, and the names must be ci.yaml's.
set -euo pipefail
cd "$(dirname "$0")/../.."
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }
command -v jq >/dev/null || { echo "SKIP: release-checks (no jq)"; exit 0; }
# answers like the API: the runs of check_name, through the filter it is given
cat > "$TMP/gh" <<'GH'
#!/bin/sh
while [ $# -gt 0 ]; do
	case "$1" in
	check_name=*) NAME=${1#check_name=} ;;
	--jq) FILTER=$2; shift ;;
	esac
	shift
done
jq --arg n "$NAME" '{check_runs: map(select(.name == $n))}' "$RUNS_FILE" | jq -r "$FILTER"
GH
chmod +x "$TMP/gh"
run() { PATH="$TMP:$PATH" RUNS_FILE="$TMP/runs" GITHUB_REPOSITORY=o/r GITHUB_SHA=abc sh scripts/release-checks.sh > "$TMP/out" 2>&1; }
runs() { # result of Host tests, its app, start time; the other jobs are green
	jq -n --arg r "$1" --arg app "${2:-github-actions}" --arg at "${3:-2027-01-02}" '
		def job($n; $r; $app; $at): {name: $n, app: {slug: $app}, started_at: $at}
			+ if $r == "in_progress" then {status: $r, conclusion: null} else {status: "completed", conclusion: $r} end;
		[job("clang-format", "Device build (tg5040)", "Device build (tg5050)"; "success"; "github-actions"; "2027-01-02"),
		 job("Host tests"; $r; $app; $at)]' > "$TMP/runs"
}
add() { # an earlier run of Host tests
	jq --arg r "$1" '. + [{name: "Host tests", app: {slug: "github-actions"}, started_at: "2027-01-01", status: "completed", conclusion: $r}]' \
		"$TMP/runs" > "$TMP/runs2"; mv "$TMP/runs2" "$TMP/runs"
}

runs success; run || { cat "$TMP/out" >&2; fail "green CI refused"; }
for bad in failure cancelled in_progress; do
	runs $bad; ! run || fail "Host tests=$bad accepted"
	grep -q "Host tests.*$bad" "$TMP/out" || fail "$bad: the job is not named"
done
runs success; add failure; run || fail "an older failure hid the newer success"
runs failure; add success; ! run || fail "an older success hid the newer failure"
runs success other-app; ! run || fail "another app's check was accepted"
echo '[]' > "$TMP/runs"; ! run || fail "no CI result was accepted"
grep -q 'no result' "$TMP/out" || fail "no result: not said"
printf '#!/bin/sh\nexit 1\n' > "$TMP/gh"; ! run || fail "a failed query was accepted"

for name in clang-format "Host tests" 'Device build (${{ matrix.platform }})'; do
	grep -qF "    name: $name" .github/workflows/ci.yaml || fail "ci.yaml has no job '$name'"
done
[ "$FAIL" = 0 ] && echo "PASS: release-checks" || exit 1
