#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# fetch-qmd-headers_test.sh - scripts/fetch-qmd-headers.sh with a fake fetch(1),
# no network: (a) good pins and a fetch that fails unless it is given -4 (a host
# with a broken IPv6 route): the files arrive after one failed attempt and one
# attempt over IPv4, and the first attempt of each file is the plain one; (b) a
# fetch that always fails: the script fails and says which file; (c) a file whose
# sum is not the pin: it is removed and the script fails; (d) a file without the
# MIT notice: it is removed and the script fails; (e) a second run finds the
# files and fetches nothing.
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
: "${TMPDIR:?TMPDIR names the scratch directory}"
W=$(mktemp -d "$TMPDIR/fetch-qmd.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); echo "ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; }
mkdir -p "$W/served"
printf '/* Permission is hereby granted, free of charge, to any person */\nint a;\n' >"$W/served/qa.h"
printf '/* Permission is hereby granted, free of charge, to any person */\nint b;\n' >"$W/served/qb.h"
printf '/* no licence text here */\nint c;\n' >"$W/served/qc.h"
sa=$(sha256 -q "$W/served/qa.h")
sb=$(sha256 -q "$W/served/qb.h")
sc=$(sha256 -q "$W/served/qc.h")
pins() {	# pins FILE...: a SOURCES with the pins of the served files
	{
		echo "ogdoc_repo https://github.com/NVIDIA/open-gpu-doc"
		echo "ogdoc_commit 0123456789abcdef0123456789abcdef01234567"
		echo "ogdoc_qmd_dir classes/compute"
		for f in "$@"; do echo "ogdoc_sha256_$f $(sha256 -q "$W/served/$f")"; done
	} >"$W/SOURCES.$$"
}
# the fake: a download over IPv6 fails after its time, over IPv4 it works
cat >"$W/fetch" <<'FAKE'
#!/bin/sh
out= four=0 url=
while [ $# -gt 0 ]; do
	case $1 in
	-4) four=1 ;;
	-T) shift ;;
	-o) out=$2; shift ;;
	*) url=$1 ;;
	esac
	shift
done
echo "$four ${url##*/}" >>"$FAKE_LOG"
[ "$FAKE_MODE" = never ] && exit 1
[ "$FAKE_MODE" = v4only ] && [ "$four" -eq 0 ] && exit 1
cp "$FAKE_DIR/${url##*/}" "$out"
FAKE
chmod 755 "$W/fetch"
run() {	# run DEST: the script with the fake
	GB10_TEST_HOOKS=1 FETCH="$W/fetch" SOURCES_FILE="$W/SOURCES.$$" FAKE_DIR="$W/served" \
	    FAKE_LOG="$W/log" FAKE_MODE=$FAKE_MODE sh "$REPO/scripts/fetch-qmd-headers.sh" "$1" >"$W/out" 2>&1
}
mkdir -m 755 "$W/d1"
pins qa.h qb.h
: >"$W/log"
FAKE_MODE=v4only
run "$W/d1"; rc=$?
[ "$rc" -eq 0 ] && ok "(a) a fetch that fails without -4 still brings the files" || { bad "(a) rc=$rc"; sed -n 1,5p "$W/out"; }
[ "$(grep -c '^0 ' "$W/log")" -eq 2 ] && [ "$(grep -c '^1 ' "$W/log")" -eq 2 ] && ok "(a) each file: one plain attempt, then one over IPv4" || bad "(a) the attempts: $(tr '\n' ';' <"$W/log")"
grep -q 'trying IPv4 only' "$W/out" && ok "(a) the retry is announced" || bad "(a) no announcement"
: >"$W/log"
run "$W/d1"; rc=$?
[ "$rc" -eq 0 ] && [ ! -s "$W/log" ] && ok "(e) a second run fetches nothing" || bad "(e) rc=$rc log=$(cat "$W/log")"
mkdir -m 755 "$W/d2"
: >"$W/log"
FAKE_MODE=never
run "$W/d2"; rc=$?
[ "$rc" -ne 0 ] && grep -q 'download failed: qa.h' "$W/out" && ok "(b) a fetch that always fails fails the script and names the file" || bad "(b) rc=$rc"
[ "$(wc -l <"$W/log")" -eq 2 ] && ok "(b) two attempts, no more" || bad "(b) attempts: $(wc -l <"$W/log")"
mkdir -m 755 "$W/d3"
pins qa.h
printf '/* Permission is hereby granted, free of charge, to any person */\nint other;\n' >"$W/served/qa2.h"
sed 's/^ogdoc_sha256_qa.h .*/ogdoc_sha256_qa.h 0000000000000000000000000000000000000000000000000000000000000000/' "$W/SOURCES.$$" >"$W/S2" && mv "$W/S2" "$W/SOURCES.$$"
FAKE_MODE=v4only
run "$W/d3"; rc=$?
[ "$rc" -ne 0 ] && grep -q 'sha256 mismatch for qa.h' "$W/out" && [ -z "$(find "$W/d3" -name qa.h)" ] && ok "(c) a wrong sum fails and leaves no file" || bad "(c) rc=$rc"
mkdir -m 755 "$W/d4"
{
	echo "ogdoc_repo https://github.com/NVIDIA/open-gpu-doc"
	echo "ogdoc_commit 0123456789abcdef0123456789abcdef01234567"
	echo "ogdoc_qmd_dir classes/compute"
	echo "ogdoc_sha256_qc.h $sc"
} >"$W/SOURCES.$$"
run "$W/d4"; rc=$?
[ "$rc" -ne 0 ] && grep -q 'no MIT notice' "$W/out" && [ -z "$(find "$W/d4" -name qc.h)" ] && ok "(d) a file without the MIT notice fails and leaves no file" || bad "(d) rc=$rc"
mkdir -m 755 "$W/d5" "$W/d5/open-gpu-doc-qmd-0123456789abcdef0123456789abcdef01234567"
cp "$W/served/qc.h" "$W/d5/open-gpu-doc-qmd-0123456789abcdef0123456789abcdef01234567/qc.h"
run "$W/d5"; rc=$?
[ "$rc" -ne 0 ] && ! grep -q "ok (cached)" "$W/out" && grep -q "no MIT notice" "$W/out" && ok "(f) a cached file whose sum is right and that has no MIT notice is refused" || bad "(f) rc=$rc"
echo "fetch-qmd-headers_test: $PASS ok, $FAIL failed"
[ "$FAIL" -eq 0 ]
