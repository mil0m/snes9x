#!/bin/bash
# tools/library/push.sh against a throwaway remote: commits a session's files, skips sync
# conflict copies, says when there's nothing new. Prints FAIL lines on failure.
set -u
here="$(cd "$(dirname "$0")/../.." && pwd)"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/push-test.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*"; status=1; }
status=0
git init -q --bare "$tmp/remote.git"
git clone -q "$tmp/remote.git" "$tmp/lib" 2>/dev/null
cd "$tmp/lib"
git config user.name tester; git config user.email tester@example.invalid
mkdir -p tools "GOOF TROOP [2bb368c4]/recipes"
cp "$here/tools/library/push.sh" tools/push.sh
printf '*.sync-conflict-*\n' > .gitignore
echo '{}' > "GOOF TROOP [2bb368c4]/calls.erik.json"
echo '{}' > "GOOF TROOP [2bb368c4]/recipes/moon.json"
echo '{}' > "GOOF TROOP [2bb368c4]/recipes/moon.sync-conflict-20261102-201512-ABCDEFG.json"
out=$(tools/push.sh 2>&1) || fail "push.sh failed: $out"
echo "$out" | grep -q "moon.sync-conflict" || fail "conflict copy not listed: $out"
echo "$out" | grep -q "^Pushed:" || fail "nothing pushed: $out"
msg=$(git --git-dir="$tmp/remote.git" log -1 --format=%s)
case "$msg" in "Session "*": GOOF TROOP") ;; *) fail "commit message: $msg" ;; esac
git --git-dir="$tmp/remote.git" ls-tree -r --name-only HEAD | grep -q sync-conflict && fail "conflict copy was pushed"
out=$(tools/push.sh 2>&1)
echo "$out" | grep -q "Nothing new" || fail "second run: $out"
# The other one pushed first: this one's session still goes, on top of it.
git clone -q "$tmp/remote.git" "$tmp/other" 2>/dev/null
(cd "$tmp/other" && git config user.name other && git config user.email other@example.invalid &&
    echo '{}' > theirs.json && git add -A && git commit -q -m theirs && git push -q)
echo '{}' > ours.json
out=$(tools/push.sh 2>&1) || fail "push after someone else's failed: $out"
files=$(git --git-dir="$tmp/remote.git" ls-tree -r --name-only HEAD)
case "$files" in *ours.json*theirs.json*) ;; *) fail "one side is missing: $files" ;; esac
# A commit left over from a run that couldn't push isn't "nothing new".
echo '{"a": 1}' > ours.json; git add -A; git commit -q -m "left over"
out=$(tools/push.sh 2>&1)
echo "$out" | grep -q "^Pushed:" || fail "a commit left over wasn't pushed: $out"
[ $status -eq 0 ] && echo "push_test: ok"
exit $status
