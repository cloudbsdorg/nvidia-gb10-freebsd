#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# check-be.sh in a repository that has no commit yet (a scratch copy of the tree): the commit it must compare
# with does not exist, so it says so and ends with its own status 2, instead of a long list of failed
# comparisons; with the test hooks it takes the tree as an archive (no commit to compare with), as it does for a
# tree that has no git directory.
#   TMPDIR  an existing scratch directory
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
: "${TMPDIR:?set TMPDIR to the scratch directory}"
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
W=$(mktemp -d "$TMPDIR/check-be-nohistory.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
NO_COMMIT_TEXT='has no commit to compare with'

mkdir -p "$W/repo/tests"
cp -R "$HERE" "$W/repo/tests/native-tools-testboot"
git -C "$W/repo" init -q || exit 99
: > "$W/hashes"
mkdir -p "$W/clone"

env -u GB10_TEST_HOOKS sh "$W/repo/tests/native-tools-testboot/check-be.sh" -U -m "$W/clone" -s "$W/hashes" > "$W/out" 2>&1
rc=$?
[ "$rc" -eq 2 ] && grep -q "$NO_COMMIT_TEXT" "$W/out" && ok "a repository with no commit: said so, status 2" || bad "a repository with no commit: rc=$rc: $(head -2 "$W/out")"

GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$W/repo/tests/native-tools-testboot/check-be.sh" -U -m "$W/clone" -s "$W/hashes" > "$W/out2" 2>&1
grep -q "$NO_COMMIT_TEXT" "$W/out2" && bad "with the test hooks the missing commit is still an error" || ok "with the test hooks the tree is taken as an archive"
grep -q 'no git metadata' "$W/out2" && ok "and the run says so" || bad "the run does not say it has no git metadata: $(head -2 "$W/out2")"

printf '\ncheck_be_nohistory_test: %d ok, %d FAILED\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
