#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# libnvkms_test.sh - the whole libnvkms suite (Track #2847): the library, the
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
    "made-up display adapter" "connector: DisplayPort" \
    "manufacturer DEL" "product \"DELL U2415\"" "preferred mode: 1920x1080" \
    "modes: 3" "head 0: display 1" "GPU 1"; do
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
python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-1.schema.json" \
    "$W/doc.json" >"$W/schema.out" 2>&1
expect_rc "the JSON document matches the schema" $? 0
# the schema the tool prints is the checked-in schema
"$INFO" --schema >"$W/schema-printed.json" 2>&1
cmp -s "$W/schema-printed.json" "$L/schema/nvkms-info-1.schema.json"; rc=$?
expect_rc "the schema the tool prints is the checked-in schema" $rc 0
# the validator's controls: a document that breaks the schema is refused
python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1]))
d["gpus"][0]["disps"][0]["connectors"][0]["mode_count"] = "three"
d["unexpected"] = 1
json.dump(d, open(sys.argv[2], "w"))' "$W/doc.json" "$W/bad.json"
python3 -I "$T/schema_validate.py" "$L/schema/nvkms-info-1.schema.json" \
    "$W/bad.json" >"$W/schema-bad.out" 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "the validator refuses a document that breaks the schema"; else bad "the validator accepted a broken document"; fi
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

readelf -d "$O/shipped/libnvkms.so.1" | grep NEEDED | grep -viE 'libc\.so|libthr\.so|libnvrm\.so' >"$W/needed.txt"
[ ! -s "$W/needed.txt" ]; rc=$?
expect_rc "libnvkms needs only libc, libthr and libnvrm" $rc 0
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
    usr/share/man/man3/nvkms.3.gz usr/share/man/man7/nvkms.7.gz \
    usr/share/man/man8/nvkms-info.8.gz; do
	[ -f "$D/$f" ]; rc=$?
	expect_rc "installed: $f" $rc 0
done
cmp -s "$D/usr/share/nvkms/schema/nvkms-info-1.schema.json" \
    "$L/schema/nvkms-info-1.schema.json"; rc=$?
expect_rc "the installed schema is the checked-in schema" $rc 0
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
	    "$M/lib/libnvkms/schema/nvkms-info-1.schema.json"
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

# Exercise userspace cleanup with no hardware and no ioctl on a live fd.
cc "$@" -Wl,--wrap=calloc -Wl,--wrap=ioctl \
    "$L/nvkms_query.c" "$L/nvkms_edid.c" "$T/nvkms_query_test.c" \
    -o "$W/nvkms_query_test" >"$W/build-query-test.log" 2>&1 && \
    "$W/nvkms_query_test" >"$W/query-test.out" 2>&1
expect_rc "device allocation preserves console hotplug and safely unwinds allocation failures" $? 0

printf '\nlibnvkms_test: %d ok, %d FAILED\n' "$PASS" "$FAIL"
exit $FAIL
