#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 1 of 13: fresh copy toolchain and build
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- fresh copy ----------------------------------------------------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
rc=$?
expect_rc "fresh copy of the staged tree" $rc 0
[ -f "$SRC/lib/libnvrm/nvrm.c" ] && [ -f "$SRC/tests/libnvrm/core_test.c" ]
rc=$?
expect_rc "the fresh copy holds the library and the tests" $rc 0
[ $rc -eq 0 ] || exit 98
L=$SRC/lib/libnvrm
T=$SRC/tests/libnvrm

# ---- toolchain -----------------------------------------------------------
ld --version 2>&1 | grep -q LLD
rc=$?
expect_rc "base ld is LLD" $rc 0

# ---- build ---------------------------------------------------------------
O=$W/obj
mkdir -p "$O/lib" "$O/info"
(cd "$L" && MAKEOBJDIR=$O/lib OGKM=$OGKM NVRM_FAKE_FIXTURES=$T/fixtures/nvrm_fake_profiles.c make >"$W/build-lib.log" 2>&1)
rc=$?
expect_rc "libnvrm builds (WARNS=3 -Werror)" $rc 0
(cd "$L/nvrm-info" && MAKEOBJDIR=$O/info LIBNVRM_OBJ=$O/lib make >"$W/build-info.log" 2>&1)
rc=$?
expect_rc "nvrm-info builds, schema matches the library (drift check)" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/build-info.log"
readelf -p .comment "$O/lib/libnvrm.so.1" 2>/dev/null | grep -q 'Linker: LLD'
rc=$?
expect_rc "libnvrm.so.1 was linked by LLD" $rc 0
# The made-up fake profiles are test data: the build above links them from
# tests/libnvrm/fixtures/, the build the install step uses does not, and the library
# of that build holds none of their names, devices or ids.
mkdir -p "$O/shipped"
(cd "$L" && MAKEOBJDIR=$O/shipped OGKM=$OGKM make >"$W/build-shipped.log" 2>&1)
rc=$?
expect_rc "libnvrm builds without the fake profiles (the installed library)" $rc 0
strings -a -n 3 "$O/shipped/libnvrm.so.1" >"$W/shipped.strings"
nm "$O/shipped/libnvrm.so.1" >"$W/shipped.nm" 2>&1
_names=$(sed -n 's/^[[:space:]]*\.name = "\([a-z0-9]*\)",.*/\1/p' "$T/fixtures/nvrm_fake_profiles.c")
_n=$(printf '%s\n' $_names | wc -l | tr -d ' ')
[ "$_n" -ge 7 ]
rc=$?
expect_rc "the fixture names the fake profiles ($_n found)" $rc 0
_hit=0
# a profile name that is also an ordinary string of the library ("unknown") is not a leak
for _w in $_names; do
	grep -qF "\"$_w\"" "$L"/*.c && continue
	grep -Fxq "$_w" "$W/shipped.strings" && _hit=$((_hit + 1))
done
expect_rc "the installed library holds no fake profile name" $_hit 0
sed -n 's/^[[:space:]]*\.\(device_name\|uuid\|vbios\) = "\(.*\)",.*/\2/p' "$T/fixtures/nvrm_fake_profiles.c" | sort -u >"$W/fixture.values"
_hit=0
while read -r _v; do grep -Fq "$_v" "$W/shipped.strings" && _hit=$((_hit + 1)); done <"$W/fixture.values"
expect_rc "the installed library holds no fake device name, uuid or vbios" $_hit 0
grep -qE ' [a-zA-Z] (mon_|classes_|profiles$)' "$W/shipped.nm"
rc=$?
expect_rc "the installed library has no profile table symbol" $rc 1
LD_LIBRARY_PATH=$O/shipped NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete "$O/info/nvrm-info" >"$W/shipped.out" 2>&1
rc=$?
expect_rc "the installed library refuses a fake profile name" $rc 1
grep -q 'unknown profile "discrete"' "$W/shipped.out"
rc=$?
expect_rc "the refusal names the profile" $rc 0
LD_LIBRARY_PATH=$O/shipped NVRM_BACKEND=fake "$O/info/nvrm-info" --json >"$W/shipped.json" 2>&1
rc=$?
expect_rc "the fake backend of the installed library lists no GPU" $rc 0
grep -q '"devices":\[\]\|"device_count":0' "$W/shipped.json"
rc=$?
expect_rc "the listing of the installed library says zero devices" $rc 0
(cd "$L" && MAKEOBJDIR=$W/mo-fixinst NVRM_FAKE_FIXTURES=$T/fixtures/nvrm_fake_profiles.c make install DESTDIR=$W/fixinst >"$W/fixinst.log" 2>&1)
rc=$?
expect_rc "an install with the fake profiles named is refused" $rc 1
grep -q 'carries no fake profile' "$W/fixinst.log"
rc=$?
expect_rc "the refusal says why" $rc 0
INFO=$O/info/nvrm-info
export LD_LIBRARY_PATH=$O/lib
SCHEMA=$L/schema/nvrm-info-2.schema.json
VAL="python3 -I $T/schema_validate.py $SCHEMA"

# drift mutant: change a field description in the table; the build must fail
M=$W/mut-drift
mkdir -p "$M" && cp -R "$SRC/lib" "$M/lib" && cp "$SRC/SOURCES" "$M/SOURCES"
sed -i '' 's/"PCI domain"/"PCI domain (changed)"/' "$M/lib/libnvrm/nvrm_fields.c"
grep -q "changed" "$M/lib/libnvrm/nvrm_fields.c"
rc=$?
expect_rc "drift mutant: the table edit is in place" $rc 0
mkdir -p "$W/mo-lib" "$W/mo-info"
(cd "$M/lib/libnvrm" && MAKEOBJDIR=$W/mo-lib OGKM=$OGKM make >/dev/null 2>&1)
(cd "$M/lib/libnvrm/nvrm-info" && MAKEOBJDIR=$W/mo-info LIBNVRM_OBJ=$W/mo-lib make >"$W/drift.log" 2>&1)
rc=$?
[ $rc -ne 0 ] && grep -q "schema drift" "$W/drift.log"
rc=$?
expect_rc "drift mutant: the build fails with 'schema drift'" $rc 0

