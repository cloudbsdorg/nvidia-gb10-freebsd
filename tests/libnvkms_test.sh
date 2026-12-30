#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# libnvkms_test.sh - the whole libnvkms suite: the library, the
# fake backend, the tool, the schema and the man pages.
#
# Steps: the toolchain; the build of libnvrm (the library needs it), of
# libnvkms with the fixtures and of the tool (the schema drift check is in
# the build); the host tests of the library, every error path with a negative
# test; the JSON document of the tool validated against the schema, and the
# validator's own controls; the text listing; the man pages; the install
# layout; the symbol versions; no Linux dependency; the mutants: a broken
# library, a broken schema and a broken man page must fail.
#
# Every check prints "ok" or "FAIL"; the exit status is the number of
# failures.
# Run: sh tests/libnvkms_test.sh        (OGKM=... to point at the NVIDIA
# headers, TMPDIR=... to name the scratch directory)
#
# No hardware and no loaded driver are needed: the fake backend answers.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
GB10=${GB10_WORK:-$(CDPATH= cd -- "$HERE/.." && pwd -P)/work}
TAG=$(awk '$1 == "ogkm_tag" { print $2 }' "$REPO/SOURCES")
OGKM=${OGKM:-$GB10/sources/open-gpu-kernel-modules-$TAG}
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
W=$(mktemp -d "$TMPDIR/libnvkms-test.XXXXXXXX") || exit 99
# NVKMS_TEST_KEEP=1 keeps the scratch directory (for a failing run).
trap '[ -n "${NVKMS_TEST_KEEP:-}" ] || rm -rf "$W"' EXIT INT TERM
unset NVKMS_BACKEND NVKMS_FAKE_FAIL

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
# expect NAME RC WANT: rc captured by the caller on its own line before.
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}

L=$REPO/lib/libnvkms
T=$REPO/tests/libnvkms
O=$W/obj
# Every object directory is made before the build: bsd.mk puts the objects
# in the source tree when the directory does not exist.
mkdir -p "$O/libnvrm" "$O/lib" "$O/info" "$O/shipped" "$O/shipped2" \
    "$O/info2" "$W/mut-lib-obj" "$W/mut-schema-obj" "$W/mut-schema-info" \
    "$W/mut-version-obj" "$W/badinstall" "$W/otherarch"

if [ ! -d "$OGKM/src/nvidia-modeset/interface" ]; then
	echo "libnvkms_test: the NVIDIA headers are not at $OGKM (run scripts/fetch-sources.sh)" >&2
	exit 99
fi

# ---- the builds -------------------------------------------------------------

mkdir -p "$O/libnvrm" "$O/lib" "$O/info"
(cd "$REPO/lib/libnvrm" && MAKEOBJDIR="$O/libnvrm" OGKM="$OGKM" make) \
    >"$W/build-libnvrm.log" 2>&1
expect_rc "libnvrm builds (libnvkms needs it)" $? 0
(cd "$L" && MAKEOBJDIR="$O/lib" OGKM="$OGKM" LIBNVRM_OBJ="$O/libnvrm" \
    NVKMS_FAKE_FIXTURES="$T/fixtures/nvkms_fake_profiles.c" make) \
    >"$W/build-lib.log" 2>&1
expect_rc "libnvkms builds with the fixtures" $? 0
(cd "$L" && MAKEOBJDIR="$O/shipped" OGKM="$OGKM" LIBNVRM_OBJ="$O/libnvrm" \
    make) >"$W/build-shipped.log" 2>&1
expect_rc "libnvkms builds without the fixtures (the library that installs)" $? 0
(cd "$L/nvkms-info" && MAKEOBJDIR="$O/info" LIBNVKMS_OBJ="$O/lib" \
    LIBNVRM_OBJ="$O/libnvrm" make) >"$W/build-info.log" 2>&1
expect_rc "nvkms-info builds (the schema drift check is in the build)" $? 0

INFO=$O/info/nvkms-info
export LD_LIBRARY_PATH=$O/lib:$O/libnvrm
"$INFO" --json --schema >/dev/null 2>&1
expect_rc "conflicting output modes" $? 2
"$INFO" --schema --json >/dev/null 2>&1
expect_rc "conflicting output modes in reverse order" $? 2
for mode in --schema --json; do
	NVKMS_BACKEND=fake "$INFO" "$mode" >/dev/full 2>&1
	expect_rc "$mode reports write failure" $? 1
done
cat >"$W/link.cc" <<'END'
#include <nvkms/nvkms_info.h>
int main() { return nvkms_error_id(NVKMS_OK) == nullptr; }
END
c++ -I"$L/include" "$W/link.cc" -L"$O/lib" -lnvkms -o "$W/link" && "$W/link"
expect_rc "C++ links the error names" $? 0

# ---- the host tests ---------------------------------------------------------

cc -std=gnu11 -Wall -Wextra -Werror -I"$L/include" -I"$REPO/lib/libnvrm/include" \
    -o "$W/nvkms_test" "$T/nvkms_test.c" -L"$O/lib" -L"$O/libnvrm" -lnvkms -lnvrm \
    >"$W/build-test.log" 2>&1
expect_rc "the host test program builds" $? 0
"$W/nvkms_test" >"$W/test.out" 2>&1
rc=$?
expect_rc "the host tests pass" $rc 0
if grep -q '^FAIL' "$W/test.out"; then
	grep '^FAIL' "$W/test.out"
	bad "the host tests print no FAIL line"
else
	ok "the host tests print no FAIL line"
fi
n=$(grep -c '^ok   ' "$W/test.out")
[ "$n" -gt 200 ]; rc=$?
expect_rc "the host tests run more than 200 checks ($n)" $rc 0

# ---- the text listing -------------------------------------------------------

NVKMS_BACKEND=fake "$INFO" >"$W/text.out" 2>&1
expect_rc "the tool prints the listing of the fake backend" $? 0
for want in "backend: fake" "driver version: 580.178.04" "GPU 0" \
    "made-up display adapter" "connector 0: DisplayPort" "connector 1: DisplayPort" \
    "manufacturer DEL" "product \"DELL U2415\"" "preferred mode: 1920x1080" \
    "modes: 3" "head 0: active route unknown" "GPU 1"; do
	grep -q "$want" "$W/text.out"; rc=$?
	expect_rc "the listing holds: $want" $rc 0
done
grep -q "no display" "$W/text.out"; rc=$?
expect_rc "the listing says when a connector has no display" $rc 0
NVKMS_BACKEND=fake "$INFO" --help >"$W/help.out" 2>&1
expect_rc "the tool prints its usage" $? 0
grep -q -- "--json" "$W/help.out" && grep -q -- "--schema" "$W/help.out"; rc=$?
expect_rc "the usage names the options" $rc 0
NVKMS_BACKEND=fake "$INFO" --nosuchoption >"$W/bad.out" 2>&1
rc=$?
expect_rc "an unknown option is a usage error" $rc 2

# ---- the JSON document and the schema ----------------------------------------

NVKMS_BACKEND=fake "$INFO" --json >"$W/doc.json" 2>&1
expect_rc "the tool prints the JSON document" $? 0
python3 -I -c 'import json,sys; json.load(open(sys.argv[1]))' "$W/doc.json"
expect_rc "the JSON document is JSON" $? 0
python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-2.schema.json" \
    "$W/doc.json" >"$W/schema.out" 2>&1
expect_rc "the JSON document matches the schema" $? 0
python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-1.schema.json" \
    "$T/fixtures/nvkms-info-1.json" >"$W/schema-v1.out" 2>&1
expect_rc "the original listing still validates against schema 1" $? 0
python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-1.schema.json" \
    "$W/doc.json" >"$W/schema-v1-rejects-v2.out" 2>&1
expect_rc "schema 1 refuses the version 2 listing" $? 1
python3 -I -c 'import json,sys; assert json.load(open(sys.argv[1]))["schema"] == "nvkms-info/2"' "$W/doc.json"
expect_rc "the current listing identifies schema 2" $? 0
"$INFO" --backend nvkms --device /dev/null --json >"$W/open-error.json"
expect_rc "an invalid endpoint returns an open error" $? 1
python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-2.schema.json" \
    "$W/open-error.json"
expect_rc "the open error matches schema 2" $? 0
python3 -I -c 'import json,sys; print(json.dumps({"kind": "error", "error": "open_failed"}))' >"$W/bad-error.json"
python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-2.schema.json" \
    "$W/bad-error.json" >"$W/schema-bad-error.out" 2>&1
expect_rc "schema 2 refuses an open error with no message" $? 1
grep -q 'missing message' "$W/schema-bad-error.out"
expect_rc "invalid open errors report the missing field" $? 0
# Both schema versions distinguish GPU identity from device allocation.
python3 -I - "$L/schema" "$REPO/lib/libnvrm/man/nvrm.3" <<'PY_CHECK'
import json
from pathlib import Path
import sys

schemas, manual = map(Path, sys.argv[1:])
for version in (1, 2):
    schema = json.loads((schemas / f"nvkms-info-{version}.schema.json").read_text())
    description = schema["definitions"]["gpu"]["properties"]["rm_gpu_id"]["description"]
    assert "RM-assigned GPU identifier" in description, version
    assert "NVKMS allocation uses a separate RM device instance" in description, version

text = manual.read_text()
assert ".Va rm_gpu_id\nmember holds the RM-assigned GPU identifier." in text
assert "NVKMS allocation uses the separate device instance" in text
PY_CHECK
expect_rc "schemas and nvrm(3) distinguish GPU identity from the allocation instance" $? 0

# the schema the tool prints is the checked-in schema
"$INFO" --schema >"$W/schema-printed.json" 2>&1
cmp -s "$W/schema-printed.json" "$L/schema/nvkms-info-2.schema.json"; rc=$?
expect_rc "the schema the tool prints is the checked-in schema" $rc 0
# the validator's controls: a document that breaks the schema is refused
python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1]))
d["gpus"][0]["disps"][0]["connectors"][0]["mode_count"] = "three"
d["unexpected"] = 1
json.dump(d, open(sys.argv[2], "w"))' "$W/doc.json" "$W/bad.json"
python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-2.schema.json" \
    "$W/bad.json" >"$W/schema-bad.out" 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "the validator refuses a document that breaks the schema"; else bad "the validator accepted a broken document"; fi
grep -q 'mode_count: expected "integer"' "$W/schema-bad.out"
expect_rc "invalid listings report the field and expected type" $? 0
python3 -I "$T/schema_validate.py" "$W/nosuch.schema.json" "$W/doc.json" \
    >"$W/schema-none.out" 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "the validator refuses a schema it cannot read"; else bad "the validator accepted a missing schema"; fi
# the JSON carries the versions as a string and as integer parts
python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1]))
v = d["versions"]["built_for"]
assert v["string"] == "580.178.04", v
assert v["parts"] == [580, 178, 4], v
assert d["versions"]["library"]["parts"] == [1, 0, 0], d["versions"]["library"]
assert d["versions"]["driver"]["string"] != "", d["versions"]["driver"]' "$W/doc.json"
expect_rc "the document carries every version as a string and as integer parts" $? 0

# HOLD review regressions.
sh "$T/cli_contract_test.sh" "$INFO" "$W" >"$W/cli-contract-test.out" 2>&1
expect_rc "the CLI distinguishes real errors and labels connectors" $? 0
for output in text json; do
	(
		set --
		[ "$output" = json ] && set -- --json
		NVKMS_BACKEND=fake NVKMS_FAKE_FAIL=alloc "$INFO" "$@"
	) >"$W/failed-$output.out" 2>&1
	expect_rc "all GPU queries failing exits 1 in $output mode" $? 1
done
python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1]))
assert len(d["gpus"]) == 2 and all(not g["allocated"] and g["error"] for g in d["gpus"])
' "$W/failed-json.out"
expect_rc "failed JSON inventory preserves both GPU errors" $? 0
NVKMS_BACKEND=fake NVKMS_FAKE_FAIL=connector "$INFO" --json >"$W/partial.json"
expect_rc "a failed GPU makes a partial inventory exit 1" $? 1
python3 -I -c 'import json,sys
failed, succeeded = json.load(open(sys.argv[1]))["gpus"]
assert not failed["allocated"] and failed["error"]
assert succeeded["allocated"] and succeeded["disps"]
' "$W/partial.json"
expect_rc "partial inventory retains the successful GPU and the query error" $? 0
NVKMS_BACKEND=fake NVKMS_FAKE_FAIL=nogpu "$INFO" --json >"$W/empty-inventory.json"
expect_rc "an empty successful inventory exits 0" $? 0
python3 -I -c 'import json,sys; assert json.load(open(sys.argv[1]))["gpus"] == []' \
    "$W/empty-inventory.json"
expect_rc "an empty successful inventory has no GPU records" $? 0
"$INFO" --backend nvkms --device /dev/null --json >"$W/wrong-device.out"
expect_rc "real selection rejects an unrelated character device" $? 1
python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1]))
assert d["error"] == "open_failed", d
' "$W/wrong-device.out"
expect_rc "real selection identifies the wrong endpoint as an open failure" $? 0
if mkfifo "$W/modeset-fifo"; then
	/usr/bin/timeout 2 "$INFO" --backend nvkms --device "$W/modeset-fifo" --json \
	    >"$W/wrong-fifo.out" 2>&1
	expect_rc "real selection rejects a FIFO without blocking" $? 1
else
	bad "create an unrelated FIFO for modeset path validation"
fi
python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1]))["gpus"][0]["disps"][0]
assert d["display_scope"] == "static"
assert all(h["dpy_id"] is None and h["connector"] is None for h in d["heads"])
assert [c["possible_heads"] for c in d["connectors"]] == [[0], [0, 1], []]
' "$W/doc.json"
expect_rc "inventory identifies its scope and separates possible heads from active routing" $? 0
for empty in empty whitespace; do
	case $empty in
	empty) : >"$W/empty.json" ;;
	whitespace) printf ' \n\t\n' >"$W/empty.json" ;;
	esac
	python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-2.schema.json" \
	    "$W/empty.json" >"$W/schema-empty.out" 2>&1
	expect_rc "schema validator refuses $empty output" $? 1
done

for m in "$L/man/nvkms.3" "$L/man/nvkms.7" "$L/nvkms-info/nvkms-info.8"; do
	grep -q '/usr/local/share/nvkms/schema' "$m"
	expect_rc "manual gives the default schema installation path: $(basename "$m")" $? 0
done
sed -n '/^What `make install` writes/,/^`make configure/p' "$REPO/README.md" |
    grep -q 'share/nvkms/schema/nvkms-info-2.schema.json'
expect_rc "README lists NVKMS in the installed files" $? 0
sed -n '/^\.It 1$/,/^\.It 2$/p' "$L/nvkms-info/nvkms-info.8" |
    grep -q 'NVKMS_BACKEND'
expect_rc "the manual documents invalid environment selection as exit 1" $? 0

# ---- the man pages -----------------------------------------------------------

for m in "$L/man/nvkms.3" "$L/man/nvkms.7" "$L/nvkms-info/nvkms-info.8"; do
	mandoc -T lint -W warning "$m" >"$W/mandoc.out" 2>&1
	expect_rc "mandoc -T lint: $(basename "$m")" $? 0
done
printf '.Dd November 21, 2026\n.Dt BAD 3\n.Os\n.Sh NAME\n.Nm bad\n.Xx nonsense\n' >"$W/bad.3"
mandoc -T lint -W warning "$W/bad.3" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "man lint plant: a broken page fails mandoc"; else bad "man lint plant: broken page passed"; fi
grep -q "NVKMS_E_NOENT" "$L/man/nvkms.3"; rc=$?
expect_rc "nvkms(3) documents the error code NVKMS_E_NOENT" $rc 0
grep -q "NVKMS_E_BADINSTANCE" "$L/man/nvkms.3"; rc=$?
expect_rc "nvkms(3) documents the error code NVKMS_E_BADINSTANCE" $rc 0
grep -q "invalid_rm_device_instance" "$L/man/nvkms.3"; rc=$?
expect_rc "nvkms(3) names the invalid_rm_device_instance identifier" $rc 0
grep -q "NVRM_RM_DEVICE_INSTANCE_COUNT" "$L/man/nvkms.3" &&
    grep -q "nvrm_device_rm_instance" "$L/man/nvkms.3"; rc=$?
expect_rc "nvkms(3) states the instance range with the public names" $rc 0
grep -q "NV_MAX_DEVICES" "$L/man/nvkms.3" "$L/nvkms-info/nvkms-info.8"; rc=$?
expect_rc "the public pages do not present NV_MAX_DEVICES as the limit" $rc 1
grep -q "can differ from" "$L/nvkms-info/nvkms-info.8" &&
    grep -q "invalid_rm_device_instance" "$L/nvkms-info/nvkms-info.8"; rc=$?
expect_rc "nvkms-info(8) names the error identifier" $rc 0
grep -Eq "nvkms-rm\.c[:[:space:]]*[0-9]|at lines [0-9]" "$REPO/README.md" "$L/man/nvkms.3" \
    "$L/../libnvrm/man/nvrm.3" "$L/nvkms-info/nvkms-info.8"; rc=$?
expect_rc "the shipped pages cite no source line numbers" $rc 1
grep -rEq "nvkms-rm\.c[:-][0-9]" "$L" --include='*.c' --include='*.h'; rc=$?
expect_rc "the library sources cite no nvkms-rm.c line numbers" $rc 1
grep -q "libnvrm defect" "$L/man/nvkms.3" &&
    grep -q "does not show the RM device instance" "$L/nvkms-info/nvkms-info.8"; rc=$?
expect_rc "nvkms-info(8) says where the instance is shown" $rc 0
_last=$(awk '/define[[:space:]]+NVRM_RM_DEVICE_INSTANCE_COUNT/ { sub(/U$/, "", $3); print $3 - 1 }' \
    "$L/../libnvrm/include/nvrm/nvrm_device.h")
grep -q "zero through $_last" "$L/man/nvkms.3" &&
    grep -q "0 through $_last" "$L/nvkms-info/nvkms-info.8" &&
    grep -q "0 through $_last" "$REPO/README.md"; rc=$?
expect_rc "the pages state the range the header publishes ($_last)" $rc 0
grep -q "NVKMS_OPEN_READONLY" "$L/man/nvkms.3"; rc=$?
expect_rc "nvkms(3) documents the read-only flag" $rc 0
grep -q "Xr nvkms 7" "$L/man/nvkms.3"; rc=$?
expect_rc "nvkms(3) points at nvkms(7)" $rc 0

# ---- the symbols -------------------------------------------------------------

nm -D --defined-only "$O/shipped/libnvkms.so.1" | awk '$2=="T"{sub(/@.*/,"",$3); print $3}' | sort -u >"$W/exported.txt"
grep -vE '^[[:space:]]*/?\*' "$L/include/nvkms/nvkms.h" "$L/include/nvkms/nvkms_info.h" \
    "$L/include/nvkms/nvkms_device.h" "$L/include/nvkms/nvkms_json.h" \
    | grep -oE '\bnvkms_[a-z_0-9]+\(' | tr -d '(' | sort -u >"$W/declared.txt"
cmp -s "$W/exported.txt" "$W/declared.txt"; rc=$?
expect_rc "the library exports exactly the functions its public headers declare" $rc 0
[ $rc -eq 0 ] || diff "$W/exported.txt" "$W/declared.txt"
readelf --dyn-syms -W "$O/shipped/libnvkms.so.1" | grep -q 'nvkms_open@@NVKMS_1\.0'; rc=$?
expect_rc "the symbols carry the version NVKMS_1.0" $rc 0
readelf -V "$O/shipped/libnvkms.so.1" | grep -q 'NVKMS_1\.0'; rc=$?
expect_rc "the library has the version node NVKMS_1.0" $rc 0
# the man links cover every exported call
sed -n '/^\.Sh SYNOPSIS/,/^\.Sh DESCRIPTION/p' "$L/man/nvkms.3" | grep -oE '^\.Fn nvkms_[a-z_0-9]+' | awk '{print $2}' | sort -u >"$W/man-fn.txt"
cmp -s "$W/exported.txt" "$W/man-fn.txt"; rc=$?
expect_rc "nvkms(3) documents every exported call" $rc 0

# ---- no Linux, no LinuxKPI ---------------------------------------------------

readelf -d "$O/shipped/libnvkms.so.1" | grep NEEDED | grep -viE 'libc\.so|libnvrm\.so' >"$W/needed.txt"
[ ! -s "$W/needed.txt" ]; rc=$?
expect_rc "libnvkms needs only libc and libnvrm" $rc 0
readelf -d "$INFO" | grep NEEDED | grep -viE 'libnvkms\.so|libnvrm\.so|libc\.so' >"$W/needed-info.txt"
[ ! -s "$W/needed-info.txt" ]; rc=$?
expect_rc "nvkms-info needs only libnvkms, libnvrm and libc" $rc 0
nm -D "$O/shipped/libnvkms.so.1" | grep -iE ' U .*(linux|lkpi)' >"$W/nm-linux.txt"
[ ! -s "$W/nm-linux.txt" ]; rc=$?
expect_rc "libnvkms imports no Linux or LinuxKPI symbol" $rc 0

# ---- the install layout ------------------------------------------------------

D=$W/dest
mkdir -p "$D/usr/include/nvkms" "$D/usr/lib" "$D/usr/sbin" \
    "$D/usr/share/nvkms/schema" "$D/usr/share/man/man3" "$D/usr/share/man/man7" \
    "$D/usr/share/man/man8"
U=$(id -un); G=$(id -gn)
OWN="LIBOWN=$U LIBGRP=$G SHLIBOWN=$U SHLIBGRP=$G SHAREOWN=$U SHAREGRP=$G MANOWN=$U MANGRP=$G BINOWN=$U BINGRP=$G INCOWN=$U INCGRP=$G FILESOWN=$U FILESGRP=$G DIROWN=$U DIRGRP=$G"
(cd "$L" && MAKEOBJDIR="$O/shipped" OGKM="$OGKM" LIBNVRM_OBJ="$O/libnvrm" make install \
    DESTDIR=$D $OWN) >"$W/install.log" 2>&1
expect_rc "libnvkms installs" $? 0
(cd "$L/nvkms-info" && MAKEOBJDIR="$O/info" LIBNVKMS_OBJ="$O/shipped" \
    LIBNVRM_OBJ="$O/libnvrm" make install DESTDIR=$D $OWN) >"$W/install-info.log" 2>&1
expect_rc "nvkms-info installs" $? 0
for f in usr/lib/libnvkms.so.1 usr/lib/libnvkms.a usr/sbin/nvkms-info \
    usr/include/nvkms/nvkms.h usr/include/nvkms/nvkms_info.h \
    usr/include/nvkms/nvkms_device.h usr/include/nvkms/nvkms_json.h \
    usr/share/nvkms/schema/nvkms-info-1.schema.json \
    usr/share/nvkms/schema/nvkms-info-2.schema.json \
    usr/share/man/man3/nvkms.3.gz usr/share/man/man7/nvkms.7.gz \
    usr/share/man/man8/nvkms-info.8.gz; do
	[ -f "$D/$f" ]; rc=$?
	expect_rc "installed: $f" $rc 0
done
for schema_version in 1 2; do
	schema_file="nvkms-info-$schema_version.schema.json"
	cmp -s "$D/usr/share/nvkms/schema/$schema_file" "$L/schema/$schema_file"
	expect_rc "installed schema $schema_version matches its source" $? 0
done
# the installed library carries no fixture: the fake backend of an installed
# library reports no GPU
strings "$D/usr/lib/libnvkms.so.1" | grep -q "made-up display adapter"; rc=$?
if [ $rc -ne 0 ]; then ok "the installed library holds no fixture"; else bad "the installed library holds a fixture"; fi
# an install with the fixtures named is refused
(cd "$L" && MAKEOBJDIR="$O/badinstall" OGKM="$OGKM" LIBNVRM_OBJ="$O/libnvrm" \
    NVKMS_FAKE_FIXTURES="$T/fixtures/nvkms_fake_profiles.c" make install \
    DESTDIR=$W/bad >"$W/install-bad.log" 2>&1)
rc=$?
if [ $rc -ne 0 ]; then ok "an install that names the fixtures is refused"; else bad "an install with the fixtures was allowed"; fi

# ---- the header version against the pin --------------------------------------

want=$(awk '$1=="ogkm_tag"{print $2}' "$REPO/SOURCES")
grep -q "#define NVKMS_BUILT_FOR_VERSION	\"$want\"" "$L/include/nvkms/nvkms.h"; rc=$?
expect_rc "NVKMS_BUILT_FOR_VERSION equals the pin of SOURCES ($want)" $rc 0
M=$W/mut-version
rm -rf "$M"
mkdir -p "$M"
cp -R "$REPO/lib" "$M/lib"
cp "$REPO/SOURCES" "$M/SOURCES"
sed -i '' "s/NVKMS_BUILT_FOR_VERSION	\"$want\"/NVKMS_BUILT_FOR_VERSION	\"0.0.0\"/" "$M/lib/libnvkms/include/nvkms/nvkms.h"
(cd "$M/lib/libnvkms" && MAKEOBJDIR="$W/mut-version-obj" OGKM="$OGKM" \
    LIBNVRM_OBJ="$O/libnvrm" make) >"$W/mut-version.log" 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "the build refuses a header that names another version"; else bad "the build accepted a header with another version"; fi

# ---- the mutants: a broken library, a broken schema, a broken man page -------

# A mutant is a copy of the tree: the library with its sibling libnvrm and
# the SOURCES it reads the pin from.
mutant_tree() {	# mutant_tree DIR: the copy, ready to build
	_m=$1
	rm -rf "$_m"
	mkdir -p "$_m"
	cp -R "$REPO/lib" "$_m/lib"
	cp "$REPO/SOURCES" "$_m/SOURCES"
}
M=$W/mut-lib
mutant_tree "$M"
# the fake backend answers one GPU less: the test must fail
sed 's/const unsigned nvkms_fake_gpu_total = sizeof(gpus) \/ sizeof(gpus\[0\]);/const unsigned nvkms_fake_gpu_total = 1;/' \
    "$T/fixtures/nvkms_fake_profiles.c" >"$M/fixture.c"
(cd "$M/lib/libnvkms" && MAKEOBJDIR="$W/mut-lib-obj" OGKM="$OGKM" LIBNVRM_OBJ="$O/libnvrm" \
    NVKMS_FAKE_FIXTURES="$M/fixture.c" make) >"$W/mut-lib.log" 2>&1
rc=$?
if [ $rc -eq 0 ]; then
	cc -std=gnu11 -I"$M/lib/libnvkms/include" -I"$REPO/lib/libnvrm/include" \
	    -o "$W/mut-test" "$T/nvkms_test.c" -L"$W/mut-lib-obj" -L"$O/libnvrm" \
	    -lnvkms -lnvrm >>"$W/mut-lib.log" 2>&1
	LD_LIBRARY_PATH=$W/mut-lib-obj:$O/libnvrm "$W/mut-test" >"$W/mut-test.out" 2>&1
	rc=$?
	if [ $rc -ne 0 ]; then ok "mutant: a library that lists one GPU less fails the tests"; else bad "mutant: the tests passed with a broken library"; fi
else
	bad "mutant: the library with the fixture did not build"
fi
M=$W/mut-schema
mutant_tree "$M"
(cd "$M/lib/libnvkms" && MAKEOBJDIR="$W/mut-schema-obj" OGKM="$OGKM" LIBNVRM_OBJ="$O/libnvrm" \
    make) >"$W/mut-schema.log" 2>&1
if [ $? -eq 0 ]; then
	# A tool linked to the previous embedded schema must fail the check.
	sed -i '' 's/"mode_count": { "type": "integer"/"mode_count": { "type": "string"/' \
	    "$M/lib/libnvkms/schema/nvkms-info-2.schema.json"
	(cd "$M/lib/libnvkms/nvkms-info" && MAKEOBJDIR="$W/mut-schema-info" \
	    LIBNVKMS_OBJ="$W/mut-schema-obj" LIBNVRM_OBJ="$O/libnvrm" make) \
	    >"$W/mut-schema-info.log" 2>&1
	rc=$?
	if [ $rc -ne 0 ]; then ok "mutant: a stale embedded schema fails the tool build"; else bad "mutant: the build accepted a schema that drifts"; fi
else
	bad "mutant: the library with the broken schema did not build"
fi
M=$W/mut-man
mkdir -p "$M" && cp -R "$L/man" "$M/man"
printf '.Dd November 21, 2026\n.Dt BAD 3\n.Os\n.Sh NAME\n.Nm bad\n.Xx nonsense\n' >"$M/man/nvkms.3"
mandoc -T lint -W warning "$M/man/nvkms.3" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "mutant: a broken man page fails mandoc"; else bad "mutant: the broken man page passed"; fi

# ---- the build for the other architecture ------------------------------------

# The base toolchain builds the library for this architecture; the sources are
# compiled for the other one, so a source that assumes an architecture is
# caught here.
ARCH=$(uname -p)
case $ARCH in aarch64) OTHER=x86_64 ;; *) OTHER=aarch64 ;; esac
mkdir -p "$W/otherarch"
set -- -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
    -I"$O/shipped" -I"$L" -I"$L/include" -I"$REPO/lib/libnvrm/include" \
    -I"$OGKM/src/nvidia-modeset/interface" \
    -I"$OGKM/src/common/sdk/nvidia/inc" \
    -I"$OGKM/src/common/sdk/nvidia/inc/ctrl" \
    -I"$OGKM/src/common/unix/common/inc" \
    -I"$OGKM/src/common/inc"
for src in "$L"/*.c; do
	cc --target=$OTHER-unknown-freebsd16.0 "$@" \
	    -c "$src" -o "$W/otherarch/$(basename "$src" .c).o" \
	    >>"$W/otherarch.log" 2>&1
	rc=$?
	if [ $rc -ne 0 ]; then
		bad "the library compiles for $OTHER: $(basename "$src")"
		break
	fi
done
[ $rc -eq 0 ]; rc=$?
expect_rc "every source of the library compiles for $OTHER with the base toolchain" $rc 0
cc --target=$OTHER-unknown-freebsd16.0 -std=gnu11 -Wall -Wextra -Werror \
    -I"$L/include" -I"$REPO/lib/libnvrm/include" \
    -c "$L/nvkms-info/nvkms-info.c" -o "$W/otherarch/nvkms-info.o" \
    >>"$W/otherarch.log" 2>&1
expect_rc "nvkms-info compiles for $OTHER with the base toolchain" $? 0

unsafe_root="$W/sysroot with whitespace"
mkdir "$unsafe_root"
OGKM="$OGKM" sh "$T/amd64_link_test.sh" "$REPO" "$W/invalid-cross" \
    "$unsafe_root" >"$W/invalid-cross.log" 2>&1
expect_rc "amd64 link rejects an invalid compiler argument" $? 1
[ ! -e "$W/invalid-cross" ]
expect_rc "invalid compiler arguments are rejected before the build" $? 0
if [ "$ARCH" = aarch64 ] && [ -n "${NVKMS_TEST_AMD64_SYSROOT:-}" ]; then
	OGKM="$OGKM" sh "$T/amd64_link_test.sh" "$REPO" "$W/amd64-link" \
	    "$NVKMS_TEST_AMD64_SYSROOT" >"$W/amd64-link.log" 2>&1
	expect_rc "the base toolchain links both amd64 libraries and nvkms-info" $? 0
elif [ "$ARCH" = aarch64 ]; then
	printf '%s\n' 'skip amd64 link (set NVKMS_TEST_AMD64_SYSROOT to an extracted amd64 FreeBSD base)'
fi

# Exercise real-backend contracts without a live device.
static_libs="$O/shipped/libnvkms.a"
cc "$@" -Wno-unused-parameter -fsanitize=shift -fno-sanitize-recover=shift \
    -Wl,--wrap=calloc,--wrap=free,--wrap=ioctl "$L/nvkms_query.c" "$L/nvkms_fake.c" \
    "$T/nvkms_query_test.c" "$T/nvkms_query_stub.c" "$T/fixtures/nvkms_fake_profiles.c" "$static_libs" -L"$O/libnvrm" -lnvrm \
    -o "$W/nvkms_query_test" >"$W/build-query-test.log" 2>&1 && \
    "$W/nvkms_query_test" >"$W/query-test.out" 2>&1
rc=$?
if [ "$rc" -ne 0 ] && [ -f "$W/query-test.out" ]; then cat "$W/query-test.out"; fi
expect_rc "query allocation keeps refusal status and unwinds safely" "$rc" 0
cc "$@" -Wl,--wrap=open,--wrap=stat,--wrap=devname_r,--wrap=fdevname_r \
    -Wl,--wrap=nvrm_enumerate,--wrap=nvrm_close,--wrap=nvrm_device_rm_instance,--wrap=ioctl \
    -I"$REPO/lib/libnvrm" "$T/nvkms_real_test.c" "$static_libs" -L"$O/libnvrm" -lnvrm \
    -o "$W/nvkms_real_test" >"$W/build-real-test.log" 2>&1 && \
    "$W/nvkms_real_test" >"$W/real-test.out" 2>&1
rc=$?
if [ "$rc" -ne 0 ] && [ -f "$W/real-test.out" ]; then cat "$W/real-test.out"; fi
expect_rc "real open and allocation obey the RM mapping and path contracts" "$rc" 0
cc "$@" "$T/nvkms_edid_test.c" "$static_libs" -L"$O/libnvrm" -lnvrm \
    -o "$W/nvkms_edid_test" >"$W/build-edid-test.log" 2>&1 && \
    "$W/nvkms_edid_test" >"$W/edid-test.out" 2>&1
expect_rc "EDID parsing respects validity, bounds and printable bytes" $? 0
for char_mode in signed unsigned; do
	cc "$@" "-f${char_mode}-char" "$L/nvkms_json.c" "$T/nvkms_edid_test.c" \
	    "$static_libs" -L"$O/libnvrm" -lnvrm -o "$W/json-byte-test" \
	    >"$W/build-json-byte-$char_mode.log" 2>&1 && \
	    "$W/json-byte-test" json >"$W/hostile.json" && \
	    python3 -I -c 'import json, sys
assert json.load(open(sys.argv[1], encoding="utf-8"))["message"] == "\ufffd\ufffd"
' "$W/hostile.json"
	expect_rc "JSON replaces external high bytes with $char_mode char" $? 0
done
cc "$@" -Wl,--wrap=nvkms_gpu_get,--wrap=nvkms_device_disp_get,--wrap=nvkms_device_alloc \
    -Wl,--wrap=nvkms_connector_edid \
    "$L/nvkms-info/nvkms-info.c" "$T/nvkms_info_lookup_test.c" \
    "$O/lib/libnvkms.a" -L"$O/libnvrm" -lnvrm -o "$W/nvkms_lookup" \
    >"$W/build-lookup.log" 2>&1
expect_rc "build the CLI with injected lookup failures" $? 0
for lookup in GPU DISP; do
	case $lookup in
	GPU) lookup_error='cannot read GPU' ;;
	DISP) lookup_error='cannot read disp' ;;
	esac
	env "NVKMS_TEST_${lookup}_LOOKUP=1" "$W/nvkms_lookup" --backend fake --json \
	    >"$W/$lookup-lookup.json"
	expect_rc "a failed $lookup lookup makes the CLI exit 1" $? 1
	python3 -I -c 'import json, sys
first, second = json.load(open(sys.argv[1]))["gpus"]
assert first["allocated"] and first["disps"] and not first["error"]
assert second["error"].startswith(sys.argv[2]) and not second["disps"]
assert "not_found" in second["error"] and "retry the inventory" in second["error"]
if sys.argv[2] == "cannot read GPU":
    assert second["rm_gpu_id"] is None
' "$W/$lookup-lookup.json" "$lookup_error"
	expect_rc "the $lookup lookup error preserves the successful GPU" $? 0
	python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-2.schema.json" "$W/$lookup-lookup.json"
	expect_rc "the failed $lookup lookup matches the JSON schema" $? 0
done
"$W/nvkms_lookup" --backend fake >"$W/lookup-text.out"
expect_rc "success ignores unused allocation messages in text mode" $? 0
grep -q 'fake gpu 1' "$W/lookup-text.out"
expect_rc "success renders the display despite an unused error buffer" $? 0
for edid_case in invalid incomplete; do
	NVKMS_TEST_EDID="$edid_case" "$W/nvkms_lookup" --backend fake \
	    >"$W/$edid_case-edid-text.out" &&
	    grep -Eq "EDID: (.*bytes, )?$edid_case" "$W/$edid_case-edid-text.out" &&
	    ! grep -q 'product id' "$W/$edid_case-edid-text.out"
	expect_rc "$edid_case EDID text omits undecoded identification" $? 0
done
mkdir "$W/invalid-heads-obj"
sed 's/\.nhead = 2,/.nhead = 1,/' "$T/fixtures/nvkms_fake_profiles.c" \
    >"$W/invalid_head_fixture.c"
MAKEOBJDIR="$W/invalid-heads-obj" make -C "$L" OGKM="$OGKM" \
    LIBNVRM_OBJ="$O/libnvrm" NVKMS_FAKE_FIXTURES="$W/invalid_head_fixture.c" \
    >"$W/build-invalid-heads.log" 2>&1
expect_rc "build the fixture with a mismatched head mask" $? 0
LD_LIBRARY_PATH="$W/invalid-heads-obj:$O/libnvrm" "$INFO" --backend fake --json \
    >"$W/invalid-heads.json"
expect_rc "a fixture connector cannot advertise a head outside its disp" $? 1
grep -q 'fixture connector names an unknown head' "$W/invalid-heads.json"
expect_rc "the fixture describes the inconsistent routing capability" $? 0
sh "$T/install_man_paths_test.sh" "$REPO" >"$W/man-paths-test.out" 2>&1
expect_rc "the install allowlist accepts only the generated NVKMS manuals" $? 0

OGKM="$OGKM" sh "$T/provider_registration_test.sh" "$REPO" "$W" "$O/libnvrm" \
    >"$W/provider-registration.out" 2>&1
expect_rc "a second provider registers with one build-list line and static links" $? 0

printf '\nlibnvkms_test: %d ok, %d FAILED\n' "$PASS" "$FAIL"
exit $FAIL
