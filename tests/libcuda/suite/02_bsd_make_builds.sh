#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 2 of 14: BSD make builds
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- BSD make builds ------------------------------------------------------
O=$W/obj
mkdir -p "$O/lib" "$O/info" "$W/bin"
(cd "$L" && MAKEOBJDIR="$O/lib" make CUDA_NATIVE_TESTING=yes) >"$W/build-lib.log" 2>&1
rc=$?
expect_rc "libcuda builds with BSD make and -Werror" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,100p' "$W/build-lib.log"
(cd "$L/cuda-native-info" && MAKEOBJDIR="$O/info" LIBCUDA_OBJ="$O/lib" \
    make CUDA_NATIVE_TESTING=yes && MAKEOBJDIR="$O/info" LIBCUDA_OBJ="$O/lib" \
    make CUDA_NATIVE_TESTING=yes check) >"$W/build-info.log" 2>&1
rc=$?
expect_rc "cuda-native-info builds and its embedded schema matches" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,100p' "$W/build-info.log"
LIB=$O/lib/libcuda.so.1
INFO=$O/info/cuda-native-info
export LD_LIBRARY_PATH=$O/lib

if [ -f "$LIB" ]; then
	readelf -p .comment "$LIB" >"$W/lib-comment.out" 2>"$W/lib-comment.err"
	rc=$?
else
	rc=1
fi
expect_rc "readelf can inspect libcuda.so.1" "$rc" 0
grep -q 'Linker: LLD' "$W/lib-comment.out" 2>/dev/null
rc=$?
expect_rc "libcuda.so.1 was linked by LLD" "$rc" 0
if [ -f "$LIB" ]; then
	nm -D --defined-only "$LIB" >"$W/nm.out" 2>"$W/nm.err"
	rc=$?
else
	rc=1
fi
expect_rc "nm can inspect libcuda.so.1 dynamic symbols" "$rc" 0
awk 'NF >= 3 { sub(/@@.*/, "", $3); print $3 }' "$W/nm.out" 2>/dev/null |
    sort >"$W/exports.actual"
map_exports "$L/Version.map" | sort >"$W/map-exports.sorted"
cp "$W/map-exports.sorted" "$W/exports.expected"
cp "$W/map-exports.sorted" "$W/exports.sorted"
awk '{ printf "\t\"%s\",\n", $0 }' "$W/map-exports.sorted" \
    >"$W/cuda_test_exports.inc"
[ -s "$W/map-exports.sorted" ] && [ -s "$W/cuda_test_exports.inc" ]
rc=$?
expect_rc "Version.map exports were extracted for documentation checks" "$rc" 0
cat >"$W/readme-count.py" <<'PY'
import re, sys
text = open(sys.argv[1]).read()
count = len(open(sys.argv[2]).read().splitlines())
match = re.search(r"libcuda\.so\.1[^\n]*\bwith ([0-9]+) [^\n]* calls", text)
assert match is not None, "README libcuda export count is missing"
assert int(match.group(1)) == count, (match.group(1), count)
PY
python3 -I "$W/readme-count.py" "$SRC/README.md" "$W/map-exports.sorted"
rc=$?
expect_rc "README call count is derived from Version.map" "$rc" 0
# The check of the README has teeth: a README that claims another count is
# refused by it.  The count of the wrong README is derived from the count of
# the exports, so the test holds no literal of its own.
wrong=$(($(wc -l <"$W/map-exports.sorted") + 1))
sed "s/with [0-9][0-9]* device/with $wrong device/" "$SRC/README.md" \
    >"$W/readme-wrong.md"
if python3 -I "$W/readme-count.py" "$W/readme-wrong.md" \
    "$W/map-exports.sorted" >"$W/readme-wrong.log" 2>&1; then
	bad "the README count check refuses a README that claims another count"
	cat "$W/readme-wrong.log"
else
	ok "the README count check refuses a README that claims another count"
fi
cmp -s "$W/exports.actual" "$W/exports.sorted"
rc=$?
expect_rc "dynamic exports match Version.map exactly" "$rc" 0
(cd "$L" && make -V CUDA_FUNCS) >"$W/make-funcs.raw" 2>"$W/make-funcs.err"
rc=$?
expect_rc "BSD make can evaluate the man-link export list" "$rc" 0
tr -s '[:space:]' '\n' <"$W/make-funcs.raw" | sed '/^$/d' | sort \
    >"$W/make-funcs.sorted"
cmp -s "$W/make-funcs.sorted" "$W/exports.sorted"
rc=$?
expect_rc "man-link exports match Version.map" "$rc" 0
EM=$W/export-map-mutant
mkdir -p "$EM"
cp "$L/Makefile" "$L/version_map.awk" "$EM/"
awk '{ print } $0 == "\t\tcuInit;" { print "\t\tcuCtxPushCurrent;" }' \
    "$L/Version.map" >"$EM/Version.map"
grep -q '^		cuCtxPushCurrent;$' "$EM/Version.map" &&
    ! cmp -s "$EM/Version.map" "$L/Version.map"
rc=$?
expect_rc "an added Version.map global was planted for the man-link check" "$rc" 0
(cd "$EM" && make -V CUDA_FUNCS) >"$EM/make-funcs.raw" 2>"$EM/make-funcs.err"
rc=$?
if [ "$rc" -eq 0 ]; then
	tr -s '[:space:]' '\n' <"$EM/make-funcs.raw" | sed '/^$/d' |
	    grep -Fxq cuCtxPushCurrent
	rc=$?
fi
expect_rc "man-link exports follow an added Version.map global" "$rc" 0

# One Version.map parser: the man-link name list and the proc-table include
# are two modes of it, so a space-indented entry must reach both of them.
FM=$W/version-map-spaces
mkdir -p "$FM"
cp "$L/Makefile" "$L/version_map.awk" "$FM/"
awk '{ if ($0 == "\t\tcuDeviceGetName;") print "        cuDeviceGetName;"; else print }' \
    "$L/Version.map" >"$FM/Version.map"
grep -q '^        cuDeviceGetName;$' "$FM/Version.map" &&
    ! cmp -s "$FM/Version.map" "$L/Version.map"
rc=$?
expect_rc "a space-indented Version.map entry was planted for the parser check" "$rc" 0
map_exports "$FM/Version.map" | sort >"$FM/oracle.sorted"
(cd "$FM" && make -V CUDA_FUNCS) >"$FM/names.raw" 2>"$FM/names.err"
rc=$?
expect_rc "the Makefile reads the space-indented Version.map fixture" "$rc" 0
tr -s '[:space:]' '\n' <"$FM/names.raw" | sed '/^$/d' | sort >"$FM/names.sorted"
cmp -s "$FM/names.sorted" "$FM/oracle.sorted"
rc=$?
expect_rc "the man-link name list and the field-based oracle agree on the fixture" "$rc" 0
# The field-based oracle is one shell function, not two copies of the same
# awk program pasted into the runner.  The marker is assembled at run time, so
# this check does not count itself.
oracle_pattern=$(printf 'inside %s $1' '&&')
[ "$(suite_files "$SRC" | xargs cat | grep -c -F "$oracle_pattern")" = 1 ]
rc=$?
expect_rc "the field-based Version.map oracle is one shell function" "$rc" 0
(cd "$FM" && MAKEOBJDIR="$FM" make "$FM/cuda_exports.inc") \
    >"$FM/inc.raw" 2>"$FM/inc.err"
rc=$?
expect_rc "the Makefile reads the proc-table include of the fixture" "$rc" 0
grep -q 'PROC_ENTRY(cuDeviceGetName)' "$FM/cuda_exports.inc"
rc=$?
expect_rc "the proc-table include contains the space-indented entry too" "$rc" 0
awk -f "$L/version_map.awk" -v mode=include "$L/Version.map" >"$W/inc.expected"
cmp -s "$W/inc.expected" "$O/lib/cuda_exports.inc"
rc=$?
expect_rc "the generated proc-table include is the parser's include output" "$rc" 0
# The generated table is included by cuda_core.c, so every object flavour of
# that file needs it: the plain object, the shared-object one and the
# profiled ones.  Each flavour is built in an object directory of its own,
# with no earlier build that would leave the generated file behind: a build
# of one flavour must generate the table itself.  The edge of each flavour
# is load-bearing: a Makefile without it cannot build that flavour in a
# fresh object directory.
for flavour in o pico po pieo; do
	FD=$W/fresh-obj.$flavour
	mkdir -p "$FD"
	(cd "$L" && MAKEOBJDIR="$FD" make "cuda_core.$flavour") \
	    >"$W/fresh-$flavour.log" 2>&1
	rc=$?
	expect_rc "the $flavour flavour builds in a fresh object directory" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/fresh-$flavour.log"
	[ -s "$FD/cuda_exports.inc" ]
	rc=$?
	expect_rc "the $flavour flavour generated the table itself" "$rc" 0
	MM=$W/no-edge.$flavour
	mkdir -p "$MM"
	libcuda_copy "$MM/" && cp "$L"/*.h "$L/Version.map" "$L/version_map.awk" "$MM/"
	sed "s/cuda_core\.$flavour//" "$L/Makefile" >"$MM/Makefile"
	if grep -q "cuda_core\.$flavour" "$MM/Makefile"; then
		bad "the $flavour edge is gone from the copied Makefile"
	else
		ok "the $flavour edge is gone from the copied Makefile"
	fi
	FD2=$W/no-edge-obj.$flavour
	mkdir -p "$FD2"
	(cd "$MM" && MAKEOBJDIR="$FD2" make "cuda_core.$flavour") \
	    >"$W/no-edge-$flavour.log" 2>&1
	rc=$?
	if [ "$rc" -ne 0 ]; then
		ok "the $flavour flavour needs the edge to the generated table"
	else
		bad "the $flavour flavour needs the edge to the generated table (rc=$rc)"
	fi
done
FO=$W/fresh-obj.pico
awk '!/^\tPROC_ENTRY\([A-Za-z_][A-Za-z0-9_]*\),$/ { bad = 1 }
    END { exit bad }' "$FO/cuda_exports.inc"
rc=$?
expect_rc "the generated include holds one table entry per line" "$rc" 0
# A failed generation leaves no include behind: the recipe writes a
# temporary file and renames it only when the parser succeeds, so the next
# build regenerates the whole table instead of compiling an empty one.  The
# include of an earlier good run is stale after a failed run, and it must be
# gone too.
SI=$W/stale-include
mkdir -p "$SI"
libcuda_copy "$SI/" && cp "$L"/*.h "$L/Makefile" "$L/Version.map" "$L/version_map.awk" "$SI/"
(cd "$SI" && MAKEOBJDIR="$SI" make "$SI/cuda_exports.inc") \
    >"$SI/first.log" 2>&1
rc=$?
expect_rc "the good parser generates the include" "$rc" 0
[ -s "$SI/cuda_exports.inc" ]
rc=$?
expect_rc "the generated include is there before the failure" "$rc" 0
printf 'BEGIN { exit 1 }\n' >"$SI/version_map.awk"
# The rule runs again when a prerequisite is newer than the include.  The
# file system keeps the time of a file to a second, so the wait is one
# second.
sleep 1
touch "$SI/Version.map"
(cd "$SI" && MAKEOBJDIR="$SI" make) >"$SI/fail.log" 2>&1
rc=$?
if [ "$rc" -ne 0 ]; then
	ok "the build fails when the generation fails"
else
	bad "the build fails when the generation fails (rc=$rc)"
	sed -n '1,20p' "$SI/fail.log"
fi
[ ! -e "$SI/cuda_exports.inc" ]
rc=$?
expect_rc "a failed generation leaves no include behind" "$rc" 0
[ ! -e "$SI/cuda_exports.inc.tmp" ]
rc=$?
expect_rc "a failed generation leaves no temporary file behind" "$rc" 0
# Every path the recipe expands is quoted: an object directory that carries
# a shell command is a path and not a command.  The object directory is
# made first, so that the creation of it is not what is measured.
IJ=$W/injection
mkdir -p "$IJ/obj; touch $IJ/pwned #/#" "$IJ/#"
cp "$L/Makefile" "$L/Version.map" "$L/version_map.awk" "$IJ/"
# The rule is asked for by the target that make expands the object directory
# into, so the recipe of the generated include really runs.  A target that
# make does not know makes the build fail before the recipe, and the absence
# of the command then says nothing at all.
(cd "$IJ" && MAKEOBJDIR="$IJ/obj; touch $IJ/pwned #" make \
    "#/cuda_exports.inc") >"$IJ/log" 2>&1
rc=$?
expect_rc "the generated include builds in an object directory that carries a command" \
    "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$IJ/log"
grep -q 'version_map.awk' "$IJ/log"
rc=$?
expect_rc "the recipe of the generated include ran" "$rc" 0
if [ -n "$(find "$IJ" -name 'cuda_exports.inc' -size +0 -print -quit \
    2>/dev/null)" ]; then
	ok "the generated include is there after the build"
else
	bad "the generated include is there after the build"
fi
[ ! -e "$IJ/pwned" ]
rc=$?
expect_rc "an object directory that carries a command does not run it" "$rc" 0
# The check above has teeth: the same build with the quoting of the paths
# removed runs the command of the object directory.
IM=$W/injection-mutant
mkdir -p "$IM/obj; touch $IM/pwned #/#" "$IM/#"
cp "$L/Makefile" "$L/Version.map" "$L/version_map.awk" "$IM/"
python3 -I - "$IM/Makefile" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
old = '> "${.OBJDIR}/cuda_exports.inc.tmp"'
new = '> ${.OBJDIR}/cuda_exports.inc.tmp'
assert old in text, "the recipe does not write the temporary file as quoted"
open(path, "w").write(text.replace(old, new, 1))
PY
rc=$?
expect_rc "the unquoted recipe mutant changed the Makefile" "$rc" 0
(cd "$IM" && MAKEOBJDIR="$IM/obj; touch $IM/pwned #" make \
    "#/cuda_exports.inc") >"$IM/log" 2>&1
if [ -e "$IM/pwned" ]; then
	ok "the unquoted recipe runs the command of the object directory"
else
	bad "the unquoted recipe runs the command of the object directory"
	sed -n '1,20p' "$IM/log"
fi
cp "$L/version_map.awk" "$SI/version_map.awk"
(cd "$SI" && MAKEOBJDIR="$SI" make "$SI/cuda_exports.inc") \
    >"$SI/ok.log" 2>&1
rc=$?
expect_rc "the restored parser regenerates the include" "$rc" 0
grep -q 'PROC_ENTRY(cuInit)' "$SI/cuda_exports.inc" &&
    grep -q 'PROC_ENTRY(cuDeviceGetCount)' "$SI/cuda_exports.inc"
rc=$?
expect_rc "the regenerated include holds the whole table" "$rc" 0
map_exports "$L/Version.map" | grep -v '^cuGetProcAddress$' | sort \
    >"$W/include-names.expected"
sed -n 's/^\tPROC_ENTRY(\([A-Za-z_][A-Za-z0-9_]*\)),$/\1/p' \
    "$FO/cuda_exports.inc" | sort >"$W/include-names.actual"
cmp -s "$W/include-names.expected" "$W/include-names.actual"
rc=$?
expect_rc "the generated include names every exported entry point but the legacy row" "$rc" 0
# The proc-table version rule belongs to the library, not to the parser: the
# parser only knows which names are exported.
# The proc-table version rule belongs to the library, not the parser: the
# parser only knows which names are exported.  The rule itself is checked by
# behaviour, in the api_test: a lookup below the introduction version must
# return the four-argument form and a lookup at it the five-argument one.
grep -q 'CU_GET_PROC_ADDRESS_V2_MIN_VERSION' "$L/cuda_core.c"
rc=$?
expect_rc "the library names the proc-address introduction version" "$rc" 0
awk '/^static const proc_export proc_exports\[\] = \{/{inside=1;next}
    inside && /^\};/{exit} inside { print }' "$L/cuda_core.c" \
    >"$W/proc-table.body"
sed -n '1p' "$W/proc-table.body" >"$W/proc-table.first"
printf '#include "cuda_exports.inc"\n' >"$W/proc-table.expected"
cmp -s "$W/proc-table.first" "$W/proc-table.expected"
rc=$?
expect_rc "proc lookup table is generated from Version.map" "$rc" 0
sed -n '2,$p' "$W/proc-table.body" >"$W/proc-table.handwritten"
[ "$(wc -l <"$W/proc-table.handwritten" | tr -d ' ')" = 2 ] &&
    grep -q 'cuGetProcAddress_v2' "$W/proc-table.handwritten" &&
    grep -q 'cuGetProcAddress' "$W/proc-table.handwritten"
rc=$?
expect_rc "the only hand-written table row is the legacy cuGetProcAddress entry" "$rc" 0
[ "$(awk 'NF >= 3 && $3 !~ /@@CUDA_1.0$/ { n++ } END { print n + 0 }' \
    "$W/nm.out" 2>/dev/null)" = 0 ]
rc=$?
expect_rc "every defined dynamic symbol carries CUDA_1.0" "$rc" 0
if [ -f "$LIB" ]; then
	readelf -d "$LIB" >"$W/lib-dynamic.out" 2>"$W/lib-dynamic.err"
	rc=$?
else
	rc=1
fi
expect_rc "readelf can inspect libcuda.so.1 dependencies" "$rc" 0
awk '/NEEDED/ { gsub(/[][]/, "", $NF); print $NF }' "$W/lib-dynamic.out" \
    2>/dev/null | sort >"$W/needed.actual"
printf '%s\n' libc.so.7 libthr.so.3 | sort >"$W/needed.expected"
cmp -s "$W/needed.actual" "$W/needed.expected"
rc=$?
expect_rc "libcuda needs only base libc and libthr (no Linux dependency)" "$rc" 0
if [ -x "$INFO" ]; then
	readelf -d "$INFO" >"$W/info-dynamic.out" 2>"$W/info-dynamic.err"
	rc=$?
else
	rc=1
fi
expect_rc "readelf can inspect cuda-native-info dependencies" "$rc" 0
awk '/NEEDED/ { print $NF }' "$W/info-dynamic.out" 2>/dev/null |
    grep -Ei 'linux|nvidia|cuda\.so\.[^1]' &&
    bad "cuda-native-info has an unexpected dependency" || ok "cuda-native-info has no Linux or NVIDIA binary dependency"

