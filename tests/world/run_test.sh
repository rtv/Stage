#!/bin/sh
# Run stage on one world file and check how it exits and what it prints.
# usage: run_test.sh <stage binary> <test.world>
#
# The world file says what to expect in comments:
#   # expect-exit: <status>        (default 0)
#   # expect-output: <text>        each must appear in stage's output
#   # expect-no-output: <text>     each must not appear
# stage runs without a GUI for 0.1 simulated seconds, from the file's
# directory, with STAGEPATH set to find the example controllers.

stage=$1
world=$2
# rgb.txt (colour names) is in assets/; controllers are next to the binary
src=$(cd "$(dirname "$0")/../.." && pwd)
build=$(cd "$(dirname "$stage")/.." && pwd)
STAGEPATH="$src/assets:$build/examples/ctrl:$build/worlds/benchmark${STAGEPATH:+:$STAGEPATH}"
export STAGEPATH
dir=$(dirname "$world")
name=$(basename "$world")
tmp=${TMPDIR:-/tmp}/stage-wtest.$$
trap 'rm -f "$tmp".*' EXIT

cd "$dir" || exit 1
"$stage" -g -s 1 -q 0.1 "$name" > "$tmp.out" 2>&1
status=$?
# strip colour codes so expectations can be plain text
sed 's/\x1b\[[0-9;]*m//g' "$tmp.out" > "$tmp.plain"

fail() { echo "FAIL $name: $1"; cat "$tmp.plain"; exit 1; }

want=$(sed -n 's/^# expect-exit: *//p' "$name")
[ "$status" -eq "${want:-0}" ] || fail "expected exit ${want:-0}, got $status"

sed -n 's/^# expect-output: //p' "$name" > "$tmp.want"
while IFS= read -r text; do
  grep -qF "$text" "$tmp.plain" || fail "expected output not found: $text"
done < "$tmp.want"

sed -n 's/^# expect-no-output: //p' "$name" > "$tmp.notwant"
while IFS= read -r text; do
  grep -qF "$text" "$tmp.plain" && fail "unexpected output found: $text"
done < "$tmp.notwant"

echo "PASS $name"
