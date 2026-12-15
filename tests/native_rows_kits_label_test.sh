#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_rows_kits_label_test.sh - every row of the other test-boot kits carries a layer label and a schema number
# (Track #2371), on the row() of each kit and with no boot:
#   (a) kernel-patches, prime-import and seat-drm run on the Linux layer (LinuxKPI, drm-kmod): every row is labelled
#       linux, that is not native, with "schema_version":1; the rows keep their row, result and detail;
#   (b) linux-bridge: the rows of phase A (no Linux layer) are native, every other row is linux;
#   (c) the linux-bridge summary reads the new lines as it read the old ones, and the seat-drm results schema accepts
#       the two new fields.
#
# Run: TMPDIR=<scratch dir> sh tests/native_rows_kits_label_test.sh
# TMPDIR must name an existing scratch directory; the system /tmp is never used.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "native_rows_kits_label_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
PYTHON=${PYTHON:-/usr/local/bin/python3}
[ -x "$PYTHON" ] || { echo "native_rows_kits_label_test: $PYTHON is not executable (set PYTHON)" >&2; exit 99; }
T=$(mktemp -d "$TMPDIR/native-rows-kits.XXXXXX") || exit 99
trap 'rm -rf "$T"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
no() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect() {	# expect <want> <got> <what>
	if [ "$1" = "$2" ]; then ok "$3"; else no "$3 (got $2, want $1)"; fi
}
field() { printf '%s\n' "$1" | $PYTHON -I -c 'import json,sys; print(json.loads(sys.stdin.read())[sys.argv[1]])' "$2"; }

# rowline <kit file> <row name> <result> <detail>: the one line the kit's row() writes
rowline() {
	sed -n '/^row()/,/^}/p' "$1" > "$T/row.sh"
	[ -s "$T/row.sh" ] || { echo "no row() in $1" >&2; return 1; }
	OUT=$T/out; export OUT
	rm -rf "$OUT"; mkdir -p "$OUT"
	( . "$T/row.sh"; row "$2" "$3" "$4" > /dev/null )
	cat "$OUT/results.jsonl"
}

# (a) the three Linux-layer kits
for _kit in kernel-patches-testboot/kernel_patches_testboot prime-import-testboot/prime_import_testboot seat-drm-testboot/seat_drm_testboot; do
	_l=$(rowline "$repo/tests/$_kit" some-row pass "a detail")
	expect linux "$(field "$_l" layer)" "$_kit: a row is labelled linux"
	expect 1 "$(field "$_l" schema_version)" "$_kit: a row carries schema_version 1"
	expect "some-row pass a detail" "$(field "$_l" row) $(field "$_l" result) $(field "$_l" detail)" "$_kit: the row, result and detail are as they were"
done

# (b) linux-bridge: phase A is native, the rest is linux
_lb=$repo/tests/linux-bridge-testboot/linux_bridge_testboot
for _r in A1-modules A4-nvrm-info A5-still-no-linux; do
	expect native "$(field "$(rowline "$_lb" $_r pass ok)" layer)" "linux-bridge: $_r is native"
done
for _r in start deadman B2-refs-nvidia B4-cuda C1-veto-nvidia return done; do
	expect linux "$(field "$(rowline "$_lb" $_r pass ok)" layer)" "linux-bridge: $_r is linux"
done
expect 1 "$(field "$(rowline "$_lb" A1-modules pass ok)" schema_version)" "linux-bridge: a row carries schema_version 1"

# (c) the linux-bridge summary reads old and new lines the same way; the seat-drm schema takes the two fields
printf '%s\n' '{"row":"A1-x","result":"pass","detail":"a detail","layer":"native","schema_version":1}' '{"row":"B2-y","result":"fail","detail":"bad","layer":"linux","schema_version":1}' > "$T/new.jsonl"
printf '%s\n' '{"row":"A1-x","result":"pass","detail":"a detail"}' '{"row":"B2-y","result":"fail","detail":"bad"}' > "$T/old.jsonl"
sh "$repo/tests/linux-bridge-testboot/summarize.sh" "$T/new.jsonl" 2> /dev/null | sed -n 1,2p > "$T/new.sum"
sh "$repo/tests/linux-bridge-testboot/summarize.sh" "$T/old.jsonl" 2> /dev/null | sed -n 1,2p > "$T/old.sum"
expect "$(cat "$T/old.sum")" "$(cat "$T/new.sum")" "linux-bridge summarize: the rows of a labelled file read like the rows of an old one"
expect "pass A1-x a detail" "$(sed -n 1p "$T/new.sum")" "and the detail is the detail, not the label"
# the seat-drm results schema (a schema the repository validator cannot read: minLength) lists the two fields and refuses a
# row whose keys it does not list, so a labelled row validates and a layer of another name does not
$PYTHON -I -c '
import json, sys
schema = json.load(open(sys.argv[1]))
props = schema["properties"]
ok = (schema["additionalProperties"] is False and set(schema["required"]) == {"row", "result", "detail"}
      and props["layer"]["enum"] == ["native", "linux"] and props["schema_version"]["const"] == 1)
sys.exit(0 if ok else 1)' "$repo/tests/seat-drm-testboot/seat-drm-results.schema.json"
expect 0 $? "the seat-drm results schema lists layer (native or linux) and schema_version 1, and requires only row, result, detail"

printf '\n%s passed, %s failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
