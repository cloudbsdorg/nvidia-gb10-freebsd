#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# kernel_patches_platform_test.sh - the platform quirk registry of
# kernel-patches/, on a made-up platform, in userland.
#
# The series carries its own ATF tests (tests/sys/platformquirks).  The
# framework tests there register a made-up platform ("Fixture Board") through
# the real linker sets and match it independently of the Ampere Altra rows:
# that is the check that a second platform needs one directory of its own and
# no change in the framework.  This test builds those tests from the series
# and runs every case.
#
#   (a) the files the series creates are extracted (the changes to files the
#       series does not create need a FreeBSD tree and are left out);
#   (b) the framework (sys/dev/platform_quirks, sys/sys/platform_quirks.h)
#       names no platform;
#   (c) the fixture platform of the tests is a directory of its own
#       (tests/sys/platformquirks/fixtures) and the framework tests do not
#       include a file of the Altra;
#   (d) every test of tests/sys/platformquirks builds with the base compiler
#       and the ATF C library, and every case of it passes.
#
# Without cc or the ATF C library (libprivateatf-c) the test skips (exit 77,
# "skip" line); it is on the test_skips list of scripts/make.sh.
#
# Scratch files go under an mktemp(1) directory in
# ${GB10_WORK:-<checkout>/work}/tmp, removed on exit; never /tmp.

set -u
LC_ALL=C
export LC_ALL

repo=$(cd -- "$(dirname -- "$0")/.." && pwd) || exit 1
kp=$repo/kernel-patches
fails=0
ok() { printf 'ok    %s\n' "$*"; }
bad() { printf 'FAIL  %s\n' "$*"; fails=$((fails + 1)); }

command -v cc > /dev/null 2>&1 || { echo "skip: no cc"; exit 77; }
[ -f /usr/include/atf-c.h ] || { echo "skip: no atf-c.h"; exit 77; }
ATFLIB=
for l in privateatf-c atf-c; do
	for d in /usr/lib /usr/local/lib; do
		ls "$d"/lib$l.so* > /dev/null 2>&1 && { ATFLIB=$l; break 2; }
	done
done
[ -n "$ATFLIB" ] || { echo "skip: no ATF C library"; exit 77; }

base=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}/tmp
mkdir -p -- "$base" || exit 1
t=$(mktemp -d "$base/kernel_patches_platform.XXXXXX") || exit 1
trap 'rm -rf -- "$t"' EXIT
tree=$t/tree
mkdir -p "$tree"

# (a) For each patch in series order keep the file sections of the files that
# a patch of the series created (a section whose "--- a/path" names a file the
# series does not create changes a FreeBSD file that is not here), and apply
# them.
: > "$t/created"
for p in $(sed -e 's/#.*//' -e '/^[[:space:]]*$/d' "$kp/series"); do
	awk -v created="$t/created" '
	BEGIN { while ((getline l < created) > 0) have[l] = 1; close(created) }
	/^diff --git / { keep = 0; hdr = $0; next }
	/^--- \/dev\/null/ { isnew = 1; next }
	/^--- a\// { f = substr($2, 3); keep = (f in have); isnew = 0; if (keep) print hdr; if (keep) print; next }
	/^\+\+\+ b\// {
		f = substr($2, 3)
		if (isnew) { keep = 1; have[f] = 1; print f >> created; print hdr; print "--- /dev/null" }
		if (keep) print
		isnew = 0; next
	}
	keep { print }
	' "$kp/$p" > "$t/part.diff"
	if [ -s "$t/part.diff" ]; then
		if patch -d "$tree" -p1 -s -f -r - -V none < "$t/part.diff" > "$t/patch.out" 2>&1; then :
		else bad "$p: the files it creates do not apply: $(head -n 3 "$t/patch.out" | tr '\n' ' ')"; fi
	fi
done
n=$(find "$tree" -type f | wc -l | tr -d ' ')
[ "$n" -gt 20 ] && ok "extracted $n files the series creates" || bad "only $n files extracted"

# (b)
hits=$(grep -rliE 'altra|ampere' "$tree/sys/dev/platform_quirks" "$tree/sys/sys/platform_quirks.h" 2> /dev/null)
[ -z "$hits" ] && ok "the framework names no platform" || bad "the framework names a platform in: $hits"

# (c)
fx=$tree/tests/sys/platformquirks/fixtures
if [ -f "$fx/fixture_platform.c" ] && [ -f "$fx/fixture_quirks.c" ]; then
	ok "the fixture platform is its own directory of the framework tests"
else
	bad "no fixture platform under tests/sys/platformquirks/fixtures"
fi
if grep -rliE 'ampere/altra|altra_platform' "$tree"/tests/sys/platformquirks/*.c "$tree"/tests/sys/platformquirks/*.h > "$t/altrainc" 2>/dev/null; then
	bad "a framework test includes the Altra: $(cat "$t/altrainc")"
else
	ok "the framework tests do not include a file of the Altra"
fi
if grep -qE 'DATA_SET|PLATFORM_ENTRY|PLATFORM_QUIRK_ENTRY' "$fx/fixture_platform.c" "$fx/fixture_quirks.c"; then
	ok "the fixture platform registers through the real macros"
else
	bad "the fixture platform does not register through PLATFORM_ENTRY"
fi

# (d) Three tests include a file that the test Makefile generates from the
# kernel sources (extract_kernel.sh); the Makefile of the series makes them.
td=$tree/tests/sys/platformquirks
sh_src="$tree"
if (cd "$td" && make SRCTOP="$sh_src" knob_extract.inc lookup_extract.inc memory_extract.inc) > "$t/gen.out" 2>&1; then
	ok "the generated includes of the tests are made by the Makefile of the series"
else
	bad "the Makefile of the series does not make the test includes: $(tail -n 3 "$t/gen.out" | tr '\n' ' ')"
fi
total=0
passed=0
for src in "$td"/*_test.c; do
	b=$(basename "$src" .c)
	if ! cc -O1 -I"$tree/tests/sys/shim" -idirafter "$tree/sys" -std=gnu17 \
	    -I"$td" -o "$t/$b" "$src" "$fx/fixture_platform.c" "$fx/fixture_quirks.c" \
	    -l"$ATFLIB" -lpthread > "$t/$b.cc" 2>&1; then
		bad "$b does not build: $(head -n 2 "$t/$b.cc" | tr '\n' ' ')"
		continue
	fi
	cases=$("$t/$b" -l 2> /dev/null | sed -n 's/^ident: *//p')
	[ -n "$cases" ] || { bad "$b lists no cases"; continue; }
	for c in $cases; do
		total=$((total + 1))
		if (cd "$t" && "$t/$b" "$c" > "$t/$b.$c.out" 2>&1); then passed=$((passed + 1))
		else bad "$b:$c fails: $(tail -n 2 "$t/$b.$c.out" | tr '\n' ' ')"; fi
	done
done
[ "$total" -gt 0 ] && [ "$passed" = "$total" ] &&
    ok "the registry tests on the made-up platform: $passed cases pass" ||
    bad "the registry tests: $passed of $total cases pass"

printf 'kernel_patches_platform_test: %s failed\n' "$fails"
[ "$fails" = 0 ]
