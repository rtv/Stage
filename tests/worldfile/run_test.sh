#!/bin/sh
# Run one world file parser test.
# usage: run_test.sh <stage binary> <test.world>
#
# Each test file sets "test 1", which makes stage parse the file, dump
# what it parsed, and exit without simulating. The expected outcome is
# written at the bottom of the file in "##" comments:
#
#   * A valid file lists the expected parse between "## begin entities"
#     and "## end properties". stage must exit 0 and print the same lines.
#   * A file with a deliberate error has one or more lines
#       ## stage error : <message>
#     stage must exit non-zero and its output must contain each <message>.
#     (The 2002 files wrote "## stage error : worldfile.cc : <message>";
#     the "worldfile.cc : " is ignored.)
#   * Either kind may also list warnings that must be printed:
#       ## stage warning : <message>

stage=$1
world=$2
dir=$(dirname "$world")
name=$(basename "$world")
tmp=${TMPDIR:-/tmp}/stage-wftest.$$
trap 'rm -f "$tmp".*' EXIT

block() { sed -n '/^## begin entities$/,/^## end properties$/p' "$1"; }

cd "$dir" || exit 1
"$stage" -g "$name" > "$tmp.out" 2>&1
status=$?
# Messages, without the "##" dump lines: the token dump echoes the test
# file's own comments, which would otherwise match the expectations.
grep -v '^##' "$tmp.out" | sed 's/\x1b\[[0-9;]*m//g' > "$tmp.messages"

if grep -q '^## begin entities$' "$name"; then
  if [ $status -ne 0 ]; then
    echo "FAIL $name: expected exit 0, got $status"; cat "$tmp.out"; exit 1
  fi
  block "$name" > "$tmp.expected"
  block "$tmp.out" > "$tmp.actual"
  if ! diff -u "$tmp.expected" "$tmp.actual"; then
    echo "FAIL $name: parsed entities/properties differ from expected (- expected, + actual)"; exit 1
  fi
else
  sed -n 's/^## stage error : \(worldfile\.cc : \)\{0,1\}//p' "$name" > "$tmp.errors"
  if [ ! -s "$tmp.errors" ]; then
    echo "FAIL $name: no expected result found in the file"; exit 1
  fi
  if [ $status -eq 0 ]; then
    echo "FAIL $name: expected an error exit, got 0"; cat "$tmp.out"; exit 1
  fi
  while IFS= read -r expected; do
    if ! grep -qF "$expected" "$tmp.messages"; then
      echo "FAIL $name: expected error message not found: $expected"; cat "$tmp.out"; exit 1
    fi
  done < "$tmp.errors"
fi
# every expected warning must appear in the output
sed -n 's/^## stage warning : //p' "$name" > "$tmp.warnings"
while IFS= read -r warning; do
  if ! grep -qF "$warning" "$tmp.messages"; then
    echo "FAIL $name: expected warning not found: $warning"; cat "$tmp.out"; exit 1
  fi
done < "$tmp.warnings"
echo "PASS $name"
