#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Native CUDA C1.4a.  Build and test a FRESH COPY OF THE INDEX,
# never the working tree.  Stage every new file and every edit before running.
# TMPDIR must name an existing scratch directory; never use the system /tmp.
#
# Speed.  The objects of the library are made once for each set of flags and
# shared by every test program and every mutant (cc_cache.sh), and units that do
# not depend on each other run beside each other as jobs (par_frame.sh); their
# output is printed in the order of a run one after the other.  LIBCUDA_TEST_JOBS is how many
# run at the same time (default 8; never more than the CPUs, and fewer when the
# load of the machine is near 32).

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "libcuda_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
W=$(mktemp -d "$TMPDIR/libcuda-test.XXXXXXXX") || exit 99
JOB_ORDER=
JOBTAG=
trap 'jobs_kill; rm -rf "$W"' EXIT INT TERM
unset CUDA_NATIVE_BACKEND CUDA_NATIVE_FAKE_PROFILE CUDA_VISIBLE_DEVICES
unset CUDA_NATIVE_FAKE_ENUM_DELAY_MS CUDA_NATIVE_FAKE_UUID_ERROR
unset CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE

PASS=0
FAIL=0
SKIP=0
jobs_flush_main() { :; }	# until the jobs are set up (below)
# What the jobs of the lines before printed comes first: a line of the main
# program waits for the jobs it started before (see jobs_flush).
ok() { jobs_flush_main; PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { jobs_flush_main; FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
skip() { jobs_flush_main; SKIP=$((SKIP + 1)); printf 'skip %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
run_case() {	# run_case NAME COMMAND [ARG ...]; retain output in the transcript
	_name=$1
	shift
	"$@" >"$W/case.out.$JOBTAG" 2>&1
	_rc=$?
	cat "$W/case.out.$JOBTAG"
	expect_rc "$_name" "$_rc" 0
}
map_exports() {	# map_exports VERSION_MAP; one exported symbol per line
	awk '/^CUDA_1\.0 \{/{inside=1;next} /^\};/{inside=0}
	    inside && $1 ~ /^[A-Za-z_][A-Za-z0-9_]*;$/ { sub(/;$/, "", $1); print $1 }' "$1"
}

# ---- fresh copy and base toolchain ---------------------------------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
rc=$?
expect_rc "fresh copy of the staged tree" "$rc" 0
[ -f "$SRC/lib/libcuda/cuda_core.c" ] && [ -f "$SRC/tests/libcuda/api_test.c" ] &&
    [ -f "$SRC/tests/libcuda_test.sh" ]
rc=$?
expect_rc "the staged copy contains the library, tests and runner" "$rc" 0
[ "$rc" -eq 0 ] || { cat "$W/checkout.log"; exit 98; }
L=$SRC/lib/libcuda
T=$SRC/tests/libcuda
# The sources of the library: the list of its Makefile, read by the helper,
# so that the test and the build agree on what the library is made of.
LIBCUDA_SRCS=
_sources=`sh "$SRC/lib/cuda-native/sources.sh" libcuda "$SRC"` || {
	echo "libcuda_test: the sources of libcuda are not in the tree" >&2
	exit 98
}
for _f in $_sources; do
	LIBCUDA_SRCS="$LIBCUDA_SRCS $SRC/$_f"
done
# The sources of the library, copied into a tree of a mutant: the same
# names, flat, as the copies of the sources have always been.
libcuda_copy() {	# libcuda_copy TREE
	for _f in $LIBCUDA_SRCS; do
		cp "$_f" "$1" || {
			echo "libcuda_test: the copy of $_f into $1 failed" >&2
			exit 98
		}
	done
	# Flatten the assembler source with its header. The libcuda compiler
	# also includes that header relative to its own source directory.
	mkdir -p "$1/../cuda-native/ptxas" &&
	    cp "$SRC/lib/cuda-native/ptxas/ptx_lower.h" "$1/../cuda-native/ptxas/" &&
	    cp "$SRC/lib/cuda-native/ptxas/ptx_lower.h" \
	    "$SRC/lib/cuda-native/ptxas/ptx_lower_ops.h" \
	    "$SRC/lib/cuda-native/ptxas/ptx_lower_mma.h" "$1/" || exit 98
	# The headers of the cubin reader the sources include.
	for _f in cncubin.h cnfatbin.h cnfatbin_wire.h cn_names.h; do
		cp "$SRC/lib/cuda-native/fatbin/$_f" "$1" || {
			echo "libcuda_test: the copy of $_f into $1 failed" >&2
			exit 98
		}
	done
}
# The sources of the library in a tree of a mutant: the same names, in the
# tree of the mutant.
libcuda_sources_in() {	# libcuda_sources_in TREE
	for _f in $LIBCUDA_SRCS; do
		printf '%s\n' "$1/`basename "$_f"`"
	done
}
SDK=$SRC/lib/cuda-native/sdk/include
SCHEMA=$L/schema/cuda-native-info-1.schema.json
# The sources of the tool: the list the Makefile of the tool builds, one
# place, so that no recipe builds the tool from a list of its own.
INFO_SRCS="$L/cuda-native-info/cuda-native-info.c \
	$L/cuda-native-info/cuda-native-info-query.c \
	$L/cuda-native-info/cuda-native-info-output.c \
	$L/cuda-native-info/escape.c $L/cuda_version.c $L/cuda_uuid.c"
# The native provider of the library talks to libnvrm, and it reads the
# public header of it: the header is in the tree next to the library, and
# it needs no NVIDIA header of its own.
NVRM_INC=$SRC/lib/libnvrm/include

# The objects of the library made once for each set of flags, and jobs that run
# beside each other (par_frame.sh).
PAR_LIB_SRCS=$LIBCUDA_SRCS
PAR_SKIP_DIR=$T
PAR_JOBS_REQUEST=${LIBCUDA_TEST_JOBS:-}
. "$HERE/par_frame.sh"

ld --version 2>&1 | grep -q LLD
rc=$?
expect_rc "base linker is LLD" "$rc" 0
cc --version | head -1
c++ --version | head -1

# ---- BSD make builds ------------------------------------------------------
O=$W/obj
mkdir -p "$O/lib" "$O/info" "$W/bin"
(cd "$L" && MAKEOBJDIR="$O/lib" make -j "$JOBS" CUDA_NATIVE_TESTING=yes) >"$W/build-lib.log" 2>&1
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
awk '{ print } $0 == "\t\tcuInit;" { print "\t\tcuSyntheticExportProbe;" }' \
    "$L/Version.map" >"$EM/Version.map"
grep -q '^		cuSyntheticExportProbe;$' "$EM/Version.map" &&
    ! cmp -s "$EM/Version.map" "$L/Version.map"
rc=$?
expect_rc "an added Version.map global was planted for the man-link check" "$rc" 0
(cd "$EM" && make -V CUDA_FUNCS) >"$EM/make-funcs.raw" 2>"$EM/make-funcs.err"
rc=$?
if [ "$rc" -eq 0 ]; then
	tr -s '[:space:]' '\n' <"$EM/make-funcs.raw" | sed '/^$/d' |
	    grep -Fxq cuSyntheticExportProbe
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
[ "$(grep -c -F "$oracle_pattern" "$SRC/tests/libcuda_test.sh")" = 1 ]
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

# ---- C, C++ and version oracles ------------------------------------------
CFLAGS="-std=gnu11 -Wall -Wextra -Werror -I$NVRM_INC -I$SRC/lib/cuda-native/fatbin"
cc $CFLAGS -I"$L" "$T/ptx_upload_test.c" "$O/lib/libcuda.a" -lthr \
    -o "$W/bin/ptx_upload_test" && "$W/bin/ptx_upload_test" >"$W/upload.ptx"
expect_rc "PTX upload keeps the initializer bytes and hides them from the compiler" "$?" 0

cc $CFLAGS -pthread -I"$W" -I"$SDK" -I"$T" "$T/api_test.c" -L"$O/lib" -lcuda -lthr \
    -o "$W/bin/api_test" >"$W/build-api.log" 2>&1
rc=$?
expect_rc "api_test compiles against the shared library" "$rc" 0
# The thread sanitizer of the base compiler: the stress case runs under it,
# so the publication order of the registry is checked with a race detector
# too.  The library sources are compiled into the test binary, so the
# detector sees the registry itself and not only the test.
#
# The support of the compiler for the flag is probed on its own.  A compiler
# without the flag is a skip, said with the reason; a build of the project
# sources that fails is a failure.  A compiler that takes the flag and
# cannot link the runtime has failed for a reason of its own: that is a
# failure of the toolchain and not a compiler without the feature.  The three
# are never the same answer.
tsan_build() {	# tsan_build CC LOG ARGS...
	# 0 built, 1 no flag, 2 build failed, 3 the link probe failed,
	# 4 the compile probe failed for another reason
	_cc=$1
	_log=$2
	shift 2
	printf 'int main(void) { return 0; }\n' >"$W/tsan-probe.c"
	# The probe is compiled without the flag first.  A compiler that
	# cannot compile the probe at all has failed for a reason of its
	# own, and that is never a compiler without the feature.
	if ! "$_cc" -c "$W/tsan-probe.c" -o "$W/tsan-probe.o" \
	    >"$_log.probe" 2>&1; then
		return 4
	fi
	# The flag is probed by compiling alone.  Only a compiler that says
	# it does not know the flag is a compiler without the feature: any
	# other failure is a failure of the toolchain, and it is reported
	# with the output of the compiler.
	if ! "$_cc" -fsanitize=thread -c "$W/tsan-probe.c" \
	    -o "$W/tsan-probe.o" >"$_log.flag" 2>&1; then
		cat "$_log.flag" >>"$_log.probe"
		if grep -qiE 'unrecogni[sz]ed|not recogni[sz]ed|unknown|unsupported|invalid|not supported' \
		    "$_log.flag" &&
		    grep -qiE 'fsanitize|option|argument|flag|command-line' \
		    "$_log.flag"; then
			return 1
		fi
		return 4
	fi
	# The runtime is probed by linking: a compiler that takes the flag
	# and cannot link the runtime has failed for a reason of its own.
	if ! "$_cc" -fsanitize=thread "$W/tsan-probe.c" -o "$W/tsan-probe" \
	    >>"$_log.probe" 2>&1; then
		return 3
	fi
	if "$_cc" -fsanitize=thread "$@" >"$_log" 2>&1; then
		return 0
	fi
	return 2
}
tsan_build cc "$W/build-tsan.log" -pthread -I"$W" -I"$O/lib" -I"$L" \
    -I"$SDK" -I"$T" -I"$NVRM_INC" -I"$SRC/lib/cuda-native/fatbin" \
    "$T/api_test.c" $LIBCUDA_SRCS -lthr -o "$W/bin/api_test_tsan"
case $? in
0)
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
	    "$W/bin/api_test_tsan" init-stress >"$W/tsan-stress.out" 2>&1
	rc=$?
	cat "$W/tsan-stress.out"
	expect_rc "the thread sanitizer build of the stress case is clean" "$rc" 0
	if grep -q 'WARNING: ThreadSanitizer' "$W/tsan-stress.out"; then
		bad "the thread sanitizer reports no data race in the registry"
	else
		ok "the thread sanitizer reports no data race in the registry"
	fi
	# The provider that is in use is read while the first initialization
	# runs: the getter and the selection of the provider must not race.
	# The enumeration of the fake provider waits, so the two threads are
	# in flight together.
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_ENUM_DELAY_MS=50 \
	    "$W/bin/api_test_tsan" provider-race >"$W/tsan-provider.out" 2>&1
	rc=$?
	cat "$W/tsan-provider.out"
	expect_rc "the thread sanitizer build of the provider race case is clean" \
	    "$rc" 0
	if grep -q 'WARNING: ThreadSanitizer' "$W/tsan-provider.out"; then
		bad "the thread sanitizer reports no data race in the provider in use"
		sed -n '1,40p' "$W/tsan-provider.out"
	else
		ok "the thread sanitizer reports no data race in the provider in use"
	fi
	;;
1)
	skip "the base compiler has no thread sanitizer: the race check is skipped"
	sed -n '1,5p' "$W/build-tsan.log.probe"
	;;
4)
	bad "the thread sanitizer probe failed: the compiler cannot compile the probe"
	sed -n '1,20p' "$W/build-tsan.log.probe"
	;;
2)
	bad "the thread sanitizer build of the project sources fails"
	sed -n '1,20p' "$W/build-tsan.log"
	;;
3)
	bad "the thread sanitizer probe failed: the toolchain cannot link the runtime"
	sed -n '1,20p' "$W/build-tsan.log.probe"
	;;
esac
# The classification of a sanitizer build is checked on its own: a compiler
# that takes the flag but fails on the project sources is a failure and not a
# skip.  The wrapper below takes the flag and compiles the probe alone.
cat >"$W/tsan-broken-cc" <<'EOF'
#!/bin/sh
# A compiler that accepts the sanitizer flag and fails on every source of
# the project: the probe compiles alone, the build of the test does not.
for arg in "$@"; do
	case $arg in
	*tsan-probe.c) ;;
	*.c) exit 1 ;;
	esac
done
exec cc "$@"
EOF
chmod +x "$W/tsan-broken-cc"
tsan_build "$W/tsan-broken-cc" "$W/build-tsan-broken.log" \
    -pthread -I"$W" "$T/api_test.c" -o "$W/bin/api_test_broken"
rc=$?
[ "$rc" -eq 2 ]
rc=$?
expect_rc "a sanitizer build that fails on the project sources is a failure, not a skip" "$rc" 0
# The probe is classified on its own: a compiler that does not take the
# flag is a skip, with the reason, and a compiler that takes the flag and
# cannot link the runtime is a failure of the toolchain, never a skip.
cat >"$W/tsan-no-flag-cc" <<'EOF'
#!/bin/sh
# A compiler that does not know the sanitizer flag.
for arg in "$@"; do
	case $arg in
	-fsanitize=*)
		echo "error: unsupported option '$arg'" >&2
		exit 1
		;;
	esac
done
exec cc "$@"
EOF
chmod +x "$W/tsan-no-flag-cc"
tsan_build "$W/tsan-no-flag-cc" "$W/build-tsan-noflag.log" \
    -pthread -I"$W" "$T/api_test.c" -o "$W/bin/api_test_noflag"
rc=$?
[ "$rc" -eq 1 ]
rc=$?
expect_rc "a compiler without the sanitizer flag is a skip" "$rc" 0
cat >"$W/tsan-no-link-cc" <<'EOF'
#!/bin/sh
# A compiler that takes the sanitizer flag and compiles, but cannot link the
# sanitizer runtime: the link of the probe fails.  The compile branch drops
# the sanitizer flag and keeps the compile-only flag, so the case does not
# depend on the host compiler supporting the sanitizer at all, and the
# compile branch compiles and does not link.
mode=link
count=$#
index=0
while [ "$index" -lt "$count" ]; do
	arg="$1"
	shift
	case $arg in
	-c) mode=compile; set -- "$@" "-c" ;;
	-fsanitize=*) ;;
	*) set -- "$@" "$arg" ;;
	esac
	index=$((index + 1))
done
if [ "$mode" = compile ]; then
	exec cc "$@"
fi
echo "ld: error: cannot find the sanitizer runtime" >&2
exit 1
EOF
chmod +x "$W/tsan-no-link-cc"
tsan_build "$W/tsan-no-link-cc" "$W/build-tsan-nolink.log" \
    -pthread -I"$W" "$T/api_test.c" -o "$W/bin/api_test_nolink"
rc=$?
[ "$rc" -eq 3 ]
rc=$?
expect_rc "a compiler that cannot link the sanitizer runtime is a failure, not a skip" "$rc" 0
# The case above has teeth: the compile branch of the fake compiler has to
# keep the compile-only flag.  A host compiler that compiles and does not
# link refuses a link, so a fake compiler that drops the flag fails the
# probe of the compile and the case reports the wrong answer.
real_cc=$(command -v cc)
mkdir -p "$W/compile-only"
cat >"$W/compile-only/cc" <<EOF
#!/bin/sh
# A host compiler that compiles and does not link: it succeeds only when
# the compile-only flag is there.
for arg in "\$@"; do
	case \$arg in
	-c) exec "$real_cc" "\$@" ;;
	esac
done
echo "cc: error: this compiler compiles and does not link" >&2
exit 1
EOF
chmod +x "$W/compile-only/cc"
PATH="$W/compile-only:$PATH" tsan_build "$W/tsan-no-link-cc" \
    "$W/build-tsan-nolink-compile.log" \
    -pthread -I"$W" "$T/api_test.c" -o "$W/bin/api_test_nolink"
rc=$?
[ "$rc" -eq 3 ]
rc=$?
expect_rc "the fake compiler keeps the compile-only flag" "$rc" 0
# A compiler that does not know the flag says it in the spelling of the
# compiler of the host: the probe has to recognize both spellings, or it
# reports a build failure where the answer is a skip.
cat >"$W/tsan-unknown-flag-cc" <<'EOF'
#!/bin/sh
# A compiler that does not know the sanitizer flag, in the spelling of the
# compiler of the host.
for arg in "$@"; do
	case $arg in
	-fsanitize=*)
		echo "cc: error: option '$arg' is not recognized" >&2
		exit 1
		;;
	esac
done
exec cc "$@"
EOF
chmod +x "$W/tsan-unknown-flag-cc"
tsan_build "$W/tsan-unknown-flag-cc" "$W/build-tsan-unknown.log" \
    -pthread -I"$W" "$T/api_test.c" -o "$W/bin/api_test_unknown"
rc=$?
[ "$rc" -eq 1 ]
rc=$?
expect_rc "a compiler that does not recognize the sanitizer flag is a skip" "$rc" 0
cat >"$W/tsan-dead-cc" <<'EOF'
#!/bin/sh
# A compiler that cannot compile anything: the probe of the sanitizer flag
# fails for a reason that has nothing to do with the flag.
echo "cc: error: the compiler cannot compile" >&2
exit 1
EOF
chmod +x "$W/tsan-dead-cc"
tsan_build "$W/tsan-dead-cc" "$W/build-tsan-dead.log" \
    -pthread -I"$W" "$T/api_test.c" -o "$W/bin/api_test_dead"
rc=$?
[ "$rc" -eq 4 ]
rc=$?
expect_rc "a compiler that cannot compile the probe is a failure, not a skip" "$rc" 0
cc $CFLAGS -I"$L" -I"$SDK" -I"$T" "$T/version_test.c" "$L/cuda_version.c" \
    -o "$W/bin/version_test" >"$W/build-version.log" 2>&1
rc=$?
expect_rc "version_test compiles against the one shared parser" "$rc" 0
c++ -std=c++11 -Wall -Wextra -Werror -I"$SDK" "$T/header_test.cpp" \
    -L"$O/lib" -lcuda -o "$W/bin/header_test" >"$W/build-header.log" 2>&1
rc=$?
expect_rc "cuda.h compiles as C++ and links with C linkage" "$rc" 0
API=$W/bin/api_test
# The provider and the profile lists come from the library, not from a
# literal of the test: the names are the library's to choose.
"$API" providers >"$W/providers.out" 2>&1
rc=$?
expect_rc "the library reports its provider and profile names" "$rc" 0
library_providers=$(awk '/^provider /{ if (n++) printf ", "; printf "%s", $2 }' \
    "$W/providers.out")
library_synthetic=$(sed -n 's/^synthetic //p' "$W/providers.out")
library_native=$(sed -n 's/^native //p' "$W/providers.out")
library_profiles=$(awk '/^profile /{ if (n++) printf ","; printf "%s", $2 }' \
    "$W/providers.out")
library_default_profile=$(sed -n 's/^default-profile //p' "$W/providers.out")
library_hint=$(sed -n 's/^hint //p' "$W/providers.out")
library_default_backend=$(sed -n 's/^default-backend //p' "$W/providers.out")
[ -n "$library_providers" ] && [ -n "$library_synthetic" ] &&
    [ -n "$library_profiles" ] && [ -n "$library_hint" ] &&
    [ -n "$library_default_backend" ]
rc=$?
expect_rc "the library names its providers, its profiles and its advice" "$rc" 0
# The number of devices the registry holds is a macro of the header of the
# library: the program below prints it, so the test names no number of its
# own and a change of the limit is followed by the test.
cat >"$W/limit.c" <<'EOF'
/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The number of devices the registry holds: the macro of the header of the
 * library, so the test names no number of its own.
 */
#include <stdio.h>

#include "cuda_internal.h"

int
main(void)
{
	printf("%d\n", CUDA_NATIVE_MAX_PHYSICAL_DEVICES);
	return (0);
}
EOF
limit_of() {	# limit_of NAME TREE; the number of devices the tree holds
	cc $CFLAGS -I"$2" -I"$SDK" "$W/limit.c" -o "$W/bin/limit-$1" \
	    >"$W/build-limit-$1.log" 2>&1 || return 1
	"$W/bin/limit-$1"
}
registry_limit=$(limit_of production "$L")
rc=$?
expect_rc "the limit of the registry comes from the header of the library" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$W/build-limit-production.log"
# The selection that is over the limit: the limit of the registry plus one
# profile.  The profile is one the library names.
first_profile=${library_profiles%%,*}
over_limit_profiles=$(python3 -I -c 'import sys
print(",".join([sys.argv[1]] * (int(sys.argv[2]) + 1)))' \
    "$first_profile" "$registry_limit")
run_case "the version parser and formatter assertions" "$W/bin/version_test"
run_case "C++ header and pre-initialization context check" "$W/bin/header_test"
# The probe of the next test boot: it runs the memory API on every GPU the
# library enumerates.  Here it runs on the synthetic devices, so the probe
# is proved without hardware and without a driver.
cc $CFLAGS -pthread -I"$SDK" -o "$W/bin/cuda_mem_probe" \
    "$T/cuda_mem_probe.c" -L"$O/lib" -lcuda -lthr \
    >"$W/build-probe.log" 2>&1
rc=$?
expect_rc "the memory probe of the test boot builds" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-probe.log"
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake "$W/bin/cuda_mem_probe" \
	    >"$W/probe.out" 2>&1
	rc=$?
	cat "$W/probe.out"
	expect_rc "the memory probe of the test boot passes on the synthetic devices" \
	    "$rc" 0
	grep -q '^PASS .* mem_alloc' "$W/probe.out" &&
	    grep -q '^PASS .* memcpy_dtoh' "$W/probe.out" &&
	    grep -q '^PASS .* mem_free' "$W/probe.out"
	rc=$?
	expect_rc "the probe allocated, copied and freed on the synthetic devices" \
	    "$rc" 0
	if grep -q '^FAIL' "$W/probe.out"; then
		bad "the memory probe of the test boot reports no failed step"
	else
		ok "the memory probe of the test boot reports no failed step"
	fi
fi
# The launch probe of the next test boot (row cuda-native-launch): it compiles two PTX kernels with the PTX
# compiler, loads and launches them through libcuda and checks every element.  The libcuda fake backend runs no
# kernel, so here the probe runs with --launch-only: every step up to the launch is proved, the check of the data is
# not run and says so (NOTRUN), and the run with the check on is proved to FAIL on the fake backend, so a launch that
# wrote nothing can never pass.  The probe is built here, and the suite does not claim more than that.
LP=$T/cuda_launch_probe
cc $CFLAGS -pthread -I"$SDK" -o "$W/bin/cuda_launch_probe" \
    "$LP.c" -L"$O/lib" -lcuda -lthr -lm \
    >"$W/build-launch-probe.log" 2>&1
rc=$?
expect_rc "the launch probe of the test boot builds" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-launch-probe.log"
if [ "$rc" -eq 0 ]; then
	LPB="env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH=$O/lib $W/bin/cuda_launch_probe"
	lp_run() {	# lp_run NAME WANT_RC ARGS...: run the probe, keep its output in $W/lp-NAME.out
		_lp_name=$1; _lp_want=$2; shift 2
		$LPB "$@" >"$W/lp-$_lp_name.out" 2>&1
		_lp_rc=$?
		expect_rc "launch probe: $_lp_name exits $_lp_want" "$_lp_rc" "$_lp_want"
	}
	lp_has() {	# lp_has NAME PATTERN WHAT
		if grep -q -- "$2" "$W/lp-$1.out"; then ok "launch probe: $3"; else
			bad "launch probe: $3"; sed -n '1,12p' "$W/lp-$1.out"; fi
	}
	# a stand-in compiler: it answers NVPTXIMG 1 and nothing more (the fake backend does not run an image)
	cat >"$W/stub-compiler.sh" <<'EOF'
#!/bin/sh
cat > /dev/null
printf 'NVPTXIMG 1\nentry stub 0 0 0 0\n'
EOF
	chmod 755 "$W/stub-compiler.sh"
	lp_run stub 0 --compiler "$W/stub-compiler.sh" --launch-only
	lp_has stub '^PASS saxpy compile: ' "the compiler step passes with a compiler that answers NVPTXIMG 1"
	lp_has stub '^PASS saxpy launch: cuLaunchKernel accepted 4096 blocks of 256 threads' "saxpy launches 4096 blocks of 256 threads (1M floats)"
	lp_has stub '^PASS revblock synchronize: ' "revblock reaches cuCtxSynchronize"
	lp_has stub '^NOTRUN saxpy verify: .*(--launch-only)' "the check of the data is NOTRUN with its reason, never PASS"
	if grep -q '^PASS .* verify' "$W/lp-stub.out"; then
		bad "launch probe: a backend that runs no kernel never passes the check of the data"
	else
		ok "launch probe: a backend that runs no kernel never passes the check of the data"
	fi
	lp_has stub '^SUMMARY: 21 passed, 0 failed, 4 not run' "the summary counts the unchecked data and local sizes of the three kernels as not run"
	lp_has stub '^PASS privarr launch: cuLaunchKernel accepted 4096 blocks of 256 threads' "the private-array kernel launches 4096 blocks of 256 threads"
	lp_has stub '^NOTRUN privarr local_size: .*(--launch-only)' "the local size of the image is NOTRUN with its reason on a backend that runs no kernel"
	# the check of the data is real: without --launch-only the fake backend (it writes nothing) FAILs every element
	lp_run nocheck 1 --compiler "$W/stub-compiler.sh"
	lp_has nocheck '^FAIL saxpy verify: 1048576 of 1048576 elements wrong' "without --launch-only a launch that wrote nothing fails the check of every element"
	lp_has nocheck '^FAIL revblock verify: 1048576 of 1048576 elements wrong, the first at 0: got 0xa5a5a5a5' "the second kernel fails the same way and the output shows the pattern it started with"
	lp_has nocheck '^FAIL privarr local_size: the function reports 0 bytes of local memory for each thread, the kernel needs 1024' "a function whose image reports no local memory fails the size check of the private-array kernel"
	# every error path of the probe, each driven
	$LPB --launch-only >"$W/lp-nocompiler.out" 2>&1
	expect_rc "launch probe: no compiler named exits 1" "$?" 1
	lp_has nocompiler '^FAIL saxpy compile: no PTX compiler: give --compiler PATH or set CUDA_NATIVE_PTX_COMPILER' "no compiler named is a FAIL that says how to name one"
	lp_run missing 1 --compiler "$W/no-such-compiler" --launch-only
	lp_has missing '^FAIL saxpy compile: the PTX compiler .*no-such-compiler is not executable: ' "a compiler that is not there is a FAIL that names it"
	lp_has missing '^FAIL revblock compile: ' "the second kernel is reported too, not skipped"
	printf '#!/bin/sh\ncat > /dev/null\necho "7:3: the instruction fma is not supported yet" >&2\nexit 1\n' >"$W/refuse-compiler.sh"
	chmod 755 "$W/refuse-compiler.sh"
	lp_run refuse 1 --compiler "$W/refuse-compiler.sh" --launch-only
	lp_has refuse '^FAIL saxpy compile: .* refused the kernel: 7:3: the instruction fma is not supported yet' "a compiler that refuses the kernel is a FAIL with its own message"
	printf '#!/bin/sh\ncat > /dev/null\necho garbage\n' >"$W/garbage-compiler.sh"
	chmod 755 "$W/garbage-compiler.sh"
	lp_run garbage 1 --compiler "$W/garbage-compiler.sh" --launch-only
	lp_has garbage '^FAIL saxpy compile: .* answered something that is not NVPTXIMG 1' "a compiler that answers something else is a FAIL"
	printf '#!/bin/sh\nexec 0<&-\nsleep 1\nexit 3\n' >"$W/early-compiler.sh"
	chmod 755 "$W/early-compiler.sh"
	printf '#!/bin/sh\nsleep 30\n' >"$W/hang-compiler.sh"
	chmod 755 "$W/hang-compiler.sh"
	lp_run hang 1 --compiler "$W/hang-compiler.sh" --launch-only --timeout 500
	lp_has hang '^FAIL saxpy compile: .* was killed at the deadline' "a compiler that never answers is killed at the deadline and the step fails"
	lp_has hang '^FAIL revblock compile: .* was killed at the deadline' "the deadline is per compile, so the second kernel is reported too"
	printf '#!/bin/sh\nexec >&- 2>&- 0<&-\nsleep 30\n' >"$W/close-compiler.sh"
	chmod 755 "$W/close-compiler.sh"
	lp_run close 1 --compiler "$W/close-compiler.sh" --launch-only --timeout 500
	lp_has close '^FAIL saxpy compile: .* was killed at the deadline' "a compiler that closes its pipes and stays alive is killed at the deadline too"
	lp_run badtimeout 2 --timeout 0
	# --sm is the target of the PTX that is compiled: a compiler that wants sm_80 gets it only with --sm 80
	printf '#!/bin/sh\ngrep -q "[.]target sm_80" || { echo "the PTX does not say .target sm_80" >&2; exit 1; }\nprintf "NVPTXIMG 1\\n"\n' >"$W/sm80-compiler.sh"
	chmod 755 "$W/sm80-compiler.sh"
	lp_run sm80 0 --compiler "$W/sm80-compiler.sh" --sm 80 --launch-only
	lp_run sm120 1 --compiler "$W/sm80-compiler.sh" --launch-only
	lp_has sm120 'the PTX does not say .target sm_80' "without --sm 80 the same compiler is refused the sm_120 PTX: the target is not fixed in the text"
	lp_run early 1 --compiler "$W/early-compiler.sh" --launch-only
	lp_has early '^FAIL saxpy compile: .* refused the kernel' "a compiler that closes its input and exits is a FAIL (the write to it is not a signal that ends the probe)"
	lp_run device 1 --compiler "$W/stub-compiler.sh" --launch-only --device 5
	lp_has device '^FAIL driver cuDeviceGet: cuDeviceGet returned CUDA_ERROR_INVALID_DEVICE' "a device ordinal that does not exist is a FAIL naming the driver call"
	# the runtime run: libcudart is built here and the probe registers saxpy, allocates, copies, launches and synchronizes
	# through it, on the fake devices
	mkdir -p "$O/rt"
	(cd "$SRC/lib/libcudart" && MAKEOBJDIR="$O/rt" LIBCUDA_OBJ="$O/lib" make) >"$W/build-rt.log" 2>&1
	expect_rc "libcudart builds for the launch probe" "$?" 0
	if [ -f "$O/rt/libcudart-native.so.13" ]; then
		RTLIB=$O/rt/libcudart-native.so.13
		env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$O/lib:$O/rt" "$W/bin/cuda_launch_probe" --compiler "$W/stub-compiler.sh" --launch-only --cudart "$RTLIB" >"$W/lp-rt.out" 2>&1
		expect_rc "launch probe: the runtime run exits 0 on the fake devices" "$?" 0
		lp_has rt '^PASS saxpy-rt register: ' "the fat binary and the host stub of saxpy register with the runtime"
		lp_has rt '^PASS saxpy-rt launch: cudaLaunchKernel accepted 4096 blocks of 256 threads' "cudaLaunchKernel accepts the launch through the runtime"
		lp_has rt '^PASS saxpy-rt synchronize: cudaDeviceSynchronize returned' "cudaDeviceSynchronize returns"
		lp_has rt '^NOTRUN saxpy-rt verify: ' "the runtime run does not pass a check of data the fake devices never wrote"
		env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$O/lib:$O/rt" "$W/bin/cuda_launch_probe" --compiler "$W/stub-compiler.sh" --cudart "$RTLIB" >"$W/lp-rt2.out" 2>&1
		expect_rc "launch probe: the runtime run with the check on fails on the fake devices" "$?" 1
		lp_has rt2 '^FAIL saxpy-rt verify: 1048576 of 1048576 elements wrong' "the check of the runtime run sees that nothing was written"
	fi
	lp_run norunt 1 --compiler "$W/stub-compiler.sh" --launch-only --cudart "$W/no-such-libcudart.so"
	lp_has norunt '^FAIL saxpy-rt dlopen: the runtime .*no-such-libcudart.so did not load' "a runtime library that does not load is a FAIL that names it"
	lp_run bogus 2 --bogus
	lp_has bogus "bad argument '--bogus'" "an unknown option is named"
	lp_run oddcount 2 --count 100
	lp_run zerocount 2 --count 0
	lp_run badsm 2 --sm abc
	lp_run bothjson 2 --json --jsonl
	lp_has bothjson 'exclude each other' "--json and --jsonl are refused together"
	lp_run help 0 --help
	lp_has help '^usage: cuda_launch_probe ' "--help prints the usage and exits 0"
	# the JSON forms follow the schema
	lp_run json 0 --json --compiler "$W/stub-compiler.sh" --launch-only
	lp_run jsonl 0 --jsonl --compiler "$W/stub-compiler.sh" --launch-only
	for _lp_f in json jsonl; do
		python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$T/schema/cuda-launch-probe-1.schema.json" "$W/lp-$_lp_f.out" >"$W/lp-$_lp_f.val" 2>&1
		expect_rc "launch probe: the --$_lp_f output follows the schema" "$?" 0
	done
	python3 -I -c 'import json,sys
last = json.loads(open(sys.argv[2]).read().splitlines()[-1])
d = json.load(open(sys.argv[1]))
assert last["version"] == d["version"] and last["tool"] == d["tool"]
v = d["version"]
ok = (d["passed"], d["failed"], d["not_run"]) == (21, 0, 4) and len(d["records"]) == 25 and v["string"] == "%d.%d.%d" % (v["major"], v["minor"], v["patch"])
sys.exit(0 if ok else 1)' "$W/lp-json.out" "$W/lp-jsonl.out"
	expect_rc "launch probe: --json counts 21 passed, 0 failed, 4 not run in 25 records; the version is a string and three integers and the --jsonl summary says the same" "$?" 0
	printf '{"schema_version":1,"kernel":"k","step":"s","status":"maybe","detail":"d"}\n' >"$W/lp-badrecord.json"
	python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$T/schema/cuda-launch-probe-1.schema.json" "$W/lp-badrecord.json" >/dev/null 2>&1
	rc=$?
	if [ "$rc" -ne 0 ]; then ok "launch probe: the schema refuses a status it does not define"; else bad "launch probe: the schema refuses a status it does not define"; fi
	# with the real compiler, when the run names one: the PTX of both kernels goes through nvptx-compile itself
	if [ -n "${LIBCUDA_TEST_PTX_COMPILER:-}" ] && [ -x "$LIBCUDA_TEST_PTX_COMPILER" ]; then
		lp_run real 0 --compiler "$LIBCUDA_TEST_PTX_COMPILER" --launch-only
		lp_has real '^PASS saxpy compile: .* bytes of NVPTXIMG 1' "the real nvptx-compile compiles saxpy (mad.rn.f32 included)"
		lp_has real '^PASS revblock compile: .* bytes of NVPTXIMG 1' "the real nvptx-compile compiles revblock (bar.sync and shared memory)"
	else
		skip "launch probe with the real nvptx-compile: LIBCUDA_TEST_PTX_COMPILER is not set to an executable; the probe's compile step is proved with stand-in compilers only"
	fi
fi
# The stream and virtual memory probe of the next test boot (row cuda-stream-event-vmm): saxpy on two streams ordered by
# an event, then through a mapped virtual memory range.  The fake backend runs no kernel, so here the probe runs with
# --launch-only: every call is proved, the check of the data is not run and says so (not-run), and the run with the check
# on is proved to FAIL on the fake backend, so a launch that wrote nothing can never pass.
SVP=$T/cuda_stream_vmm_probe
cc $CFLAGS -pthread -I"$SDK" -I"$T" -o "$W/bin/cuda_stream_vmm_probe" \
    "$SVP.c" "$T/cuda_stream_vmm_report.c" "$T/cuda_stream_vmm_steps.c" -L"$O/lib" -lcuda -lthr -lm \
    >"$W/build-svp.log" 2>&1
rc=$?
expect_rc "the stream and virtual memory probe of the test boot builds" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-svp.log"
if [ "$rc" -eq 0 ]; then
	# a stand-in compiler: it keeps the PTX it is given (the file SVP_PTX_OUT names) and answers NVPTXIMG 1
	cat >"$W/svp-compiler.sh" <<'EOF'
#!/bin/sh
cat > "${SVP_PTX_OUT:-/dev/null}"
printf 'NVPTXIMG 1\nentry stub 0 0 0 0\n'
EOF
	chmod 755 "$W/svp-compiler.sh"
	svp_run() {	# svp_run NAME WANT_RC ARGS...: run the probe, keep its output in $W/svp-NAME.out
		_svp_name=$1; _svp_want=$2; shift 2
		env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$O/lib" SVP_PTX_OUT="$W/svp-$_svp_name.ptx" "$W/bin/cuda_stream_vmm_probe" "$@" >"$W/svp-$_svp_name.out" 2>&1
		_svp_rc=$?
		expect_rc "stream and vmm probe: $_svp_name exits $_svp_want" "$_svp_rc" "$_svp_want"
	}
	svp_has() {	# svp_has NAME KERNEL STEP STATUS: the record is there
		if grep -q "\"kernel\":\"$2\",\"step\":\"$3\",\"status\":\"$4\"" "$W/svp-$1.out"; then
			ok "stream and vmm probe: $2 $3 is $4"
		else
			bad "stream and vmm probe: $2 $3 is not $4"; sed -n '1,12p' "$W/svp-$1.out"
		fi
	}
	svp_run fake 0 --compiler "$W/svp-compiler.sh" --launch-only
	for _svp_s in streams:cuStreamCreate_a streams:cuStreamCreate_b streams:cuEventCreate_start streams:cuEventCreate_done streams:cuEventCreate_end streams:launch_a streams:launch_b streams:record_done \
	    streams:wait streams:launch_dependent streams:cuEventSynchronize streams:elapsed streams:cuStreamSynchronize_a streams:cuStreamSynchronize_b \
	    vmm:reserve vmm:create vmm:map vmm:access vmm:launch vmm:synchronize vmm:unmap vmm:release vmm:free; do
		svp_has fake "${_svp_s%%:*}" "${_svp_s#*:}" pass
	done
	for _svp_s in streams:verify_a streams:verify_b streams:verify_dependent vmm:verify; do
		svp_has fake "${_svp_s%%:*}" "${_svp_s#*:}" not-run
	done
	if grep -q '"step":"verify[a-z_]*","status":"pass"' "$W/svp-fake.out"; then
		bad "stream and vmm probe: a backend that runs no kernel never passes the check of the data"
	else
		ok "stream and vmm probe: a backend that runs no kernel never passes the check of the data"
	fi
	python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$T/schema/cuda-stream-vmm-probe-1.schema.json" "$W/svp-fake.out" >"$W/svp-fake.val" 2>&1
	expect_rc "stream and vmm probe: every line follows the schema" "$?" 0
	# the summary says what the records say: no failed step, exactly the four checks of the data not run, every
	# other step passed, the count of each status equals the records of that status; the version is a string and three integers
	python3 -I -c 'import json,sys
rows = [json.loads(l) for l in open(sys.argv[1])]
steps, last = rows[:-1], rows[-1]
v = last["version"]
got = {s: sum(1 for r in steps if r["status"] == s) for s in ("pass", "fail", "not-run")}
notrun = sorted((r["kernel"], r["step"]) for r in steps if r["status"] == "not-run")
want_notrun = [("streams", "verify_a"), ("streams", "verify_b"), ("streams", "verify_dependent"), ("vmm", "verify")]
ok = (last.get("summary") is True and last["tool"] == "cuda-stream-vmm-probe" and got["fail"] == 0 and notrun == want_notrun
      and (last["passed"], last["failed"], last["not_run"]) == (got["pass"], got["fail"], got["not-run"])
      and got["pass"] > 0 and v["string"] == "%d.%d.%d" % (v["major"], v["minor"], v["patch"]))
sys.exit(0 if ok else 1)' "$W/svp-fake.out"
	expect_rc "stream and vmm probe: no step failed, exactly the four checks of the data were not run, the summary counts what the records say, and the version is a string and three integers" "$?" 0
	svp_has fake cleanup release pass
	printf '{"schema_version":1,"kernel":"k","step":"s","status":"maybe","detail":"d"}\n' >"$W/svp-badrecord.json"
	python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$T/schema/cuda-stream-vmm-probe-1.schema.json" "$W/svp-badrecord.json" >"$W/svp-badrecord.val" 2>&1
	rc=$?
	if [ "$rc" -ne 0 ] && grep -q 'maybe' "$W/svp-badrecord.val"; then ok "stream and vmm probe: the schema refuses a status it does not define, and the refusal names it"; else bad "stream and vmm probe: the schema refuses a status it does not define"; cat "$W/svp-badrecord.val"; fi
	# the check of the data is real: without --launch-only the fake backend (it writes nothing) FAILs every output
	svp_n=4096	# the number of elements of the runs that check the data (a multiple of 256, small: they run on the host)
	svp_run nocheck 1 --compiler "$W/svp-compiler.sh" --count "$svp_n"
	svp_has nocheck streams verify_a fail
	svp_has nocheck streams verify_b fail
	svp_has nocheck streams verify_dependent fail
	svp_has nocheck vmm verify fail
	[ "$(grep -c "\"detail\":\"$svp_n of $svp_n elements wrong" "$W/svp-nocheck.out")" = 4 ] && ok "stream and vmm probe: a launch that wrote nothing is $svp_n of $svp_n elements wrong in all four outputs" || bad "stream and vmm probe: the failed checks do not all count the elements"
	svp_has nocheck cleanup release pass
	grep -q '"kernel":"cleanup","step":"[^"]*","status":"fail"' "$W/svp-nocheck.out" && bad "stream and vmm probe: the cleanup after a failed check releases everything" || ok "stream and vmm probe: the cleanup after a failed check releases everything"
	# every error path: a wrong command line is 2, a device that is not there and a compiler that is not there are 1
	svp_run help 0 --help
	svp_run badarg 2 --no-such-option
	svp_run badcount 2 --count 100
	grep -q "bad argument '--count' with the value '100'" "$W/svp-badcount.out" && ok "stream and vmm probe: a rejected value is reported under the name of its option, with the value" || bad "stream and vmm probe: the rejected count is not named: $(head -1 "$W/svp-badcount.out")"
	svp_run novalue 2 --sm
	grep -q "bad argument '--sm' without a value" "$W/svp-novalue.out" && ok "stream and vmm probe: an option without its value says so" || bad "stream and vmm probe: the missing value is not named: $(head -1 "$W/svp-novalue.out")"
	svp_run lowsm 2 --sm 5
	svp_run device 1 --compiler "$W/svp-compiler.sh" --launch-only --device 63	# the highest ordinal the probe takes: the fake has no such device
	svp_has device driver cuDeviceGet fail
	# with a fake GPU that runs saxpy (the library sources and the probe in one program) the checks of the data are
	# reached in both directions: right data passes every check, one wrong element fails every check and is counted
	cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" -I"$SDK" -I"$NVRM_INC" -I"$T" \
	    "$T/cuda_stream_vmm_executor_test.c" "$T/cuda_stream_vmm_report.c" "$T/cuda_stream_vmm_steps.c" \
	    $LIBCUDA_SRCS -lthr -lm -o "$W/bin/svp_executor_test" >"$W/build-svp-exec.log" 2>&1
	rc=$?
	expect_rc "stream and vmm probe: the probe with a fake GPU that runs saxpy builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-svp-exec.log"
	if [ "$rc" -eq 0 ]; then
		svpx_run() {	# svpx_run NAME MODE WANT_RC ARGS...
			_svpx_name=$1; _svpx_mode=$2; _svpx_want=$3; shift 3
			env CUDA_NATIVE_BACKEND=fake SVP_EXECUTOR_MODE="$_svpx_mode" "$W/bin/svp_executor_test" "$@" >"$W/svp-$_svpx_name.out" 2>&1
			expect_rc "stream and vmm probe: $_svpx_name (executor mode $_svpx_mode) exits $_svpx_want" "$?" "$_svpx_want"
		}
		svpx_run exec saxpy 0 --compiler "$W/svp-compiler.sh" --count "$svp_n"
		for _svp_s in streams:verify_a streams:verify_b streams:verify_dependent vmm:verify; do
			svp_has exec "${_svp_s%%:*}" "${_svp_s#*:}" pass
		done
		grep -q '"summary":true.*"failed":0,"not_run":0}' "$W/svp-exec.out" && ok "stream and vmm probe: with right data nothing failed and nothing was not run" || bad "stream and vmm probe: the summary of the run with right data: $(tail -1 "$W/svp-exec.out")"
		# the target line of the PTX follows --sm (the default and 80), and a module that is not PTX is a failed load
		svpx_run target target 0
		svpx_run badptx badptx 1 --count "$svp_n"
		svp_has badptx module cuModuleLoadData fail
		svp_has badptx cleanup release pass
		grep -q '"kernel":"streams"\|"kernel":"vmm"' "$W/svp-badptx.out" && bad "stream and vmm probe: after a failed load no part runs" || ok "stream and vmm probe: after a failed load no part runs"
		svpx_run corrupt corrupt 1 --compiler "$W/svp-compiler.sh" --count "$svp_n"
		for _svp_s in streams:verify_a streams:verify_b streams:verify_dependent vmm:verify; do
			svp_has corrupt "${_svp_s%%:*}" "${_svp_s#*:}" fail
		done
		[ "$(grep -c "\"detail\":\"1 of $svp_n elements wrong, the first at 7: got -12345, want" "$W/svp-corrupt.out")" = 4 ] && ok "stream and vmm probe: one wrong element is found, counted and named in all four outputs" || bad "stream and vmm probe: the wrong element is not reported in all four outputs"
	fi
	# the fake provider never starts the compiler, so a compiler that is not there is a failed step only on the real
	# provider; here the same run passes, which is proved so that the claim is not made twice
	svp_run nocompiler 0 --compiler "$W/no-such-compiler" --launch-only
	svp_has nocompiler module cuModuleLoadData pass
	svp_run sm80 0 --compiler "$W/svp-compiler.sh" --sm 80 --launch-only
	if [ -n "${LIBCUDA_TEST_PTX_COMPILER:-}" ] && [ -x "$LIBCUDA_TEST_PTX_COMPILER" ]; then
		svp_run real 0 --compiler "$LIBCUDA_TEST_PTX_COMPILER" --launch-only
		svp_has real module cuModuleLoadData pass
	else
		skip "stream and vmm probe with the real nvptx-compile: LIBCUDA_TEST_PTX_COMPILER is not set to an executable; the probe is proved with a stand-in compiler only"
	fi
fi
# build-cuda-stage.sh: the five native CUDA files of a test-boot stage and their hashes
# (a job: it builds the library twice and nothing else of the suite waits for it)
bcs_unit() {
	BCS="$T/build-cuda-stage.sh"
	mkdir -p "$W/bcs/stage"
	printf 'SHA256 (nvrm-info) = 0000000000000000000000000000000000000000000000000000000000000000\n' >"$W/bcs/stage/SHA256.txt"
	cp /bin/sh "$W/bcs/compiler"
	$BCS >"$W/bcs/usage.out" 2>&1
	expect_rc "build-cuda-stage.sh with no argument is a usage error" "$?" 2
	$BCS "$W/bcs/no-such-dir" "$W/bcs/compiler" >"$W/bcs/nodir.out" 2>&1
	expect_rc "build-cuda-stage.sh with a stage that is not a directory is a usage error" "$?" 2
	mkdir -p "$W/bcs/empty"
	$BCS "$W/bcs/empty" "$W/bcs/compiler" >"$W/bcs/nolist.out" 2>&1
	expect_rc "build-cuda-stage.sh refuses a stage without a hash list" "$?" 1
	grep -q 'has no SHA256.txt' "$W/bcs/nolist.out" && ok "build-cuda-stage.sh: the refusal of a stage without a list says so" || bad "build-cuda-stage.sh: $(cat "$W/bcs/nolist.out")"
	$BCS "$W/bcs/stage" "$W/bcs/no-such-compiler" >"$W/bcs/nocomp.out" 2>&1
	expect_rc "build-cuda-stage.sh refuses a compiler that is not there" "$?" 1
	grep -q 'no-such-compiler is not an executable file' "$W/bcs/nocomp.out" && ok "build-cuda-stage.sh: the refusal names the compiler" || bad "build-cuda-stage.sh: $(cat "$W/bcs/nocomp.out")"
	printf '#!/bin/sh\nexit 0\n' >"$W/bcs/script-compiler"; chmod 755 "$W/bcs/script-compiler"
	$BCS "$W/bcs/stage" "$W/bcs/script-compiler" >"$W/bcs/script.out" 2>&1
	expect_rc "build-cuda-stage.sh refuses a compiler that is a script" "$?" 1
	grep -q 'is not an ELF program' "$W/bcs/script.out" && ok "build-cuda-stage.sh: the refusal of a script says it is not an ELF program" || bad "build-cuda-stage.sh: $(cat "$W/bcs/script.out")"
	# a file that has the ELF magic and nothing else passes the first check and fails the strip: the stage is not touched
	printf '\177ELFnotreallyanelf' >"$W/bcs/bad-elf"; chmod 755 "$W/bcs/bad-elf"
	cp "$W/bcs/stage/SHA256.txt" "$W/bcs/list.before"
	$BCS "$W/bcs/stage" "$W/bcs/bad-elf" "$W/bcs/obj-bad" >"$W/bcs/badelf.out" 2>&1
	expect_rc "build-cuda-stage.sh refuses a compiler that strip cannot read" "$?" 1
	if cmp -s "$W/bcs/list.before" "$W/bcs/stage/SHA256.txt" && [ ! -e "$W/bcs/stage/libcuda.so.1" ] && [ ! -e "$W/bcs/stage/nvptx-compile" ]; then
		ok "build-cuda-stage.sh: a failure leaves the stage and its list as they were"
	else
		bad "build-cuda-stage.sh: a failed run changed the stage"
	fi
	$BCS "$W/bcs/stage" "$W/bcs/compiler" "$W/bcs/obj" >"$W/bcs/ok.out" 2>&1
	expect_rc "build-cuda-stage.sh builds libcuda and the probes and stages the five files" "$?" 0
	for _f in libcuda.so.1 cuda_mem_probe cuda_launch_probe cuda_stream_vmm_probe nvptx-compile; do
		if [ -f "$W/bcs/stage/$_f" ] && grep -q "^SHA256 ($_f) = $(sha256 -q "$W/bcs/stage/$_f")\$" "$W/bcs/stage/SHA256.txt"; then
			ok "build-cuda-stage.sh: $_f is staged and its hash is in the list"
		else
			bad "build-cuda-stage.sh: $_f is not staged with its hash"; cat "$W/bcs/ok.out"
		fi
	done
	[ "$(grep -c '^SHA256 (' "$W/bcs/stage/SHA256.txt")" = 6 ] && ok "build-cuda-stage.sh: the list holds the line it had and one line per CUDA file" || bad "build-cuda-stage.sh: the list holds $(grep -c '^SHA256 (' "$W/bcs/stage/SHA256.txt") lines, not 6"
	[ "$(stat -f %Lp "$W/bcs/stage/nvptx-compile")" = 555 ] && [ "$(stat -f %Lp "$W/bcs/stage/cuda_launch_probe")" = 555 ] && [ "$(stat -f %Lp "$W/bcs/stage/cuda_stream_vmm_probe")" = 555 ] && [ "$(stat -f %Lp "$W/bcs/stage/libcuda.so.1")" = 444 ] && ok "build-cuda-stage.sh: the modes are 0555, 0555, 0555 and 0444" || bad "build-cuda-stage.sh: the modes of the staged files are wrong"
	$BCS "$W/bcs/stage" "$W/bcs/compiler" "$W/bcs/obj" >"$W/bcs/again.out" 2>&1
	expect_rc "build-cuda-stage.sh run again succeeds" "$?" 0
	[ "$(grep -c '^SHA256 (' "$W/bcs/stage/SHA256.txt")" = 6 ] && ok "build-cuda-stage.sh: a second run leaves one line per file, not two" || bad "build-cuda-stage.sh: the second run left $(grep -c '^SHA256 (' "$W/bcs/stage/SHA256.txt") lines"
	# the staged probe is the probe of the suite: it runs from the stage on the fake devices, with the staged library
	(cd "$W/bcs/stage" && env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$W/bcs/stage" ./cuda_launch_probe --compiler "$W/bcs/stub-sh-compiler" --launch-only) >"$W/bcs/run.out" 2>&1
	grep -q '^FAIL saxpy compile: ' "$W/bcs/run.out" && ok "build-cuda-stage.sh: the staged probe runs from the stage and reports a compiler that is not there" || bad "build-cuda-stage.sh: the staged probe run: $(head -3 "$W/bcs/run.out")"
	(cd "$W/bcs/stage" && env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$W/bcs/stage" ./cuda_stream_vmm_probe --compiler "$W/bcs/stub-sh-compiler" --launch-only) >"$W/bcs/run-svp.out" 2>&1
	grep -q '"summary":true.*"failed":0' "$W/bcs/run-svp.out" && ok "build-cuda-stage.sh: the staged stream and vmm probe runs from the stage with the staged library and fails no step" || bad "build-cuda-stage.sh: the staged stream and vmm probe run: $(head -3 "$W/bcs/run-svp.out")"
	for man in "$T/cuda_launch_probe.1" "$T/cuda_stream_vmm_probe.1"; do
		mandoc -T lint -W warning "$man" >"$W/mandoc.log" 2>&1
		rc=$?
		if [ "$rc" -eq 0 ] && [ ! -s "$W/mandoc.log" ]; then
			ok "mandoc -T lint -W warning is silent: $(basename "$man")"
		else
			bad "mandoc is not silent: $(basename "$man")"
			cat "$W/mandoc.log"
		fi
	done
}
job "build-cuda-stage" bcs_unit
run_case "API core, errors and every proc export" env CUDA_NATIVE_BACKEND=fake "$API" core
run_case "the native queries do not initialize the provider" env \
    CUDA_NATIVE_BACKEND=fake "$API" native-queries
env CUDA_NATIVE_BACKEND=fake "$API" proc-from-stdin <"$W/exports.actual" >"$W/proc-abi.out" 2>&1
rc=$?
cat "$W/proc-abi.out"
expect_rc "every dynamic export resolves to its proc-table address" "$rc" 0
run_case "proc lookup works before cuInit" env CUDA_NATIVE_BACKEND=fake \
    "$API" proc-preinit
run_case "fake GB206 and GB10 profiles" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" profiles
run_case "primary and current contexts across two threads" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" threads
run_case "context state follows reordered physical devices" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=1,0 \
    "$API" threads
run_case "pthread_once concurrent cuInit" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" init-race
run_case "32 threads call cuInit and cuDeviceGetCount at once, 200 rounds" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" init-stress
run_case "the proc-address version boundary returns the two forms" env \
    CUDA_NATIVE_BACKEND=fake "$API" proc-version
run_case "a concurrent observer never sees partial initialization" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_NATIVE_FAKE_ENUM_DELAY_MS=100 "$API" init-observer
# The provider that is in use is read while the first initialization runs:
# the getter and the selection of the provider must not race, and the answer
# is always a provider the library knows.  The thread sanitizer build of the
# same case is the one that sees the race.
run_case "the provider in use is safe under a concurrent initialization" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_ENUM_DELAY_MS=50 "$API" \
    provider-race
run_case "an NVRM observer never sees false success during initialization" env \
    CUDA_NATIVE_BACKEND=nvrm "$API" init-observer
# The native provider without the native library: the library says that the
# library it needs is not there, and it does not report a device it did not
# see.  The name of the library is given, so the case is the same on a
# machine where the library is installed.
run_case "the native provider without the native library" env \
    CUDA_NATIVE_BACKEND=nvrm CUDA_NATIVE_NVRM_LIBRARY=libnvrm-not-installed.so.1 \
    "$API" nvrm-absent
# The memory API against the synthetic provider: the contract is the same
# for every provider, and the memory is the provider's.
run_case "the memory API against the synthetic provider" env \
    CUDA_NATIVE_BACKEND=fake "$API" memory
# ---- the native provider against libnvrm ------------------------------------
# The native provider is the real GPU: it loads libnvrm and asks it for the
# devices and the memory.  The library is built here, out of tree, and the
# tests run against it: no hardware and no loaded driver are needed, because
# libnvrm has a software GPU of its own.
GB10=${GB10_WORK:-$(CDPATH= cd -- "$HERE/.." && pwd -P)/work}
TAG=$(awk '$1 == "ogkm_tag" { print $2 }' "$SRC/SOURCES")
OGKM=${OGKM:-$GB10/sources/open-gpu-kernel-modules-$TAG}
NVRM_SRC=$SRC/lib/libnvrm
if [ -d "$OGKM/src/common/sdk/nvidia/inc" ]; then
	mkdir -p "$W/nvrm"
	(cd "$NVRM_SRC" && MAKEOBJDIR="$W/nvrm" OGKM="$OGKM" \
	    NVRM_FAKE_FIXTURES="$SRC/tests/libnvrm/fixtures/nvrm_fake_profiles.c" make) \
	    >"$W/build-nvrm.log" 2>&1
	rc=$?
	expect_rc "libnvrm builds for the native provider" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-nvrm.log"
else
	skip "the native provider against libnvrm: the NVIDIA headers are not at $OGKM"
fi
if [ -f "$W/nvrm/libnvrm.so.1" ]; then
	# The devices of the native provider come from libnvrm: the count is
	# the count of the library, not a number of this test.
	env LD_LIBRARY_PATH="$O/lib:$W/nvrm" CUDA_NATIVE_BACKEND=nvrm \
	    NVRM_BACKEND=fake "$API" nvrm >"$W/nvrm-devices.out" 2>&1
	rc=$?
	cat "$W/nvrm-devices.out"
	expect_rc "the native provider reports the devices of libnvrm" "$rc" 0
	# The memory API of the native provider: the same contract, against
	# the software GPU of libnvrm.
	run_case "the memory API against the native provider" env \
	    LD_LIBRARY_PATH="$O/lib:$W/nvrm" CUDA_NATIVE_BACKEND=nvrm \
	    NVRM_BACKEND=fake "$API" memory
	cc $CFLAGS -pthread -I"$SDK" -o "$W/bin/unified_test" \
	    "$T/unified_test.c" -L"$O/lib" -lcuda -lthr
	expect_rc "the shared memory test builds" "$?" 0
	run_case "shared and dedicated memory on the same host" env \
	    LD_LIBRARY_PATH="$O/lib:$W/nvrm" CUDA_NATIVE_BACKEND=nvrm \
	    NVRM_BACKEND=fake NVRM_FAKE_PROFILE=unified,discrete,untabled "$W/bin/unified_test"
	# The tool reports the devices of the native provider as well.
	env LD_LIBRARY_PATH="$O/lib:$W/nvrm" CUDA_NATIVE_BACKEND=nvrm \
	    NVRM_BACKEND=fake "$INFO" >"$W/nvrm-info.txt" 2>&1
	rc=$?
	expect_rc "the tool reports the devices of the native provider" "$rc" 0
	grep -q '^device_count [1-9]' "$W/nvrm-info.txt"
	rc=$?
	expect_rc "the tool reports at least one device of the native provider" \
	    "$rc" 0
else
	skip "the native provider against libnvrm: libnvrm did not build"
fi
# The native provider against the scripted kernel of libnvrm: the kernel
# answers the escapes of the resource manager, so the provider is tested
# against the resource manager and not against hardware.  The test program
# binds the copy of libnvrm it is compiled with, so the scripted kernel is
# the one the provider reaches.
if [ -d "$OGKM/src/common/sdk/nvidia/inc" ]; then
	cc -pthread -I"$SRC/lib/libcuda" -I"$NVRM_SRC" \
	    -I"$NVRM_SRC/include" -I"$SDK" -I"$T" -I"$SRC/tests/libnvrm" \
	    -I"$SRC/lib/cuda-native/fatbin" \
	    -I"$O/lib" -std=gnu11 -Wall -Wextra \
	    -Wno-unused-parameter -Wno-unused-function \
	    -I"$OGKM/src/common/sdk/nvidia/inc" \
	    -I"$OGKM/src/common/sdk/nvidia/inc/ctrl" \
	    -I"$OGKM/src/nvidia/arch/nvalloc/unix/include" \
	    -o "$W/bin/nvrm_scripted_test" "$T/nvrm_scripted_test.c" \
	    $LIBCUDA_SRCS "$NVRM_SRC"/*.c "$NVRM_SRC"/chips/*/*.c "$NVRM_SRC"/platform/*/*.c -lthr \
	    >"$W/build-scripted.log" 2>&1
	rc=$?
	expect_rc "the native provider test against the scripted kernel builds" \
	    "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-scripted.log"
	if [ "$rc" -eq 0 ]; then
		env NVRM_BACKEND=rm "$W/bin/nvrm_scripted_test" \
		    >"$W/scripted.out" 2>&1
		rc=$?
		cat "$W/scripted.out"
		expect_rc "the native provider works against the scripted kernel" \
		    "$rc" 0
		run_case "the native provider estimates shared system memory" \
		    env NVRM_BACKEND=rm "$W/bin/nvrm_scripted_test" system-memory
	fi
else
	skip "the native provider against the scripted kernel: the NVIDIA headers are not at $OGKM"
fi
run_case "the backend name follows the calling process environment" env \
    CUDA_NATIVE_BACKEND=fake "$API" backend-name
run_case "unknown provider fails cuInit and later device calls" env \
    CUDA_NATIVE_BACKEND=not-a-provider "$API" bad-backend
run_case "unknown fake profile fails cuInit and later device calls" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=not-a-profile "$API" bad-profile
run_case "an empty fake profile fails cuInit permanently" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE= "$API" bad-profile
run_case "attribute failures preserve every probed output" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE=1 \
    "$API" attribute-error

run_case "visibility defaults to physical order" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" order \
    "cuda-native fake GB206" "cuda-native fake GB10"
run_case "visibility filters and reorders indices" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=1,0 "$API" order \
    "cuda-native fake GB10" "cuda-native fake GB206"
run_case "visibility truncates at an invalid positive index" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=0,999,1 \
    "$API" order "cuda-native fake GB206"
run_case "visibility stops at a repeated physical device" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=0,0,1 "$API" order "cuda-native fake GB206"
run_case "visibility truncates at a negative index" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=0,-1,1 "$API" order \
    "cuda-native fake GB206"
run_case "an empty visibility string hides every device" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES= "$API" order
run_case "full GPU UUIDs filter and reorder" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=GPU-cb14a000-0000-4000-8000-000000000002,GPU-cb14a000-0000-4000-8000-000000000001 \
    "$API" uuid-order cb14a000-0000-4000-8000-000000000002 \
    cb14a000-0000-4000-8000-000000000001
run_case "an unambiguous abbreviated GPU UUID selects its device" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206 \
    CUDA_VISIBLE_DEVICES=GPU-cb14a000 \
    "$API" uuid-order cb14a000-0000-4000-8000-000000000001
run_case "an uppercase abbreviated GPU UUID selects its device" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206 \
    CUDA_VISIBLE_DEVICES=GPU-CB14A000 \
    "$API" uuid-order cb14a000-0000-4000-8000-000000000001
run_case "an ambiguous UUID prefix hides all following entries" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=GPU-cb,0 \
    "$API" order
run_case "a UUID provider failure aborts initialization permanently" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_NATIVE_FAKE_UUID_ERROR=1 CUDA_VISIBLE_DEVICES=GPU-cb14a000 \
    "$API" uuid-error
# The library tells the caller why the initialization failed: the reason is
# one of the named values, and a caller does not have to guess it from the
# error code.
env CUDA_NATIVE_BACKEND=not-a-provider "$API" init-reason \
    >"$W/reason-unknown.out" 2>&1
rc=$?
expect_rc "the reason query runs after a failed initialization" "$rc" 0
grep -q '^reason unknown-provider$' "$W/reason-unknown.out"
rc=$?
expect_rc "the library names an unknown provider as the reason" "$rc" 0
env CUDA_NATIVE_BACKEND=nvrm "$API" init-reason >"$W/reason-nvrm.out" 2>&1
rc=$?
expect_rc "the reason query runs for an unsupported provider" "$rc" 0
grep -q '^reason provider-unsupported$' "$W/reason-nvrm.out"
rc=$?
expect_rc "the library names an unsupported provider as the reason" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" \
    init-reason >"$W/reason-ok.out" 2>&1
rc=$?
expect_rc "the reason query runs after a successful initialization" "$rc" 0
grep -q '^reason ok$' "$W/reason-ok.out"
rc=$?
expect_rc "the library reports no reason for a successful initialization" "$rc" 0
# Before any initialization is attempted the reason is its own state, and it
# is not the state of a successful initialization.
"$API" preinit-reason >"$W/reason-preinit.out" 2>&1
rc=$?
expect_rc "the reason query runs before any initialization" "$rc" 0
grep -q '^reason not-attempted$' "$W/reason-preinit.out"
rc=$?
expect_rc "the library says that no initialization was attempted yet" "$rc" 0
profiles64=$(python3 -I -c 'print(",".join(["gb206"] * 64))')
profiles65=$(python3 -I -c 'print(",".join(["gb206"] * 65))')
visibility64=$(python3 -I -c 'print(",".join(str(i) for i in range(64)))')
visibility65=$(python3 -I -c 'print(",".join(str(i) for i in range(65)))')
run_case "visibility accepts exactly 64 distinct entries" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE="$profiles64" CUDA_VISIBLE_DEVICES="$visibility64" \
    "$API" visibility-cap
run_case "visibility stops at an invalid entry after 64 distinct devices" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles64" \
    CUDA_VISIBLE_DEVICES="$visibility65" "$API" visibility-cap
run_case "a 65th valid visible device exceeds the library device limit" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    CUDA_VISIBLE_DEVICES="$visibility65" "$API" bad-visibility
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    CUDA_VISIBLE_DEVICES="$visibility65" "$INFO" >"$W/overflow.txt" \
    2>"$W/overflow.err"
rc=$?
expect_rc "a visibility list beyond the device limit returns 1" "$rc" 1
grep -q "^cuda-native-info: $library_synthetic provider: CUDA_ERROR_INVALID_VALUE:" \
    "$W/overflow.err"
rc=$?
expect_rc "the overflow diagnostic names the invalid value error" "$rc" 0
grep -q '64' "$W/overflow.err" && grep -q 'CUDA_VISIBLE_DEVICES' "$W/overflow.err"
rc=$?
expect_rc "the overflow diagnostic names the device limit and the filter" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    "$INFO" >"$W/overflow-unfiltered.txt" 2>"$W/overflow-unfiltered.err"
rc=$?
expect_rc "more devices than the limit return 1 without a visibility filter" "$rc" 1
grep -q '64' "$W/overflow-unfiltered.err" &&
    grep -q 'CUDA_VISIBLE_DEVICES' "$W/overflow-unfiltered.err"
rc=$?
expect_rc "the unfiltered overflow diagnostic names the device limit and the filter" "$rc" 0
# The library says why the initialization failed, and the device-limit hint
# is printed for that reason only.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    CUDA_VISIBLE_DEVICES="$visibility65" "$API" init-reason \
    >"$W/reason-limit.out" 2>&1
rc=$?
expect_rc "the reason query runs for the device limit" "$rc" 0
grep -q '^reason device-limit$' "$W/reason-limit.out"
rc=$?
expect_rc "the library names the device limit as the reason" "$rc" 0
# A failure that is not the overflow gets no device-limit hint: a provider
# list longer than the registry holds fails with an invalid value too.
profiles129=$over_limit_profiles
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles129" "$INFO" \
    >"$W/provider-limit.txt" 2>"$W/provider-limit.err"
rc=$?
expect_rc "a provider list beyond the registry returns 1" "$rc" 1
if grep -q 'at most 64 devices' "$W/provider-limit.err"; then
	bad "a failure that is not the device limit prints no device-limit hint"
else
	ok "a failure that is not the device limit prints no device-limit hint"
fi
# The capacity failure of the provider has its own reason and says what to
# do next: the bound of the registry and the setting that can lower the
# count of the provider.  The visibility filter cannot lower it: the
# registry refuses the count of the provider before the filter is applied,
# so the diagnostic must not advertise the filter as the remedy.
grep -q '128' "$W/provider-limit.err" &&
    grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$W/provider-limit.err"
rc=$?
expect_rc "the provider capacity diagnostic names the bound and the remedy" "$rc" 0
if grep -q 'CUDA_VISIBLE_DEVICES' "$W/provider-limit.err"; then
	bad "the provider capacity diagnostic does not advertise the visibility filter"
else
	ok "the provider capacity diagnostic does not advertise the visibility filter"
fi
# The filter does not change the failure either: the count of the provider
# is refused before the filter is read, so the same reason is reported.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles129" \
    CUDA_VISIBLE_DEVICES=0 "$INFO" >"$W/provider-limit-filtered.txt" \
    2>"$W/provider-limit-filtered.err"
rc=$?
expect_rc "a provider list beyond the registry fails with a filter too" "$rc" 1
grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$W/provider-limit-filtered.err" &&
    ! grep -q 'CUDA_VISIBLE_DEVICES' "$W/provider-limit-filtered.err"
rc=$?
expect_rc "the filtered provider capacity diagnostic names the setting that fixes it" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles129" "$API" \
    init-reason >"$W/reason-provider.out" 2>&1
rc=$?
expect_rc "the reason query runs for a failing provider" "$rc" 0
grep -q '^reason provider-device-limit$' "$W/reason-provider.out"
rc=$?
expect_rc "the library names the provider device limit as the reason" "$rc" 0
# The provider that is in use is the one the registry selected, and the
# library answers with it: the advice is about that provider and not about
# the name the environment held.
grep -q "^provider-in-use $library_synthetic$" "$W/reason-provider.out"
rc=$?
expect_rc "the library names the provider that is in use" "$rc" 0
# With the environment naming no provider, the provider in use is the
# provider the library selects by itself.
env -u CUDA_NATIVE_BACKEND "$API" init-reason >"$W/reason-default.out" 2>&1
rc=$?
expect_rc "the reason query runs with the default provider" "$rc" 0
grep -q "^provider-in-use $library_default_backend$" "$W/reason-default.out"
rc=$?
expect_rc "the provider in use without an environment name is the default one" \
    "$rc" 0
# The advice for a provider that takes no profile names a step that can be
# taken: no setting of this library changes the count of such a provider, so
# the advice says so instead of naming a setting that does not exist.  The
# provider of the mutant reports more devices than the registry holds and
# takes no profile, and the advice of the production code is the one that
# is read.  The mutant is derived from the source of the library: the helper
# replaces the body of the enumeration of the native provider, so the test
# holds no copy of the production text.
mkdir -p "$W/bodies"
MP=$W/native-limit-mutant
mkdir -p "$MP"
libcuda_copy "$MP/" && cp "$L"/*.h "$MP/"
cat >"$W/bodies/native-limit.body" <<'EOF'
	if (count == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	*count = CUDA_NATIVE_MAX_PHYSICAL_DEVICES + 1;
	return (CUDA_SUCCESS);
EOF
python3 -I "$T/mutants.py" function-body "$MP/cuda_nvrm_device.c" cuda_nvrm_provider_enumerate \
    "$W/bodies/native-limit.body"
rc=$?
expect_rc "the native provider over the registry mutant changed the library" \
    "$rc" 0
if [ "$rc" -eq 0 ]; then
	(
	    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
		-Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$MP" -I"$SDK" \
		"$MP"/*.c -lthr -o "$MP/libcuda.so.1" &&
	    ln -s libcuda.so.1 "$MP/libcuda.so" &&
	    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
		$INFO_SRCS -L"$MP" -lcuda -lthr -o "$MP/cuda-native-info"
	) >"$MP/build.log" 2>&1
	rc=$?
	expect_rc "the native provider over the registry library and tool build" \
	    "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$MP/build.log"
fi
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND="$library_native" LD_LIBRARY_PATH="$MP" \
	    "$MP/cuda-native-info" >"$MP/output.txt" 2>"$MP/error.txt"
	rc=$?
	expect_rc "a provider over the limit of the registry fails" "$rc" 1
	grep -q "the $library_native provider reports more devices" \
	    "$MP/error.txt" &&
	    grep -q 'no setting of this library changes that count' \
	    "$MP/error.txt"
	rc=$?
	expect_rc "the advice names the provider in use and the step that can be taken" \
	    "$rc" 0
	if grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$MP/error.txt" ||
	    grep -q 'CUDA_VISIBLE_DEVICES' "$MP/error.txt"; then
		bad "the advice of a provider over the limit names no setting of this library"
		sed -n '1,10p' "$MP/error.txt"
	else
		ok "the advice of a provider over the limit names no setting of this library"
	fi
fi
# The advice keys on the provider that is in use.  The mutant answers the
# question with the default provider name instead of the provider the
# registry selected: with the fake provider in use the advice would name
# the default provider and would not name the setting that lowers the count
# of the fake provider.  The case fails when the mutant is not caught, and
# the evidence is the advice of the mutant with the status of the run.  The
# mutant is derived from the source of the library: the helper replaces the
# body of the function that answers the question, so the test holds no copy
# of the production text.
MU=$W/provider-in-use-mutant
mkdir -p "$MU"
libcuda_copy "$MU/" && cp "$L"/*.h "$MU/"
cat >"$W/bodies/provider-in-use.body" <<'EOF'
	return (cudaNativeDefaultBackend());
EOF
python3 -I "$T/mutants.py" function-body "$MU/cuda_registry_provider.c" \
    cudaNativeProviderInUse "$W/bodies/provider-in-use.body"
rc=$?
expect_rc "the provider in use mutant changed the library" "$rc" 0
if [ "$rc" -eq 0 ]; then
	(
	    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
		-Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$MU" -I"$SDK" \
		"$MU"/*.c -lthr -o "$MU/libcuda.so.1" &&
	    ln -s libcuda.so.1 "$MU/libcuda.so" &&
	    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
		$INFO_SRCS -L"$MU" -lcuda -lthr -o "$MU/cuda-native-info"
	) >"$MU/build.log" 2>&1
	rc=$?
	expect_rc "the provider in use mutant library and tool build" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$MU/build.log"
fi
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND="$library_synthetic" \
	    CUDA_NATIVE_FAKE_PROFILE="$profiles129" LD_LIBRARY_PATH="$MU" \
	    "$MU/cuda-native-info" >"$MU/provider.out" 2>"$MU/provider.err"
	rc=$?
	expect_rc "the mutant that names the wrong provider fails" "$rc" 1
	if grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$MU/provider.err"; then
		bad "the advice keys on the provider that is in use"
		sed -n '1,10p' "$MU/provider.err"
	elif grep -q "the $library_default_backend provider reports more devices" \
	    "$MU/provider.err"; then
		ok "the advice keys on the provider that is in use"
		sed -n '1,10p' "$MU/provider.err"
	else
		bad "the advice keys on the provider that is in use: the mutant said nothing"
		sed -n '1,10p' "$MU/provider.err"
	fi
fi
# The derivation of a mutant survives a refactor of the source: a rename of
# a private name changes no behavior, and the mutant is derived from the
# renamed source and is still caught.  A test that holds a copy of the
# production text fails this case on a rename that changes nothing.
RN=$W/renamed-registry
mkdir -p "$RN"
libcuda_copy "$RN/" && cp "$L"/*.h "$RN/"
python3 -I "$T/mutants.py" rename-member "$RN/cuda_registry_internal.h" registry \
    provider selected "$RN/cuda_registry_device.c"
rc=$?
expect_rc "the renamed registry changed the library" "$rc" 0
if [ "$rc" -eq 0 ]; then
	cc $CFLAGS -pthread -I"$W" -I"$O/lib" -I"$RN" -I"$SDK" -I"$T" \
	    "$T/api_test.c" "$RN"/*.c -lthr -o "$RN/api_test" \
	    >"$RN/build.log" 2>&1
	rc=$?
	expect_rc "the renamed registry builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$RN/build.log"
fi
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND="$library_synthetic" \
	    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$RN/api_test" init-reason \
	    >"$RN/reason.out" 2>&1
	rc=$?
	expect_rc "the renamed registry answers the provider in use" "$rc" 0
	grep -q "^provider-in-use $library_synthetic$" "$RN/reason.out"
	rc=$?
	expect_rc "the rename of a private name changes no behavior" "$rc" 0
fi
# The mutant is derived from the renamed source, and the case above is
# still the one that catches it.
python3 -I "$T/mutants.py" function-body "$RN/cuda_registry_provider.c" \
    cudaNativeProviderInUse "$W/bodies/provider-in-use.body"
rc=$?
expect_rc "the mutant is derived from a source that was renamed" "$rc" 0
if [ "$rc" -eq 0 ]; then
	(
	    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
		-Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$RN" -I"$SDK" \
		"$RN"/*.c -lthr -o "$RN/libcuda.so.1" &&
	    ln -s libcuda.so.1 "$RN/libcuda.so" &&
	    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
		$INFO_SRCS -L"$RN" -lcuda -lthr -o "$RN/cuda-native-info"
	) >"$RN/build-mutant.log" 2>&1
	rc=$?
	expect_rc "the renamed registry with the mutant builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$RN/build-mutant.log"
fi
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND="$library_synthetic" \
	    CUDA_NATIVE_FAKE_PROFILE="$profiles129" LD_LIBRARY_PATH="$RN" \
	    "$RN/cuda-native-info" >"$RN/provider.out" 2>"$RN/provider.err"
	rc=$?
	expect_rc "the mutant of the renamed registry fails" "$rc" 1
	if grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$RN/provider.err"; then
		bad "the advice keys on the provider that is in use after a rename"
		sed -n '1,10p' "$RN/provider.err"
	else
		ok "the advice keys on the provider that is in use after a rename"
	fi
fi
# The registry refuses a selection that names more devices than it holds,
# and it names the reason of the refusal.  The case asks the library
# itself, not the tool.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$over_limit_profiles" \
    "$API" limit-refusal >"$W/limit-refusal.out" 2>&1
rc=$?
expect_rc "the registry refuses a selection over the limit" "$rc" 0
cat "$W/limit-refusal.out"
grep -q '^reason provider-device-limit$' "$W/limit-refusal.out"
rc=$?
expect_rc "the refusal names the reason of the provider limit" "$rc" 0
# The case has teeth: a registry that accepts the count of the provider
# over the limit is caught by it.  The mutant removes the refusal, so the
# selection over the limit is accepted.  The mutant is derived from the
# source of the library: the helper replaces the condition of the refusal,
# so the test holds no copy of the production text.
RL=$W/limit-mutant
mkdir -p "$RL"
libcuda_copy "$RL/" && cp "$L"/*.h "$RL/"
python3 -I "$T/mutants.py" if-condition "$RL/cuda_registry_device.c" \
    registry_initialize_once CUDA_NATIVE_MAX_PHYSICAL_DEVICES "0"
rc=$?
expect_rc "the registry without the refusal mutant changed the library" "$rc" 0
if [ "$rc" -eq 0 ]; then
	cc $CFLAGS -pthread -I"$W" -I"$O/lib" -I"$RL" -I"$SDK" -I"$T" \
	    "$T/api_test.c" "$RL"/*.c -lthr -o "$RL/api_test" \
	    >"$RL/build.log" 2>&1
	rc=$?
	expect_rc "the library without the refusal builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$RL/build.log"
	if [ "$rc" -eq 0 ]; then
		env CUDA_NATIVE_BACKEND=fake \
		    CUDA_NATIVE_FAKE_PROFILE="$over_limit_profiles" \
		    "$RL/api_test" limit-refusal >"$RL/refusal.out" 2>&1
		rc=$?
		if [ "$rc" -ne 0 ]; then
			ok "the case of the refusal catches a registry that accepts the count"
			# the line of the failed check of the mutant starts with FAIL: it is
			# not a FAIL line of this suite
			sed -n '1,20p' "$RL/refusal.out" | sed 's/^FAIL /the failed check of the mutant: /'
		else
			bad "the case of the refusal catches a registry that accepts the count"
			# the line of the failed check of the mutant starts with FAIL: it is
			# not a FAIL line of this suite
			sed -n '1,20p' "$RL/refusal.out" | sed 's/^FAIL /the failed check of the mutant: /'
		fi
	fi
fi
# A visibility entry that names no device ends the list; it is not a count
# overflow and gets no device-limit hint.
for bad in not-an-index 999 0,0; do
	env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES="$bad" "$INFO" \
	    >"$W/bad-visibility.out" 2>"$W/bad-visibility.err"
	rc=$?
	expect_rc "a bad visibility entry stops the list instead of failing: $bad" \
	    "$rc" 0
	if grep -q 'at most 64 devices' "$W/bad-visibility.err"; then
		bad "a bad visibility entry prints no device-limit hint: $bad"
	else
		ok "a bad visibility entry prints no device-limit hint: $bad"
	fi
done
# The limit counts the selected devices: 65 provider devices and a filter
# that selects one are a valid report.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    CUDA_VISIBLE_DEVICES=0 "$INFO" --json >"$W/filtered-limit.json" \
    2>"$W/filtered-limit.err"
rc=$?
expect_rc "65 provider devices with a one-device filter succeed" "$rc" 0
python3 -I - "$W/filtered-limit.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["device_count"] == 1, d["device_count"]
assert len(d["devices"]) == 1, d["devices"]
PY
rc=$?
expect_rc "the filtered report shows the one selected device" "$rc" 0

# ---- assertion-level source mutants --------------------------------------
mutant() { job "mutant $1" mutant_run "$@"; }
mutant_run() {	# mutant NAME FILE SED-EXPR VISIBILITY(- for unset) MODE [ARGS ...]
	_name=$1
	_file=$2
	_expr=$3
	_visibility=$4
	_mode=$5
	shift 5
	# MUTANT_PROFILE selects the provider device list of the mutant run.
	_profile=${MUTANT_PROFILE:-gb206,gb10}
	_md=$W/mutant.$_name
	mkdir -p "$_md"
	libcuda_copy "$_md"/ && cp "$L"/*.h "$_md"/
	if [ ! -f "$_md/$_file" ]; then
		bad "mutant $_name: $_file is not a source of the library"
		return
	fi
	cp "$_md/$_file" "$_md/$_file.orig"
	sed -i '' "$_expr" "$_md/$_file"
	if cmp -s "$_md/$_file" "$_md/$_file.orig"; then
		bad "mutant $_name: the source edit did not apply"
		return
	fi
	cc -std=gnu11 -w -pthread -I"$W" -I"$O/lib" -I"$_md" -I"$SDK" -I"$T" \
	    -I"$NVRM_INC" \
	    "$T/api_test.c" \
	    "$_md"/*.c -o "$_md/api_test" >"$_md/build.log" 2>&1
	if [ "$?" -ne 0 ]; then
		bad "mutant $_name: does not compile (not an assertion oracle)"
		return
	fi
	if [ "$_visibility" = - ]; then
		env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_profile" \
		    "$_md/api_test" "$_mode" "$@" >"$_md/run.log" 2>&1
	else
		env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_profile" \
		    CUDA_VISIBLE_DEVICES="$_visibility" "$_md/api_test" "$_mode" "$@" \
		    >"$_md/run.log" 2>&1
	fi
	_rc=$?
	if [ "$_rc" -ne 0 ] && grep -q '^FAIL ' "$_md/run.log"; then
		ok "mutant killed by assertions: $_name"
		# the line the mutant's failed check wrote starts with FAIL: it is not a
		# FAIL line of this suite, so it gets a beginning of its own
		printf '     the failed check of the mutant: %s\n' "$(tail -n 1 "$_md/run.log")"
	else
		bad "mutant SURVIVED or did not fail by assertion: $_name (rc=$_rc)"
	fi
}
mutant fake-sm-count cuda_fake_profiles.c 's/\.multiprocessors = 36/.multiprocessors = 35/' \
    - profiles
mutant context-set-current cuda_core.c \
    's/return (cuda_registry_current_set(ctx));/return (CUDA_ERROR_INVALID_CONTEXT);/' \
    - threads
mutant visibility-invalid-index cuda_registry_device.c \
    's/if (value < registry\.physical_count)/if (1)/; s/\*physical_index = value;/*physical_index = value >= registry.physical_count ? 1 : value;/' \
    0,999,1 order "cuda-native fake GB206"
# The device limit is a real error: without the overflow return the 65th valid
# visible device would be accepted, and this mutant must be killed.
MUTANT_PROFILE="$profiles65"
mutant visibility-overflow cuda_registry_device.c \
    's/if (registry\.visible_count == CUDA_NATIVE_MAX_DEVICES)/if (0)/' \
    "$visibility65" bad-visibility
# The version rule of the legacy proc-address row is checked by behaviour: a
# lookup below the introduction version returns the four-argument form and a
# lookup at it the five-argument one.  A mutant with the wrong threshold must
# be killed by that lookup, which the source checks of an earlier round
# could not do: the comment keeps the number either way.
mutant proc-version-threshold cuda_core.c \
    's/#define CU_GET_PROC_ADDRESS_V2_MIN_VERSION 12000/#define CU_GET_PROC_ADDRESS_V2_MIN_VERSION 13000/' \
    - proc-version
MUTANT_PROFILE="gb206,gb10"
if grep -n '"\$TMPDIR/mutant' "$SRC/tests/libcuda_test.sh" >"$W/mutant-paths.out"; then
	cat "$W/mutant-paths.out"
	bad "mutant logs stay inside the private per-mutant directory"
else
	ok "mutant logs stay inside the private per-mutant directory"
fi

# ---- CLI text, JSON, JSON Lines and schema --------------------------------
run_case "text output on the default fake device" env CUDA_NATIVE_BACKEND=fake "$INFO"
env CUDA_NATIVE_BACKEND=fake "$INFO" >"$W/text.out" 2>"$W/text.err"
rc=$?
expect_rc "text mode exit status" "$rc" 0
grep -q '^cuda_version 13.0 (13, 0, 0)$' "$W/text.out" &&
    grep -q '^cuda_native_version 0.1.0 (0, 1, 0)$' "$W/text.out" &&
    grep -q '^  name cuda-native fake GB206$' "$W/text.out" &&
    grep -q '^  total_memory_bytes 17179869184$' "$W/text.out" &&
    grep -q '^  multiprocessor_count 36$' "$W/text.out" && [ ! -s "$W/text.err" ]
rc=$?
expect_rc "text output contains versions, identity, memory and SM count" "$rc" 0

VAL="python3 -I $SRC/tests/libnvrm/schema_validate.py $SCHEMA"
for profile in gb206 gb206,gb10; do
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=$profile "$INFO" --json >"$W/$profile.json"
	rc=$?
	expect_rc "--json exits 0 for $profile" "$rc" 0
	$VAL "$W/$profile.json"
	rc=$?
	expect_rc "--json validates for $profile" "$rc" 0
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=$profile "$INFO" --jsonl >"$W/$profile.jsonl"
	rc=$?
	expect_rc "--jsonl exits 0 for $profile" "$rc" 0
	$VAL "$W/$profile.jsonl"
	rc=$?
	expect_rc "--jsonl validates each record for $profile" "$rc" 0
done
[ "$(wc -l <"$W/gb206,gb10.json" | tr -d ' ')" = 1 ]
rc=$?
expect_rc "--json is exactly one line" "$rc" 0
[ "$(wc -l <"$W/gb206,gb10.jsonl" | tr -d ' ')" = 4 ]
rc=$?
expect_rc "two-device --jsonl is header + 2 devices + end" "$rc" 0
python3 -I - "$W/gb206.json" "$W/gb206,gb10.json" "$W/gb206,gb10.jsonl" <<'PY'
import json, sys
one = json.load(open(sys.argv[1]))
two = json.load(open(sys.argv[2]))
stream = [json.loads(line) for line in open(sys.argv[3])]
assert one["cuda_version"] == {"string":"13.0", "major":13, "minor":0, "patch":0}
assert one["cuda_native_version"] == {"string":"0.1.0", "major":0, "minor":1, "patch":0}
a = one["devices"][0]
assert a["uuid"] == "GPU-cb14a000-0000-4000-8000-000000000001"
assert a["total_memory_bytes"] == 16 * 1024**3
assert a["attributes"]["compute_capability_major"] == 12
assert a["attributes"]["compute_capability_minor"] == 0
assert a["attributes"]["multiprocessor_count"] == 36
assert a["attributes"]["integrated"] == 0
assert a["attributes"]["max_threads_per_block"] == 1024
assert a["attributes"]["max_shared_memory_per_block"] == 48 * 1024
assert a["attributes"]["max_shared_memory_per_block_optin"] == 99 * 1024
assert a["attributes"]["warp_size"] == 32
assert a["attributes"]["virtual_memory_management_supported"] == 1
assert a["attributes"]["cooperative_launch"] == 0
b = two["devices"][1]
assert b["name"] == "cuda-native fake GB10"
assert b["uuid"] == "GPU-cb14a000-0000-4000-8000-000000000002"
assert b["total_memory_bytes"] == 128 * 1024**3
assert b["attributes"]["compute_capability_minor"] == 1
assert b["attributes"]["multiprocessor_count"] == 48
assert b["attributes"]["integrated"] == 1
assert b["attributes"]["pci_domain_id"] == 15
assert two["device_count"] == len(two["devices"]) == 2
assert [d["ordinal"] for d in two["devices"]] == [0, 1]
assert [r["kind"] for r in stream] == ["header", "device", "device", "end"]
assert stream[0]["device_count"] == stream[-1]["count"] == 2
PY
rc=$?
expect_rc "JSON semantics: all synthetic values, versions and stream counts" "$rc" 0

env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE=1 \
    "$INFO" --json >"$W/unsupported-attribute.json" 2>"$W/unsupported-attribute.err"
rc=$?
expect_rc "an unsupported attribute does not abort --json" "$rc" 0
$VAL "$W/unsupported-attribute.json"
rc=$?
expect_rc "JSON null for an unsupported attribute validates" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE=1 \
    "$INFO" --jsonl >"$W/unsupported-attribute.jsonl" 2>>"$W/unsupported-attribute.err"
rc=$?
expect_rc "an unsupported attribute does not abort --jsonl" "$rc" 0
$VAL "$W/unsupported-attribute.jsonl"
rc=$?
expect_rc "JSON Lines null for an unsupported attribute validates" "$rc" 0
python3 -I - "$W/unsupported-attribute.json" "$W/unsupported-attribute.jsonl" <<'PY'
import json, sys
document = json.load(open(sys.argv[1]))
stream = [json.loads(line) for line in open(sys.argv[2])]
assert document["devices"][0]["attributes"]["cooperative_launch"] is None
assert stream[1]["attributes"]["cooperative_launch"] is None
assert document["devices"][0]["attributes"]["warp_size"] == 32
PY
rc=$?
expect_rc "unsupported attributes stay present as null" "$rc" 0

env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=utf8 "$INFO" --json \
    >"$W/utf8.json" 2>"$W/utf8.err"
rc=$?
expect_rc "UTF-8 fake profile produces JSON" "$rc" 0
python3 -I - "$W/utf8.json" <<'PY'
import json, sys
raw = open(sys.argv[1], "rb").read()
document = json.loads(raw)
expected = "cuda-native fake \u2122 \u00e9 \ufffd \x01\x7f"
assert document["devices"][0]["name"] == expected, repr(document["devices"][0]["name"])
assert "\u2122".encode("utf-8") in raw
assert "\u00e9".encode("utf-8") in raw
assert b"\\ufffd" in raw
assert b"\\u0001" in raw and b"\\u007f" in raw
PY
rc=$?
expect_rc "JSON preserves UTF-8, replaces invalid bytes and escapes controls" "$rc" 0

# Every code point the library refuses to copy through is escaped: the raw
# bytes are absent and the escape is present.  One case per code point, in
# the text diagnostic and in the JSON document.  The list of code points is
# the list of the table of the production code: the program below compiles
# that header in and prints its code points, so a code point that is added
# to the table is added to the test with it and the test keeps no copy of
# it.
cc $CFLAGS -I"$L" "$T/control_points.c" -o "$W/bin/control_points" \
    >"$W/build-control-points.log" 2>&1
rc=$?
expect_rc "the program of the table of the control code points compiles" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-control-points.log"
[ -x "$W/bin/control_points" ]
rc=$?
expect_rc "the program of the table of the control code points is there" "$rc" 0
control_points() {	# control_points; one code point per line, in hex
	"$W/bin/control_points"
}
control_ranges() {	# control_ranges; one range per line, first:last, in hex
	"$W/bin/control_points" ranges
}
# The UTF-8 bytes of a code point as the octal escapes of printf: the shell
# of the test has no \u in its printf.
utf8_escapes() {	# utf8_escapes CODEPOINT
	_n=$((0x$1))
	if [ "$_n" -lt 128 ]; then
		printf '\\%03o' "$_n"
	elif [ "$_n" -lt 2048 ]; then
		printf '\\%03o\\%03o' $((0xC0 | (_n >> 6))) \
		    $((0x80 | (_n & 0x3F)))
	elif [ "$_n" -lt 65536 ]; then
		printf '\\%03o\\%03o\\%03o' $((0xE0 | (_n >> 12))) \
		    $((0x80 | ((_n >> 6) & 0x3F))) $((0x80 | (_n & 0x3F)))
	else
		printf '\\%03o\\%03o\\%03o\\%03o' $((0xF0 | (_n >> 18))) \
		    $((0x80 | ((_n >> 12) & 0x3F))) \
		    $((0x80 | ((_n >> 6) & 0x3F))) $((0x80 | (_n & 0x3F)))
	fi
}
control_case() {	# control_case CODEPOINT
	_cp=$1
	_raw=$(printf "x$(utf8_escapes "$_cp")y")
	env CUDA_NATIVE_BACKEND="$_raw" "$INFO" \
	    >"$W/control.out" 2>"$W/control.err"
	rc=$?
	if [ "$rc" -eq 1 ]; then
		ok "the control code point U+$_cp is refused"
	else
		bad "the control code point U+$_cp is refused (rc=$rc)"
	fi
	if grep -qF "\\u$_cp" "$W/control.err"; then
		ok "the text diagnostic escapes U+$_cp"
	else
		bad "the text diagnostic escapes U+$_cp"
	fi
	case $_cp in
	0009|000a|000d)
		# A white space control is in the output itself, so only the
		# escape can be checked.
		;;
	*)
		if grep -qF "$_raw" "$W/control.err"; then
			bad "the text diagnostic holds no raw U+$_cp"
		else
			ok "the text diagnostic holds no raw U+$_cp"
		fi
		;;
	esac
	env CUDA_NATIVE_BACKEND="$_raw" "$INFO" --json \
	    >"$W/control.json" 2>"$W/control-json.err"
	rc=$?
	if [ "$rc" -eq 1 ] && grep -qF "\\u$_cp" "$W/control.json"; then
		ok "the JSON document escapes U+$_cp"
	else
		bad "the JSON document escapes U+$_cp (rc=$rc)"
	fi
}
profile_control_case() {	# profile_control_case CODEPOINT
	_cp=$1
	_raw=$(printf "gb$(utf8_escapes "$_cp")")
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_raw" "$INFO" \
	    >"$W/profile-control.out" 2>"$W/profile-control.err"
	rc=$?
	if [ "$rc" -eq 1 ] && grep -qF "\\u$_cp" "$W/profile-control.err"; then
		ok "the profile diagnostic escapes U+$_cp"
	else
		bad "the profile diagnostic escapes U+$_cp (rc=$rc)"
	fi
}
for cp in $(control_points); do
	control_case "$cp"
done
# The controls that a reader cannot see are the ones checked in the profile
# diagnostic too: every code point of the table that is not an ASCII one.
# The list starts at the first code point above the ASCII block, so the C1
# controls are in it: a code point that is not ASCII is a code point a
# reader cannot see.
# The comparison is numeric: a code point of a supplementary plane sorts
# before U+0080 as a string, so a string comparison would leave it out.
profile_points=$(control_points | python3 -I -c '
import sys
for line in sys.stdin:
    code = int(line.strip(), 16)
    if code > 0x7f:
        sys.stdout.write("%04x\n" % code)
')
for cp in $profile_points; do
	profile_control_case "$cp"
done
# The block of the controls above the ASCII one is the first range of the
# table that reaches above it.  Its ends and its middle come from the
# table: the test names no code point of the table.
block=$(control_ranges | python3 -I -c '
import sys
for line in sys.stdin:
    first, last = line.strip().split(":")
    if int(last, 16) > 0x7f:
        sys.stdout.write("%s %s\n" % (first, last))
        break
')
block_first=$(printf '%s\n' "$block" | cut -d' ' -f1)
block_last=$(printf '%s\n' "$block" | cut -d' ' -f2)
[ -n "$block_first" ] && [ -n "$block_last" ]
rc=$?
expect_rc "the table holds a block of controls above the ASCII one" "$rc" 0
# The ends of the block that the profile cases must hold: the last code
# point of the block and the first one of it that is not ASCII.  They come
# from the list of the profile cases, so a block that starts in the ASCII
# range does not break the check.
block_ends=$(printf '%s\n' "$profile_points" | python3 -I -c '
import sys
first, last = int(sys.argv[1], 16), int(sys.argv[2], 16)
codes = [int(line, 16) for line in sys.stdin]
inside = [code for code in codes if first <= code <= last]
assert inside, "the block holds no code point above the ASCII one"
sys.stdout.write("%04x %04x\n" % (min(inside), max(inside)))
' "$block_first" "$block_last")
rc=$?
expect_rc "the ends of the block of controls above the ASCII one are found" \
    "$rc" 0
block_first=$(printf '%s\n' "$block_ends" | cut -d' ' -f1)
block_last=$(printf '%s\n' "$block_ends" | cut -d' ' -f2)
block_middle=$(python3 -I -c 'import sys
print("%04x" % ((int(sys.argv[1], 16) + int(sys.argv[2], 16)) // 2))' \
    "$block_first" "$block_last")
# The block is in the list of the profile cases: its first code point above
# the ASCII one and its last one.
for cp in "$block_first" "$block_last"; do
	if printf '%s\n' "$profile_points" | grep -qx "$cp"; then
		ok "the profile cases hold the control U+$cp of the block above ASCII"
	else
		bad "the profile cases hold the control U+$cp of the block above ASCII"
	fi
done
# A control of the middle of the block is checked by name, so a range that
# loses its middle is caught even when its ends are still there.
profile_control_case "$block_middle"
# The profile diagnostic wraps the bad value in the delimiter it escapes: a
# value that holds a quote cannot close the value and hide what follows it.
# The delimiter is the double quote, the one the escaping helper escapes, so
# the value that is tested holds a double quote and not another one.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE='a"b' "$INFO" \
    >"$W/quote-profile.out" 2>"$W/quote-profile.err"
rc=$?
expect_rc "a profile with the delimiter in it is refused" "$rc" 1
python3 -I - "$W/quote-profile.err" <<'PY'
import sys
text = open(sys.argv[1], errors="replace").read()
assert 'unknown profile "a\\"b"' in text, text
assert 'unknown profile "a"b"' not in text, text
PY
rc=$?
expect_rc "the profile diagnostic escapes the quote it uses as a delimiter" "$rc" 0
# A quote that is not the delimiter is an ordinary character: it is copied
# through, inside the delimited value.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="a'b" "$INFO" \
    >"$W/apostrophe-profile.out" 2>"$W/apostrophe-profile.err"
rc=$?
expect_rc "a profile with an apostrophe in it is refused" "$rc" 1
python3 -I - "$W/apostrophe-profile.err" <<'PY'
import sys
text = open(sys.argv[1], errors="replace").read()
assert 'unknown profile "a\'b"' in text, text
PY
rc=$?
expect_rc "the profile diagnostic keeps the quote that is not its delimiter" "$rc" 0

# A changed library default must change the CLI's reported backend too.
DB=$W/default-backend
mkdir -p "$DB"
cp "$L/cuda_backend.c" "$DB/cuda_backend.c"
sed -i '' 's/default_backend = "nvrm"/default_backend = "fake"/' \
    "$DB/cuda_backend.c"
! cmp -s "$DB/cuda_backend.c" "$L/cuda_backend.c"
rc=$?
expect_rc "the shared backend-default mutant changed the library default" "$rc" 0
(
    # Every source of the library but the backend file, which the mutant
    # replaces: the list is the SRCS of the Makefile, so the test and the
    # real build cannot name different files and a split adds no line here.
    set --
    for _src in $LIBCUDA_SRCS; do
        [ "$_src" = "$L/cuda_backend.c" ] && continue
        set -- "$@" "$_src"
    done
    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
        -Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$L" -I"$SDK" \
        "$@" "$DB/cuda_backend.c" -lthr -o "$DB/libcuda.so.1" &&
    ln -s libcuda.so.1 "$DB/libcuda.so" &&
    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
        $INFO_SRCS -L"$DB" -lcuda -lthr -o "$DB/cuda-native-info"
) >"$DB/build.log" 2>&1
rc=$?
expect_rc "shared backend-default mutant builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	env -u CUDA_NATIVE_BACKEND LD_LIBRARY_PATH="$DB" "$DB/cuda-native-info" \
	    --json >"$DB/output.json" 2>"$DB/error.log"
	rc=$?
	expect_rc "patched fake default produces a device report" "$rc" 0
	python3 -I - "$DB/output.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["backend"] == "fake", d["backend"]
assert d["device_count"] == 1
assert d["devices"][0]["name"] == "cuda-native fake GB206"
PY
	rc=$?
	expect_rc "CLI backend follows the patched library default" "$rc" 0
	env -u CUDA_NATIVE_BACKEND LD_LIBRARY_PATH="$DB" "$DB/cuda-native-info" \
	    --help >"$DB/help.out" 2>&1
	grep -q "(default $library_synthetic)" "$DB/help.out" &&
	    ! grep -q "(default $library_native)" "$DB/help.out"
	rc=$?
	expect_rc "--help follows the patched library default backend" "$rc" 0
	env -u CUDA_NATIVE_BACKEND CUDA_NATIVE_FAKE_PROFILE=gb100 \
	    LD_LIBRARY_PATH="$DB" "$DB/cuda-native-info" >"$DB/bad-profile.out" \
	    2>"$DB/bad-profile.err"
	rc=$?
	expect_rc "CLI validates profiles against a patched fake default" "$rc" 1
	grep -q 'CUDA_NATIVE_FAKE_PROFILE: unknown profile "gb100"' \
	    "$DB/bad-profile.err"
	rc=$?
	expect_rc "patched fake default retains the named profile diagnostic" "$rc" 0
fi

# A provider profile added to the library must be known to an existing CLI.
PT=$W/profile-table
mkdir -p "$PT"
libcuda_copy "$PT"/ && cp "$L"/*.h "$PT"/
python3 -I - "$PT/cuda_fake_profiles.c" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
start = text.index('\t{\n\t\t.profile = "gb206",')
end = text.index('\n\t},', start) + len('\n\t},')
entry = text[start:end]
entry = entry.replace('"gb206"', '"gb202"').replace(
    '"cuda-native fake GB206"', '"cuda-native fake GB202"')
entry = entry.replace('0x00, 0x00, 0x00, 0x01 }',
    '0x00, 0x00, 0x00, 0x04 }')
assert entry != text[start:end]
open(path, "w").write(text[:start] + entry + '\n' + text[start:])
PY
(
    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
        -Wl,--version-script="$L/Version.map" -DCUDA_NATIVE_TESTING \
        -I"$O/lib" -I"$PT" -I"$SDK" "$PT"/*.c -lthr -o "$PT/libcuda.so.1" &&
    ln -s libcuda.so.1 "$PT/libcuda.so" &&
    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
        $INFO_SRCS -L"$PT" -lcuda -lthr -o "$PT/cuda-native-info"
) >"$PT/build.log" 2>&1
rc=$?
expect_rc "added-profile library and unmodified CLI build" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,80p' "$PT/build.log"
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb202 \
	    LD_LIBRARY_PATH="$PT" "$PT/cuda-native-info" --json \
	    >"$PT/output.json" 2>"$PT/error.log"
	rc=$?
	expect_rc "CLI accepts a profile known only to the library table" "$rc" 0
	if [ -s "$PT/output.json" ]; then
		python3 -I - "$PT/output.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["devices"][0]["name"] == "cuda-native fake GB202"
PY
		rc=$?
	else
		rc=1
	fi
	expect_rc "added profile reaches the CLI device report" "$rc" 0
	env LD_LIBRARY_PATH="$PT" "$PT/cuda-native-info" --help >"$PT/help.out" 2>&1
	grep -q 'gb202' "$PT/help.out" &&
	    ! grep -q '^  gb206,gb10 (default gb206)\.$' "$PT/help.out"
	rc=$?
	expect_rc "--help names the profile the library added" "$rc" 0
fi

# A provider renamed in the library must still take the fake profiles: the CLI
# asks the library which provider takes them, it does not know the names.
# Both providers are renamed here, so a tool that carries a provider name of
# its own names one that does not exist.
SP=$W/provider-mutant
mkdir -p "$SP"
libcuda_copy "$SP/" && cp "$L"/*.h "$SP/"
sed -i '' 's/\.backend = "fake"/.backend = "synthetic"/' "$SP/cuda_fake.c"
sed -i '' 's/\.backend = "nvrm"/.backend = "native"/' "$SP/cuda_nvrm.c"
sed -i '' 's/default_backend = "nvrm"/default_backend = "native"/' \
    "$SP/cuda_backend.c"
grep -q '\.backend = "synthetic"' "$SP/cuda_fake.c" &&
    grep -q '\.backend = "native"' "$SP/cuda_nvrm.c" &&
    grep -q 'default_backend = "native"' "$SP/cuda_backend.c"
rc=$?
expect_rc "the renamed provider mutant changed the library" "$rc" 0
(
    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
        -Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$SP" -I"$SDK" \
        "$SP"/*.c -lthr -o "$SP/libcuda.so.1" &&
    ln -s libcuda.so.1 "$SP/libcuda.so" &&
    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
        $INFO_SRCS -L"$SP" -lcuda -lthr -o "$SP/cuda-native-info" &&
    cc $CFLAGS -pthread -I"$W" -I"$O/lib" -I"$SP" -I"$SDK" -I"$T" \
        "$T/api_test.c" "$SP"/*.c -lthr -o "$SP/api_test"
) >"$SP/build.log" 2>&1
rc=$?
expect_rc "the renamed provider library and the unmodified CLI build" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,80p' "$SP/build.log"
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=synthetic CUDA_NATIVE_FAKE_PROFILE=gb100 \
	    LD_LIBRARY_PATH="$SP" "$SP/cuda-native-info" >"$SP/output.txt" \
	    2>"$SP/error.txt"
	rc=$?
	expect_rc "a renamed provider still gives the named-profile diagnostic" "$rc" 1
	grep -q 'CUDA_NATIVE_FAKE_PROFILE: unknown profile "gb100"' "$SP/error.txt"
	rc=$?
	expect_rc "the renamed provider reaches the named-profile diagnostic" "$rc" 0
	# The provider that takes the profiles applies them: the reported
	# device follows the profile that was asked for.
	env CUDA_NATIVE_BACKEND=synthetic CUDA_NATIVE_FAKE_PROFILE=gb10 \
	    LD_LIBRARY_PATH="$SP" "$SP/cuda-native-info" --json \
	    >"$SP/profile.json" 2>"$SP/profile.err"
	rc=$?
	expect_rc "a renamed provider applies a valid profile" "$rc" 0
	python3 -I - "$SP/profile.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["devices"][0]["name"] == "cuda-native fake GB10", d["devices"][0]["name"]
PY
	rc=$?
	expect_rc "the reported device follows the selected profile" "$rc" 0
	# The advice for the provider that cannot be used comes from the
	# library, so it names the providers the library knows.
	"$SP/api_test" providers >"$SP/providers.out" 2>&1
	rc=$?
	expect_rc "the renamed library reports its provider names" "$rc" 0
	mutant_hint=$(sed -n 's/^hint //p' "$SP/providers.out")
	mutant_synthetic=$(sed -n 's/^synthetic //p' "$SP/providers.out")
	[ -n "$mutant_hint" ] && [ "$mutant_synthetic" = synthetic ]
	rc=$?
	expect_rc "the renamed library advises its own provider names" "$rc" 0
	env CUDA_NATIVE_BACKEND=native LD_LIBRARY_PATH="$SP" \
	    "$SP/cuda-native-info" >"$SP/native.out" 2>"$SP/native.err"
	rc=$?
	expect_rc "the renamed native provider fails as the stub does" "$rc" 1
	grep -q -F "$mutant_hint" "$SP/native.err"
	rc=$?
	expect_rc "the unsupported-provider advice comes from the library" "$rc" 0
fi

# The capability the library reports and the behavior of the provider are
# one fact: a provider that the library says takes the fake profiles applies
# them, so the reported device follows the selected profile.
env CUDA_NATIVE_BACKEND="$library_synthetic" CUDA_NATIVE_FAKE_PROFILE=gb10 \
    "$INFO" --json >"$W/capability.json" 2>"$W/capability.err"
rc=$?
expect_rc "a provider that takes the fake profiles applies them" "$rc" 0
python3 -I - "$W/capability.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["devices"][0]["name"] == "cuda-native fake GB10", d["devices"][0]["name"]
PY
rc=$?
expect_rc "the reported device follows the selected profile" "$rc" 0
# A registry that does not apply the selection leaves the provider with its
# own default, while the library still reports that the provider takes the
# profiles: the mutant must be killed, and a build that fails must be a
# failure and not a skipped check.
PI=$W/profile-ignored-mutant
mkdir -p "$PI"
libcuda_copy "$PI/" && cp "$L"/*.h "$PI/"
sed -i '' 's/registry\.provider->kind == CUDA_PROVIDER_SYNTHETIC/registry.provider->kind != CUDA_PROVIDER_SYNTHETIC/' \
    "$PI/cuda_registry_device.c"
grep -q 'registry.provider->kind != CUDA_PROVIDER_SYNTHETIC' \
    "$PI/cuda_registry_device.c"
rc=$?
expect_rc "the profile-ignoring mutant changed the library" "$rc" 0
(
    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
        -Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$PI" -I"$SDK" \
        "$PI"/*.c -lthr -o "$PI/libcuda.so.1" &&
    ln -s libcuda.so.1 "$PI/libcuda.so" &&
    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
        $INFO_SRCS -L"$PI" -lcuda -lthr -o "$PI/cuda-native-info"
) >"$PI/build.log" 2>&1
rc=$?
expect_rc "the profile-ignoring library and the unmodified CLI build" "$rc" 0
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb10 \
	    LD_LIBRARY_PATH="$PI" "$PI/cuda-native-info" --json \
	    >"$PI/profile.json" 2>"$PI/profile.err"
	python3 -I - "$PI/profile.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["devices"][0]["name"] == "cuda-native fake GB10", d["devices"][0]["name"]
PY
	rc=$?
	if [ "$rc" -ne 0 ]; then
		ok "mutant killed by assertions: a provider that ignores the fake profiles"
	else
		bad "mutant SURVIVED: a provider that ignores the fake profiles"
	fi
else
	bad "the profile-ignoring mutant was not exercised: the build failed"
	sed -n '1,40p' "$PI/build.log"
fi

env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=1,0 \
    "$INFO" --json >"$W/reordered.json"
python3 -I - "$W/reordered.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert [x["name"] for x in d["devices"]] == ["cuda-native fake GB10", "cuda-native fake GB206"]
PY
rc=$?
expect_rc "CLI observes visibility reordering" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES= \
    "$INFO" --json >"$W/empty.json"
rc=$?
expect_rc "empty visibility is a successful JSON result" "$rc" 0
$VAL "$W/empty.json"
rc=$?
expect_rc "empty device document validates" "$rc" 0
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["device_count"] == 0 and d["devices"] == []' "$W/empty.json"
rc=$?
expect_rc "empty device document has count zero and devices []" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$INFO" --jsonl >"$W/empty.jsonl"
[ "$(wc -l <"$W/empty.jsonl" | tr -d ' ')" = 2 ]
rc=$?
expect_rc "empty JSON Lines output is header + end" "$rc" 0
$VAL "$W/empty.jsonl"
rc=$?
expect_rc "empty JSON Lines output validates" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$INFO" >"$W/empty.txt"
grep -q '^no CUDA devices are visible (filtered by CUDA_VISIBLE_DEVICES=""; see libcuda(3))$' \
    "$W/empty.txt"
rc=$?
expect_rc "filtered-empty text output names CUDA_VISIBLE_DEVICES" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=0,999,1 "$INFO" >"$W/truncated-visibility.txt"
rc=$?
expect_rc "partially visible text report succeeds" "$rc" 0
grep -q '^device_count 1$' "$W/truncated-visibility.txt" &&
    grep -q '^visibility_filter "0,999,1"$' "$W/truncated-visibility.txt"
rc=$?
expect_rc "text report shows the visibility filter before a partial result" "$rc" 0

# A visibility value with a quote, a backslash, a newline and an escape must
# not break the report, and no control byte may reach the terminal.
evil_vis=$(printf '0,"\\\n\033')
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES="$evil_vis" "$INFO" >"$W/escaped.txt" 2>"$W/escaped.err"
rc=$?
expect_rc "a visibility value with control bytes still reports" "$rc" 0
[ "$(grep -c '^visibility_filter ' "$W/escaped.txt")" = 1 ]
rc=$?
expect_rc "the escaped visibility filter is exactly one report line" "$rc" 0
grep -q -F 'visibility_filter "0,\"\\\u000a\u001b"' "$W/escaped.txt"
rc=$?
expect_rc "the visibility filter escapes quotes, backslashes and control bytes" "$rc" 0
if grep -q "$(printf '\033')" "$W/escaped.txt"; then
	bad "no escape byte reaches the text report"
else
	ok "no escape byte reaches the text report"
fi
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES="$evil_vis" "$INFO" --json >"$W/escaped.json"
rc=$?
expect_rc "the JSON document is written for a visibility value with control bytes" "$rc" 0
python3 -I - "$W/escaped.json" "$evil_vis" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["visibility_filter"] == sys.argv[2], repr(d["visibility_filter"])
PY
rc=$?
expect_rc "the JSON document carries the same escaped visibility filter" "$rc" 0

env CUDA_NATIVE_BACKEND=nvrm "$INFO" --schema >"$W/schema.out"
rc=$?
expect_rc "--schema does not need a working provider" "$rc" 0
cmp -s "$W/schema.out" "$SCHEMA"
rc=$?
expect_rc "--schema is byte-identical to the committed schema" "$rc" 0
python3 -I -c 'import json,sys; json.load(open(sys.argv[1]))' "$SCHEMA"
rc=$?
expect_rc "the committed schema parses as JSON" "$rc" 0
for backend in not-a-provider "$library_native"; do
	env CUDA_NATIVE_BACKEND=$backend "$INFO" --json >"$W/error-$backend.json"
	rc=$?
	expect_rc "provider failure $backend returns 1" "$rc" 1
	$VAL "$W/error-$backend.json"
	rc=$?
	expect_rc "provider failure $backend is a schema-valid error" "$rc" 0
done
python3 -I - "$W/error-not-a-provider.json" "$W/error-$library_native.json" \
    "$library_native" "$library_hint" <<'PY'
import json, sys
da = json.load(open(sys.argv[1]))
db = json.load(open(sys.argv[2]))
native = sys.argv[3]
hint = sys.argv[4]
a = da["error"]
b = db["error"]
assert a["code"] == 1 and a["name"] == "CUDA_ERROR_INVALID_VALUE"
assert b["code"] == 801 and b["name"] == "CUDA_ERROR_NOT_SUPPORTED"
assert da["backend"] == "not-a-provider" and db["backend"] == native
assert hint in b["hint"], (hint, b.get("hint"))
PY
rc=$?
expect_rc "JSON errors carry codes, names, backend and the library's advice" "$rc" 0
env CUDA_NATIVE_BACKEND="$library_native" "$INFO" >"$W/nvrm.out" 2>"$W/nvrm.err"
rc=$?
expect_rc "text provider failure returns 1" "$rc" 1
grep -q 'CUDA_ERROR_NOT_SUPPORTED' "$W/nvrm.err"
rc=$?
expect_rc "text provider failure explains the error on stderr" "$rc" 0
grep -q "^cuda-native-info: $library_native provider: CUDA_ERROR_NOT_SUPPORTED:" \
    "$W/nvrm.err" && grep -q -F "$library_hint" "$W/nvrm.err"
rc=$?
expect_rc "text provider failure names the backend and the library's advice" "$rc" 0
env CUDA_NATIVE_BACKEND=not-a-provider "$INFO" >"$W/bad-backend.out" 2>"$W/bad-backend.err"
rc=$?
expect_rc "an invalid provider environment value returns 1" "$rc" 1
grep -q "^cuda-native-info: CUDA_NATIVE_BACKEND=not-a-provider is not a provider; use one of: $library_providers$" \
    "$W/bad-backend.err"
rc=$?
expect_rc "provider diagnostics name the variable and the library's providers" "$rc" 0
# A control byte in an environment value must not reach the terminal: the
# diagnostic carries the escaped form of the value.
evil_backend=$(printf 'x\033y')
env CUDA_NATIVE_BACKEND="$evil_backend" "$INFO" >"$W/evil-backend.out" \
    2>"$W/evil-backend.err"
rc=$?
expect_rc "an unknown provider with a control byte returns 1" "$rc" 1
grep -q "$(printf '\033')" "$W/evil-backend.err"
rc=$?
if [ "$rc" -eq 0 ]; then
	bad "no escape byte reaches the unknown-provider diagnostic"
else
	ok "no escape byte reaches the unknown-provider diagnostic"
fi
grep -q -F 'x\u001by' "$W/evil-backend.err"
rc=$?
expect_rc "the unknown-provider diagnostic carries the escaped value" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb100 "$INFO" \
    >"$W/bad-profile.out" 2>"$W/bad-profile.err"
rc=$?
expect_rc "an unknown fake profile environment value returns 1" "$rc" 1
grep -q "CUDA_NATIVE_FAKE_PROFILE: unknown profile \"gb100\"; known profiles: $library_profiles; give one or several separated by commas" \
    "$W/bad-profile.err"
rc=$?
expect_rc "profile diagnostics name the variable, value and valid profiles" "$rc" 0
# The list the diagnostic prints is a value the variable accepts: it is
# printed without spaces, so a reader can copy it.
known_profiles=$(sed -n 's/.*known profiles: \([^;]*\); give one or several.*/\1/p' \
    "$W/bad-profile.err")
[ -n "$known_profiles" ]
rc=$?
expect_rc "the unknown-profile diagnostic prints the known profiles" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$known_profiles" "$INFO" \
    >"$W/known-profiles.out" 2>"$W/known-profiles.err"
rc=$?
expect_rc "the printed profile list is accepted by the parser" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$(printf 'gb\033[2J')" \
    "$INFO" >"$W/evil-profile.out" 2>"$W/evil-profile.err"
rc=$?
expect_rc "an unknown profile with a control byte returns 1" "$rc" 1
grep -q "$(printf '\033')" "$W/evil-profile.err"
rc=$?
if [ "$rc" -eq 0 ]; then
	bad "no escape byte reaches the unknown-profile diagnostic"
else
	ok "no escape byte reaches the unknown-profile diagnostic"
fi
grep -q -F 'unknown profile "gb\u001b[2J"' "$W/evil-profile.err"
rc=$?
expect_rc "the unknown-profile diagnostic carries the escaped value" "$rc" 0
# A C1 control in its UTF-8 encoding is a control sequence in a terminal
# that implements 8-bit controls: it must not reach the terminal.
c1=$(printf '\302\233')
env CUDA_NATIVE_BACKEND="$c1" "$INFO" >"$W/c1-backend.out" \
    2>"$W/c1-backend.err"
rc=$?
expect_rc "an unknown provider with a C1 control returns 1" "$rc" 1
if grep -q "$(printf '\302\233')" "$W/c1-backend.err"; then
	bad "no C1 control reaches the unknown-provider diagnostic"
else
	ok "no C1 control reaches the unknown-provider diagnostic"
fi
grep -q -F 'CUDA_NATIVE_BACKEND=\u009b' "$W/c1-backend.err"
rc=$?
expect_rc "the unknown-provider diagnostic carries the escaped C1 control" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="gb$c1" "$INFO" \
    >"$W/c1-profile.out" 2>"$W/c1-profile.err"
rc=$?
expect_rc "an unknown profile with a C1 control returns 1" "$rc" 1
if grep -q "$(printf '\302\233')" "$W/c1-profile.err"; then
	bad "no C1 control reaches the unknown-profile diagnostic"
else
	ok "no C1 control reaches the unknown-profile diagnostic"
fi
grep -q -F 'unknown profile "gb\u009b"' "$W/c1-profile.err"
rc=$?
expect_rc "the unknown-profile diagnostic carries the escaped C1 control" "$rc" 0
env CUDA_NATIVE_BACKEND="$c1" "$INFO" --json >"$W/c1-backend.json" \
    2>"$W/c1-backend-json.err"
rc=$?
expect_rc "a C1 control in the backend still produces a JSON document" "$rc" 1
python3 -I - "$W/c1-backend.json" <<'PY'
import json, sys
raw = open(sys.argv[1], "rb").read()
assert b"\xc2\x9b" not in raw, "the raw C1 bytes reached the JSON document"
assert b"\\u009b" in raw, "the escaped C1 control is missing"
document = json.loads(raw)
assert "\\u009b" in document["error"]["message"], \
    document["error"]["message"]
PY
rc=$?
expect_rc "the JSON document carries the escaped C1 control and no raw byte" "$rc" 0
# The line and paragraph separators are not JSON-safe: they are written as
# text in the JSON document too.
sep=$(printf '\342\200\250')
env CUDA_NATIVE_BACKEND="$sep" "$INFO" --json >"$W/separator.json" \
    2>"$W/separator.err"
rc=$?
expect_rc "a separator in the backend still produces a JSON document" "$rc" 1
python3 -I - "$W/separator.json" <<'PY'
import json, sys
raw = open(sys.argv[1], "rb").read()
assert b"\xe2\x80\xa8" not in raw, "the raw separator reached the JSON document"
assert b"\\u2028" in raw, "the escaped separator is missing"
json.loads(raw)
PY
rc=$?
expect_rc "the JSON document carries the escaped separator and no raw byte" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb100 "$INFO" --json \
    >"$W/error-bad-profile.json"
rc=$?
expect_rc "an invalid profile still produces a JSON error" "$rc" 1
$VAL "$W/error-bad-profile.json"
rc=$?
expect_rc "the invalid-profile JSON error validates" "$rc" 0
python3 -I - "$W/error-not-a-provider.json" "$W/error-bad-profile.json" \
    "$library_providers" "$library_profiles" <<'PY'
import json, sys
backend = json.load(open(sys.argv[1]))
profile = json.load(open(sys.argv[2]))
providers = sys.argv[3]
profiles = sys.argv[4]
assert "CUDA_NATIVE_BACKEND=not-a-provider" in backend["error"]["message"]
assert "use one of: " + providers in backend["error"]["message"]
assert 'unknown profile "gb100"' in profile["error"]["message"]
assert "known profiles: " + profiles in profile["error"]["message"]
PY
rc=$?
expect_rc "JSON environment diagnostics carry the same actionable messages" "$rc" 0

"$INFO" --help >"$W/help.out" 2>&1
rc=$?
expect_rc "--help exits 0" "$rc" 0
"$INFO" -h >"$W/help-short.out" 2>&1
rc=$?
expect_rc "-h exits 0" "$rc" 0
cmp -s "$W/help-short.out" "$W/help.out" &&
    grep -q -F -- '-h, --help' "$W/help.out"
rc=$?
expect_rc "-h matches --help and is advertised beside it" "$rc" 0
grep -q -- '--jsonl' "$W/help.out" && grep -q -- '--schema' "$W/help.out"
rc=$?
expect_rc "--help describes JSON Lines and schema modes" "$rc" 0
grep -q '^CUDA_NATIVE_FAKE_PROFILE takes a comma-separated list of fake profiles:$' \
    "$W/help.out" &&
    grep -q "^  $library_profiles (default $library_default_profile)\.$" \
    "$W/help.out"
rc=$?
expect_rc "--help names both fake profiles on a split line" "$rc" 0
help_profiles=$(sed -n 's/^  \([A-Za-z0-9,]*\) (default [^)]*)\.$/\1/p' "$W/help.out")
[ -n "$help_profiles" ]
rc=$?
expect_rc "--help prints the fake profile list as one copyable value" "$rc" 0
case $help_profiles in
*" "*) rc=1 ;;
*) rc=0 ;;
esac
expect_rc "the printed fake profile list has no separator whitespace" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$help_profiles" "$INFO" \
    >"$W/help-profiles.out" 2>&1
rc=$?
expect_rc "the profile list the help prints is accepted by the parser" "$rc" 0
if grep -nE 'gb206|gb10|fake or nvrm|"fake"|"nvrm"' \
    "$L/cuda-native-info/cuda-native-info.c" >"$W/cli-hardcoded.out"; then
	cat "$W/cli-hardcoded.out"
	bad "the CLI tool source holds no hard-coded backend or profile list"
else
	ok "the CLI tool source holds no hard-coded backend or profile list"
fi
grep -q 'comma-separated indices or GPU-<uuid> prefixes' "$W/help.out" &&
    grep -q 'stops at the first invalid entry (libcuda(3))' "$W/help.out" &&
    grep -q 'Repeated devices also stop parsing' "$W/help.out"
rc=$?
expect_rc "--help gives visibility syntax and truncation behavior" "$rc" 0
python3 -I - "$W/help.out" <<'PY'
import re, sys
columns = []
for line in open(sys.argv[1]):
    row = re.match(r"^  (-h, --help|--jsonl|--json|--schema)( +)(\S.*)$", line)
    if row is not None:
        columns.append(2 + len(row.group(1)) + len(row.group(2)))
assert len(columns) == 4, columns
assert len(set(columns)) == 1, columns
PY
rc=$?
expect_rc "every help option row starts its description in one column" "$rc" 0
# The provider list lives in the library.  The schema names the same values,
# and the help text is where the library reports them.
providers=$(sed -n 's/^CUDA_NATIVE_BACKEND selects a provider: \(.*\) (default .*)\.$/\1/p' \
    "$W/help.out")
[ -n "$providers" ]
rc=$?
expect_rc "the help names the provider list the library reports" "$rc" 0
python3 -I - "$SCHEMA" "$providers" <<'PY'
import json, sys
schema = json.load(open(sys.argv[1]))
names = [n.strip() for n in sys.argv[2].split(",") if n.strip()]
enums = []
def walk(node):
    if isinstance(node, dict):
        for key, value in node.items():
            if key == "backend" and isinstance(value, dict) and "enum" in value:
                enums.append(value["enum"])
            walk(value)
    elif isinstance(node, list):
        for item in node:
            walk(item)
walk(schema)
assert enums, "the schema names no backend enum"
for enum in enums:
    assert enum == names, (enum, names)
PY
rc=$?
expect_rc "the schema backend enum is the provider list the library reports" "$rc" 0
awk 'length($0) > 79 {
	print "help line exceeds 79 columns: " $0
	failed = 1
}
END { exit failed }' "$W/help.out"
rc=$?
expect_rc "--help fits an 80-column terminal" "$rc" 0
"$INFO" --not-an-option >/dev/null 2>&1
rc=$?
expect_rc "unknown CLI option exits 2" "$rc" 2
"$INFO" extra >/dev/null 2>&1
rc=$?
expect_rc "positional CLI argument exits 2" "$rc" 2
"$INFO" --json --jsonl >/dev/null 2>"$W/modes.err"
rc=$?
expect_rc "multiple output modes exit 2" "$rc" 2
grep -q 'exclude each other' "$W/modes.err"
rc=$?
expect_rc "multiple output modes explain the conflict" "$rc" 0

# ---- validator mutants: wrong data and unknown keywords must be refused ---
python3 -I - "$W/gb206.json" "$SCHEMA" "$W" <<'PY'
import copy, json, sys
good = json.load(open(sys.argv[1]))
schema = json.load(open(sys.argv[2]))
w = sys.argv[3]
def dump(name, value):
    open(w + "/invalid-" + name + ".json", "w").write(json.dumps(value) + "\n")
m = copy.deepcopy(good); del m["devices"][0]["name"]; dump("missing", m)
m = copy.deepcopy(good); m["devices"][0]["extra"] = 1; dump("extra", m)
m = copy.deepcopy(good); m["devices"][0]["attributes"]["warp_size"] = "32"; dump("type", m)
m = copy.deepcopy(good); m["devices"][0]["attributes"]["warp_size"] = -1; dump("negative", m)
m = copy.deepcopy(good); m["schema"] = "cuda-native-info/2"; dump("schema", m)
m = copy.deepcopy(good); m["kind"] = "not-a-kind"; dump("kind", m)
s = copy.deepcopy(schema); s["unsupportedKeyword"] = True
json.dump(s, open(w + "/unsupported.schema.json", "w"))
open(w + "/not-json.json", "w").write("{not JSON}\n")
open(w + "/no-values.json", "w").write("\n")
PY
for mutant in missing extra type negative schema kind; do
	$VAL "$W/invalid-$mutant.json" >/dev/null 2>&1
	rc=$?
	if [ "$rc" -eq 1 ]; then ok "validator refused data mutant: $mutant"; else bad "validator accepted data mutant: $mutant (rc=$rc)"; fi
done
python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$W/unsupported.schema.json" "$W/gb206.json" >"$W/keyword.out" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && grep -q 'does not support keyword unsupportedKeyword' "$W/keyword.out"; then
	ok "validator refuses an unsupported schema keyword"
else
	bad "validator accepted or crashed on an unsupported keyword (rc=$rc)"
fi
python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$SCHEMA" "$W/not-json.json" >/dev/null 2>&1
rc=$?
expect_rc "validator refuses malformed JSON" "$rc" 1
python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$SCHEMA" "$W/no-values.json" >/dev/null 2>&1
rc=$?
expect_rc "validator refuses an empty input stream" "$rc" 1
python3 -I "$SRC/tests/libnvrm/schema_validate.py" >/dev/null 2>&1
rc=$?
expect_rc "validator usage error is 2" "$rc" 2

# ---- manuals, source hygiene and licence provenance -----------------------
awk '
	/^struct thread_case \{/ { inside = 1; next }
	inside && /^};/ { exit }
	inside {
		sub(/;.*/, "")
		gsub(/^[ \t]+|[ \t]+$/, "")
		print $NF
	}
' "$T/api_test.c" >"$W/thread-fields"
[ -s "$W/thread-fields" ]
rc=$?
expect_rc "thread_case fields were extracted for the unused-member check" "$rc" 0
unused=
while IFS= read -r member; do
	if ! grep -Eq "(tc->|[ab]\\.)${member}([^[:alnum:]_]|$)" "$T/api_test.c"; then
		unused="$unused $member"
	fi
done <"$W/thread-fields"
[ -z "$unused" ]
rc=$?
expect_rc "every thread_case member is used${unused:+ (unused:$unused)}" "$rc" 0
for dead in active_only REGISTRY_RUNNING REGISTRY_DONE; do
	if grep -n "$dead" "$L"/cuda_registry*.c >"$W/registry-dead.out"; then
		cat "$W/registry-dead.out"
		bad "registry omits dead state or parameter: $dead"
	else
		ok "registry omits dead state or parameter: $dead"
	fi
done
if grep -nE '(->|\.)primary([^_[:alnum:]]|$)' "$L"/cuda_registry*.c \
    >"$W/registry-primary.out"; then
	cat "$W/registry-primary.out"
	bad "registry uses primary_state directly, without a redundant pointer"
else
	ok "registry uses primary_state directly, without a redundant pointer"
fi
# The registry state changes in cuInit only: the once body writes the data,
# and the completed state is published after the body has written it.
awk '/^registry_initialize_once\(void\)/{inside=1; next}
    inside && /^}/{exit} inside { print }' "$L"/cuda_registry*.c \
    >"$W/registry-once.body"
if grep -nE 'atomic_store[^;]*registry_state' "$W/registry-once.body" \
    >"$W/registry-once-store.out"; then
	cat "$W/registry-once-store.out"
	bad "the once body does not store the registry state"
else
	ok "the once body does not store the registry state"
fi
# The completed state is published with a release store once the data is
# written, and the state has an initializing phase between the two: a reader
# that sees the completed state sees the registry data as well.
awk '/^cuda_registry_initialize\(void\)/{inside=1; next}
    inside && /^}/{exit} inside { print }' "$L"/cuda_registry*.c \
    >"$W/registry-init.body"
grep -q 'REGISTRY_INITIALIZING' "$W/registry-init.body" &&
    grep -q 'memory_order_release' "$W/registry-init.body"
rc=$?
expect_rc "the completed registry state is published after the data" "$rc" 0
! grep -q 'Track #' "$SDK/cuda.h"
rc=$?
expect_rc "public header has no internal tracker labels" "$rc" 0
if grep -R -n 'this round' "$L" >"$W/process-labels.out"; then
	cat "$W/process-labels.out"
	bad "library comments have no process-specific round labels"
else
	ok "library comments have no process-specific round labels"
fi
python3 -I - "$L/man/libcuda.3" <<'PY'
import re, sys
source = open(sys.argv[1]).read()
text = re.sub(r"(?m)^\.[A-Z][a-z]?\s*", " ", source)
text = " ".join(text.split())
required = ("When no devices remain visible, cuInit returns CUDA_SUCCESS and "
    "cuDeviceGetCount reports zero. CUDA_ERROR_NO_DEVICE is not returned for "
    "an empty device set.")
if "device-wide live free count" not in text:
    raise SystemExit("the live memory scope is missing")
if required not in text:
    raise SystemExit("missing explicit empty-system success documentation")
if "matching the public CUDA environment-variable contract" in text:
    raise SystemExit("visibility documentation overclaims public compatibility")
PY
rc=$?
expect_rc "empty visibility success is documented without a compatibility overclaim" "$rc" 0
# The device limit is a policy about the visible set: the manual, the
# internal comment and the code must say the same thing.
python3 -I - "$L/man/libcuda.3" <<'PY'
import re, sys
source = open(sys.argv[1]).read()
text = re.sub(r"(?m)^\.[A-Z][a-z]?\s*", " ", source)
text = " ".join(text.split())
required = (
    "The limit counts the visible devices, the selected ones.",
    "A provider may report more devices than the limit",
    "Without a filter the visible set is every provider device",
    "A visibility list that selects more devices than the limit is an invalid value")
for part in required:
    if part not in text:
        raise SystemExit("missing device-limit policy text: " + part)
PY
rc=$?
expect_rc "the manual states the device limit in terms of the visible set" "$rc" 0
grep -q 'visible devices, the selected ones' "$L/cuda_internal.h" &&
    grep -q 'a buffer' "$L/cuda_internal.h"
rc=$?
expect_rc "the internal comment states the same device-limit policy" "$rc" 0
python3 -I - "$L/man/libcuda.3" <<'PY'
import re, sys
source = open(sys.argv[1]).read()
text = re.sub(r"(?m)^\.[A-Z][a-z]?\s*", " ", source)
text = " ".join(text.split())
if "process-independent" in text:
    raise SystemExit("the manual still calls the native queries process-independent")
required = (
    "These cuda-native extensions do not initialize a provider.",
    "reads the calling process's environment when it is called",
    "Provider and profile table membership is fixed by the loaded library")
for part in required:
    if part not in text:
        raise SystemExit("missing native-query documentation: " + part)
PY
rc=$?
expect_rc "the native extension queries are documented as environment-dependent" "$rc" 0
missing=
while IFS= read -r name; do
	if ! grep -qE "\.Fn[[:space:]]+${name}([^_[:alnum:]]|\$)" \
	    "$L/man/libcuda.3"; then
		missing="$missing $name"
	fi
done <"$W/map-exports.sorted"
[ -z "$missing" ]
rc=$?
expect_rc "every exported function has a .Fn entry in libcuda.3${missing:+ (missing:$missing)}" "$rc" 0
# The renamed provider query: the new name is exported and declared, and the
# old name is gone from the header, the version map and the exports.
grep -q 'cudaNativeProviderTakesFakeProfiles' "$SDK/cuda.h"
rc=$?
expect_rc "the header declares the renamed provider query" "$rc" 0
if grep -q 'cudaNativeProviderTakesProfiles' "$SDK/cuda.h" "$L/Version.map" \
    "$W/nm.out" >"$W/old-name.out" 2>&1; then
	cat "$W/old-name.out"
	bad "the old provider query name is gone from the header, the map and the exports"
else
	ok "the old provider query name is gone from the header, the map and the exports"
fi
grep -q 'cudaNativeProviderTakesFakeProfiles' "$W/nm.out"
rc=$?
expect_rc "the renamed provider query is exported" "$rc" 0
# ---- the table of the control code points ---------------------------------
# The table of the code points that the tool escapes is the one of the
# production code: the test reads it and keeps no copy of it, so a code
# point that is added to the table is exercised with it.
# The check for a copy looks for the form a copy takes: a pair of code
# points of the table, written as the table writes them.  The pattern is
# written in one piece, so that it does not match itself.
copy_pattern='0x[0-9a-f]{4}, *0x[0-9a-f]{4}'
grep -E "$copy_pattern" "$SRC/tests/libcuda_test.sh" \
    "$SRC/tests/libcuda/control_points.c" >"$W/table-copy.out" 2>&1
rc=$?
if [ "$rc" -eq 0 ]; then
	cat "$W/table-copy.out"
	bad "the test keeps no copy of the table of the control code points"
elif [ "$rc" -eq 1 ]; then
	ok "the test keeps no copy of the table of the control code points"
else
	cat "$W/table-copy.out"
	bad "the check for a copy of the table of the control code points failed"
fi
# The list follows the table: a range that is added to the table is added to
# the list of the code points the test exercises.  The copy of the table in
# the scratch directory is changed in two ways: the last range of the table
# is narrowed by one code point, and a range that the production table does
# not hold is written where the table is written.  The change finds the
# ranges by their shape and names no code point of the production table, so
# a table that changes does not break the change.
MT=$W/table-mutant
mkdir -p "$MT"
# The change is a program of its own: it is run on the table of the
# production code and on a table whose ranges are in another order, so the
# check knows that it narrows the range that ends highest and not the
# range that is written last.
cat >"$W/table-mutation.py" <<'PYEOF'
import re, sys
source, target, report = sys.argv[1], sys.argv[2], sys.argv[3]
text = open(source).read()
# The ranges of the table, found by their shape.
ranges = list(re.finditer(r"\{ 0x([0-9a-f]+), 0x([0-9a-f]+) \}", text))
assert ranges, "the table of the control code points is not in the header"
# The range under test is the one that ends highest: the order of the
# ranges in the header is not the order of their ends.
final = max(ranges, key=lambda entry: int(entry.group(2), 16))
last = int(final.group(2), 16)
synthetic = last + 1
first = int(final.group(1), 16)
assert last > first, "the range that ends highest holds one code point"
narrowed = (text[:final.start()] + "{ 0x%04x, 0x%04x }" % (first, last - 1) +
    text[final.end():])
# The range that is added is written where the table is written: after the
# line that defines the macro of the table.
out = []
for line in narrowed.split("\n"):
    out.append(line)
    if line.startswith("#define CUDA_NATIVE_CONTROL_RANGES "):
        out.append("\t{ 0x%04x, 0x%04x },\t/* a range that is added */ \\"
            % (synthetic, synthetic))
open(target, "w").write("\n".join(out))
open(report, "w").write("%04x\n%04x\n" % (synthetic, last))
PYEOF
python3 -I "$W/table-mutation.py" "$L/control_ranges.h" \
    "$MT/control_ranges.h" "$W/table-mutation.txt"
rc=$?
expect_rc "the table of the control code points with an added range is written" "$rc" 0
synthetic=
dropped=
if [ "$rc" -eq 0 ]; then
	synthetic=$(sed -n '1p' "$W/table-mutation.txt")
	dropped=$(sed -n '2p' "$W/table-mutation.txt")
	cc $CFLAGS -I"$MT" -I"$L" "$T/control_points.c" \
	    -o "$W/bin/control_points-mutant" \
	    >"$W/build-control-points-mutant.log" 2>&1
	rc=$?
	expect_rc "the program of the changed table of the control code points compiles" \
	    "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-control-points-mutant.log"
fi
if [ -x "$W/bin/control_points-mutant" ]; then
	if "$W/bin/control_points-mutant" | grep -qx "$synthetic"; then
		ok "the list of the code points follows the table of the production code"
	else
		bad "the list of the code points follows the table of the production code"
	fi
	if control_points | grep -qx "$synthetic"; then
		bad "the list of the code points holds a code point the table does not have"
	else
		ok "the list of the code points holds no code point the table does not have"
	fi
	# The changed table holds every code point of the table but the one
	# the change dropped, and it holds no other: a change that narrows
	# another range widens the table, and that is caught here.
	control_points >"$W/points-production.txt"
	python3 -I - "$W/points-production.txt" "$W/bin/control_points-mutant" \
	    "$dropped" "$synthetic" <<'PY'
import subprocess, sys
production = open(sys.argv[1]).read().split()
mutant = subprocess.run([sys.argv[2]], capture_output=True,
    text=True).stdout.split()
dropped, synthetic = sys.argv[3], sys.argv[4]
missing = [code for code in production if code not in set(mutant)]
extra = [code for code in mutant if code not in set(production)]
assert missing == [dropped], (missing, dropped)
assert extra == [synthetic], extra
PY
	rc=$?
	expect_rc "the changed table of the control code points lost one code point" \
	    "$rc" 0
	# The same change on a table whose ranges are in another order: the
	# change narrows the range that ends highest, and the table that
	# comes of it loses the same code point and nothing else.
	RO=$W/table-reordered
	RM=$W/table-reordered-mutant
	mkdir -p "$RO" "$RM"
	python3 -I - "$L/control_ranges.h" "$RO/control_ranges.h" <<'PY'
import re, sys
source, target = sys.argv[1], sys.argv[2]
text = open(source).read()
ranges = re.findall(r"\{ 0x([0-9a-f]+), 0x([0-9a-f]+) \}", text)
assert len(ranges) > 1, "the table of the control code points has no ranges"
# The ranges of the table in another order: the table does not depend on
# the order of its ranges.
body = []
for position, (first, last) in enumerate(reversed(ranges)):
    line = "\t{ 0x%s, 0x%s }" % (first, last)
    if position != len(ranges) - 1:
        line += ","
    if position != len(ranges) - 1:
        line += " \\"
    body.append(line)
open(target, "w").write("#define CUDA_NATIVE_CONTROL_RANGES \\\n" +
    "\n".join(body) + "\n")
PY
	rc=$?
	expect_rc "the table of the control code points in another order is written" \
	    "$rc" 0
	if [ "$rc" -eq 0 ]; then
		python3 -I "$W/table-mutation.py" "$RO/control_ranges.h" \
		    "$RM/control_ranges.h" "$W/table-mutation-reordered.txt"
		rc=$?
		expect_rc "the change runs on the table in another order" "$rc" 0
		if [ "$rc" -eq 0 ]; then
			cc $CFLAGS -I"$RM" -I"$L" "$T/control_points.c" \
			    -o "$W/bin/control_points-reordered-mutant" \
			    >"$W/build-control-points-reordered.log" 2>&1
			rc=$?
			expect_rc "the program of the changed table in another order compiles" \
			    "$rc" 0
			[ "$rc" -eq 0 ] ||
			    sed -n '1,40p' "$W/build-control-points-reordered.log"
			if [ "$rc" -eq 0 ]; then
				reordered_dropped=$(sed -n '2p' \
				    "$W/table-mutation-reordered.txt")
				[ "$reordered_dropped" = "$dropped" ]
				rc=$?
				expect_rc "the change drops the same code point in another order" \
				    "$rc" 0
				python3 -I - "$W/points-production.txt" \
				    "$W/bin/control_points-reordered-mutant" \
				    "$dropped" "$synthetic" <<'PY'
import subprocess, sys
production = open(sys.argv[1]).read().split()
mutant = subprocess.run([sys.argv[2]], capture_output=True,
    text=True).stdout.split()
dropped, synthetic = sys.argv[3], sys.argv[4]
missing = [code for code in production if code not in set(mutant)]
extra = [code for code in mutant if code not in set(production)]
assert missing == [dropped], (missing, dropped)
assert extra == [synthetic], extra
PY
				rc=$?
				expect_rc "the change narrows the range that ends highest" \
				    "$rc" 0
			fi
		fi
	fi
fi
# The case for a C1 control has teeth: a table without the C1 block copies
# the code point through, and the profile diagnostic must catch it.  The
# mutant drops the C1 range from a copy of the table: the range is found by
# its value, so the mutant names no code point of the table.
MC=$W/table-c1-mutant
mkdir -p "$MC"
python3 -I - "$L/control_ranges.h" "$MC/control_ranges.h" \
    "$block_first" "$block_last" <<'PYEOF'
import re, sys
source, target = sys.argv[1], sys.argv[2]
first, last = int(sys.argv[3], 16), int(sys.argv[4], 16)
lines = open(source).read().split("\n")
out = []
dropped = False
for line in lines:
    match = re.search(r"\{ 0x([0-9a-f]+), 0x([0-9a-f]+) \}", line)
    # Every range that overlaps the block above the ASCII one is dropped:
    # the ends of the block come from the table, so a range that holds
    # the block in another way is dropped as well.
    if match:
        low, high = int(match.group(1), 16), int(match.group(2), 16)
        if low <= last and high >= first:
            dropped = True
            continue
    out.append(line)
assert dropped, "the table of the control code points has no block above ASCII"
open(target, "w").write("\n".join(out))
PYEOF
rc=$?
expect_rc "the table without the C1 controls is written" "$rc" 0
if [ "$rc" -eq 0 ]; then
	cc $CFLAGS -I"$O/info" -I"$MC" -I"$L" -I"$SDK" \
	    $INFO_SRCS -L"$O/lib" -lcuda -lthr \
	    -o "$MC/cuda-native-info" >"$MC/build.log" 2>&1
	rc=$?
	expect_rc "the tool of the table without the C1 controls builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$MC/build.log"
	if [ "$rc" -eq 0 ]; then
		_raw=$(printf "gb$(utf8_escapes "$block_middle")")
		env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_raw" \
		    "$MC/cuda-native-info" >"$MC/profile.out" 2>"$MC/profile.err"
		rc=$?
		# The check needs the evidence that the mutant ran and
		# copied the code point through: the tool refused the
		# profile, and the raw bytes of the code point are in the
		# diagnostic.  A mutant that never ran, or one that escaped
		# the code point, does not pass this check.
		if [ "$rc" -eq 0 ]; then
			bad "the profile case catches a table without the C1 controls: the mutant did not refuse the profile"
			sed -n '1,10p' "$MC/profile.err"
		elif grep -qF "\\u$block_middle" "$MC/profile.err"; then
			bad "the profile case catches a table without the C1 controls: the mutant escaped the code point"
			sed -n '1,10p' "$MC/profile.err"
		elif grep -q 'unknown profile' "$MC/profile.err" &&
		    grep -q "$(printf "$(utf8_escapes "$block_middle")")" \
		    "$MC/profile.err"; then
			ok "the profile case catches a table without the C1 controls"
			sed -n '1,10p' "$MC/profile.err"
		else
			bad "the profile case catches a table without the C1 controls: the mutant did not copy the code point through"
			sed -n '1,10p' "$MC/profile.err"
		fi
	fi
fi
# Every code point of the table is escaped, the NUL included: the environment
# cannot carry a NUL, so the code points are checked at the C level, against
# the one table of the tool.
cc $CFLAGS -I"$O/info" -I"$L" -I"$L/cuda-native-info" -I"$SDK" -I"$T" \
    "$T/escape_test.c" "$L/cuda-native-info/escape.c" "$L/cuda_version.c" \
    "$L/cuda_uuid.c" -L"$O/lib" -lcuda -lthr -o "$W/bin/escape_test" \
    >"$W/build-escape.log" 2>&1
rc=$?
expect_rc "the escape test compiles against the tool" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-escape.log"
# The binary must be there.  A test that is not built is not a test, and a
# check that is skipped is a check that cannot fail: the escaping of the
# table would then be checked by nothing.
[ -x "$W/bin/escape_test" ]
rc=$?
expect_rc "the escape test binary is built" "$rc" 0
if [ "$rc" -eq 0 ]; then
	run_case "every code point of the table is escaped" "$W/bin/escape_test"
else
	bad "the escaping of the table of the control code points is not checked"
fi

# ---- the bounds of the escaping -------------------------------------------
# The decoder of UTF-8 reads no byte past the length it is given: a
# sequence that the buffer ends in the middle of is not a sequence, and the
# byte that is not there is not read.  The bytes of every case are in an
# allocation of their exact size, so the address sanitizer of the build sees
# a read past the end of the input as the overflow it is.  The bounded
# buffer holds the whole of the escaped text or nothing at all: a value
# that does not fit leaves the buffer empty, so a caller never reads a
# spliced or a shortened value as if it were the whole one.
cc $CFLAGS -fsanitize=address -I"$O/info" -I"$L" -I"$L/cuda-native-info" \
    -I"$SDK" -I"$T" "$T/escape_bounds_test.c" \
    "$L/cuda-native-info/escape.c" -o "$W/bin/escape_bounds_test" \
    >"$W/build-escape-bounds.log" 2>&1
rc=$?
expect_rc "the bounds test of the escaping compiles with the address sanitizer" \
    "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-escape-bounds.log"
if [ -x "$W/bin/escape_bounds_test" ]; then
	"$W/bin/escape_bounds_test" >"$W/escape-bounds.out" 2>&1
	rc=$?
	cat "$W/escape-bounds.out"
	expect_rc "the escaping reads no byte past the input it is given" "$rc" 0
	if grep -q 'AddressSanitizer' "$W/escape-bounds.out"; then
		bad "the address sanitizer reports no read past the input of the escaping"
		sed -n '1,40p' "$W/escape-bounds.out"
	else
		ok "the address sanitizer reports no read past the input of the escaping"
	fi
else
	bad "the bounds test of the escaping is not built"
fi
# The header of the escaping promises what the code does: the buffer holds
# the whole of the escaped text or nothing at all.  A header that promises
# the opposite would be a lie the reader of the header believes.
grep -q 'the whole of the escaped text or' "$L/cuda-native-info/escape.h" &&
    grep -q 'nothing at all' "$L/cuda-native-info/escape.h"
rc=$?
expect_rc "the header of the escaping states the whole or nothing rule" "$rc" 0
if grep -q 'is dropped whole' "$L/cuda-native-info/escape.h"; then
	bad "the header of the escaping does not promise a dropped piece"
else
	ok "the header of the escaping does not promise a dropped piece"
fi
# The manual names the code points that its rule covers: a reader cannot
# tell from the rule alone whether a character is written as text.
grep -q 'U+0000 to' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+001F' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+007F' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+009F' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+061C' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+200E' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+200F' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+2028' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+2029' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+202A to' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+202E' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+2066 to' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+2069' "$L/cuda-native-info/cuda-native-info.1"
rc=$?
expect_rc "the manual names every range of the table of the control code points" \
    "$rc" 0

# ---- the count of the profiles of the fake provider -----------------------
# The array of the selected profiles holds a bounded number of them, so a
# selection that names more must not write past the array.  The count of the
# selection saturates at the limit plus one, so a counter that has overflowed
# cannot name a count below the limit, and the write of a selected profile
# stops at the bound, so the count cannot make the write step past the
# array.  The address sanitizer proves both: the production sources write no
# profile past the array, and a source whose bound is moved by one is caught
# by it.
cat >"$W/asan-driver.c" <<'EOF'
/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The driver of the address sanitizer build: it initializes the library with
 * a selection of more profiles than the registry holds and reports what
 * happened.  Every outcome it does not expect has a status of its own, so
 * the shell can tell them apart.
 */
#include <stdio.h>

#include <cuda.h>

int
main(void)
{
	CUresult result;
	cudaNativeInitReason reason;

	result = cuInit(0);
	reason = cudaNativeInitFailureReason();
	printf("init %d reason %d\n", (int)result, (int)reason);
	if (result != CUDA_ERROR_INVALID_VALUE)
		return (2);
	if (reason != CUDA_NATIVE_INIT_PROVIDER_DEVICE_LIMIT)
		return (3);
	return (0);
}
EOF
# The production sources.
AS=$W/asan-production
mkdir -p "$AS"
libcuda_copy "$AS/" && cp "$L"/*.h "$AS/"
# The counter that has overflowed: the count of the selection saturates at
# the limit plus one, so the registry refuses it and no profile is written
# past the array.  The mutant is derived from the source of the fake
# provider: the helper replaces the initializer of the counter, so the test
# holds no copy of the production text.
AO=$W/asan-overflow
mkdir -p "$AO"
libcuda_copy "$AO/" && cp "$L"/*.h "$AO/"
python3 -I "$T/mutants.py" initializer "$AO/cuda_fake.c" fake_select count \
    UINT_MAX
rc=$?
expect_rc "the overflowing counter mutant changed the fake provider" "$rc" 0
grep -q '#include <limits.h>' "$AO/cuda_fake.c" ||
    python3 -I "$T/mutants.py" include "$AO/cuda_fake.c" limits.h
rc=$?
expect_rc "the overflowing counter mutant has the limits of the counter" \
    "$rc" 0
# The write without its bound: the check that stops the write of a selected
# profile at the bound of the array is removed, so the write steps past the
# array of the selected profiles.  The mutant removes the one check that
# holds the bound, so a source whose bound is gone is caught by the
# sanitizer.
AB=$W/asan-unbounded
mkdir -p "$AB"
libcuda_copy "$AB/" && cp "$L"/*.h "$AB/"
python3 -I - "$AB/cuda_fake.c" <<'PYEOF'
import re, sys
path = sys.argv[1]
text = open(path).read()
patched, changed = re.subn(
    r"\n([ \t]*)if \(selected_count < FAKE_MAX_PROFILES\)\n"
    r"[ \t]*(selected\[selected_count\+\+\] = profile;)",
    r"\n\1\2", text)
assert changed == 1, ("the bound on the write of a selected profile is not "
    "in the source", changed)
open(path, "w").write(patched)
PYEOF
rc=$?
expect_rc "the unbounded write mutant changed the fake provider" "$rc" 0
asan_build() {	# asan_build NAME TREE; the address sanitizer driver of a tree
	cc $CFLAGS -fsanitize=address -pthread -I"$W" -I"$O/lib" -I"$2" -I"$SDK" \
	    "$W/asan-driver.c" $(libcuda_sources_in "$2") -lthr -o "$W/bin/asan-driver-$1" \
	    >"$W/build-asan-$1.log" 2>&1
}
asan_run() {	# asan_run NAME TREE; the driver of the tree, with a selection
	# of more profiles than the registry of that tree holds
	_limit=$(limit_of "$1" "$2") || return 1
	_over=$(python3 -I -c 'import sys
print(",".join([sys.argv[1]] * (int(sys.argv[2]) + 1)))' \
	    "$first_profile" "$_limit")
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_over" \
	    "$W/bin/asan-driver-$1" >"$W/asan-$1.out" 2>&1
}
asan_build production "$AS"
rc=$?
expect_rc "the address sanitizer build of the production sources compiles" \
    "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-asan-production.log"
if [ -x "$W/bin/asan-driver-production" ]; then
	asan_run production "$AS"
	rc=$?
	cat "$W/asan-production.out"
	if grep -q 'AddressSanitizer' "$W/asan-production.out"; then
		bad "the address sanitizer reports no write past the array of the profiles"
	else
		ok "the address sanitizer reports no write past the array of the profiles"
	fi
	expect_rc "the selection over the limit is refused over the limit" "$rc" 0
fi
asan_build overflow "$AO"
rc=$?
expect_rc "the address sanitizer build of the overflowing counter compiles" \
    "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-asan-overflow.log"
if [ -x "$W/bin/asan-driver-overflow" ]; then
	asan_run overflow "$AO"
	rc=$?
	cat "$W/asan-overflow.out"
	if grep -q 'AddressSanitizer' "$W/asan-overflow.out"; then
		bad "the address sanitizer reports no write past the array of the profiles"
	else
		ok "the address sanitizer reports no write past the array of the profiles"
	fi
	expect_rc "the overflowing counter is refused over the limit" "$rc" 0
fi
asan_build unbounded "$AB"
rc=$?
expect_rc "the address sanitizer build of the unbounded write compiles" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-asan-unbounded.log"
if [ -x "$W/bin/asan-driver-unbounded" ]; then
	asan_run unbounded "$AB"
	rc=$?
	cat "$W/asan-unbounded.out"
	if grep -q 'global-buffer-overflow' "$W/asan-unbounded.out"; then
		ok "the address sanitizer catches the write past the array of the profiles"
	else
		bad "the address sanitizer catches the write past the array of the profiles"
	fi
	if [ "$rc" -eq 0 ]; then
		bad "the unbounded write is not accepted"
	else
		ok "the unbounded write is not accepted"
	fi
fi

# ---- the child of the stress case -----------------------------------------
# A child of the stress case that fails must be reported as a failure: the
# parent sees the exit status of the child and nothing else.  The switch
# makes one thread of a round see a device count that the other threads do
# not see, so the round fails on purpose.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_NATIVE_TEST_STRESS_DISTURB=1 "$API" init-stress \
    >"$W/stress-disturbed.out" 2>&1
rc=$?
if [ "$rc" -ne 0 ]; then
	ok "the stress case fails when a child fails"
else
	bad "the stress case fails when a child fails"
	sed -n '1,20p' "$W/stress-disturbed.out"
fi
# The exit status of the child must carry the result of the round: a child
# that drops the result exits 0, the parent sees a success and the failure
# of the round is swallowed.  The mutant is a copy of the test program whose
# child drops the result of the round: the production program fails the
# disturbed round and the mutant swallows it, so the case above has teeth.
# The mutant is derived from the source of the test: the helper replaces the
# check of the result, so the test holds no copy of the source text.
SM=$W/stress-mutant
mkdir -p "$SM"
cp "$T/api_test.c" "$SM/"
python3 -I "$T/mutants.py" drop-check "$SM/api_test.c" init_stress_test \
    CHECK_EQ rc
rc=$?
expect_rc "the child that drops the result of the round mutant changed the test" \
    "$rc" 0
if [ "$rc" -eq 0 ]; then
	cc $CFLAGS -pthread -I"$W" -I"$SDK" -I"$T" "$SM/api_test.c" \
	    -L"$O/lib" -lcuda -lthr -o "$SM/api_test" >"$SM/build.log" 2>&1
	rc=$?
	expect_rc "the child that drops the result of the round mutant builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$SM/build.log"
	if [ "$rc" -eq 0 ]; then
		env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
		    CUDA_NATIVE_TEST_STRESS_DISTURB=1 "$SM/api_test" init-stress \
		    >"$SM/stress.out" 2>&1
		rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "a child that drops the result of the round swallows the failure"
		else
			bad "a child that drops the result of the round swallows the failure (rc=$rc)"
			sed -n '1,20p' "$SM/stress.out"
		fi
	fi
fi

# ---- a provider that cannot select ----------------------------------------
# A provider of the synthetic kind that cannot apply a selection must not
# keep the capability it cannot apply: the library reports that it takes no
# profiles and refuses to initialize it.
NS=$W/no-select-mutant
mkdir -p "$NS"
libcuda_copy "$NS/" && cp "$L"/*.h "$NS/"
sed -i '' 's/\.select = fake_select,/.select = NULL,/' "$NS/cuda_fake.c"
grep -q '\.select = NULL' "$NS/cuda_fake.c"
rc=$?
expect_rc "the provider without a selection callback mutant changed the library" \
    "$rc" 0
# The mutant leaves the selection function of the provider unused: the
# warning about that is not what this case is about.
(
    cc $CFLAGS -Wno-unused-function -pthread -I"$W" -I"$O/lib" -I"$NS" \
        -I"$SDK" -I"$T" "$T/api_test.c" "$NS"/*.c -lthr -o "$NS/api_test"
) >"$NS/build.log" 2>&1
rc=$?
expect_rc "the provider without a selection callback library builds" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$NS/build.log"
if [ "$rc" -eq 0 ]; then
    env CUDA_NATIVE_BACKEND=fake "$NS/api_test" providers \
        >"$NS/providers.out" 2>&1
    rc=$?
    expect_rc "the mutant library reports its providers" "$rc" 0
    if grep -q '^synthetic fake$' "$NS/providers.out"; then
        bad "a provider that cannot select takes no profile"
    else
        ok "a provider that cannot select takes no profile"
    fi
    env CUDA_NATIVE_BACKEND=fake "$NS/api_test" init-reason \
        >"$NS/reason.out" 2>&1
    rc=$?
    expect_rc "the reason query runs for the provider that cannot select" "$rc" 0
    grep -q '^reason provider-error$' "$NS/reason.out"
    rc=$?
    expect_rc "the library refuses a provider that cannot select" "$rc" 0
fi

MANWIDTH=80 man -l "$L/cuda-native-info/cuda-native-info.1" \
    >"$W/info-man.raw" 2>"$W/info-man.err" &&
    col -b <"$W/info-man.raw" >"$W/info-man.txt"
rc=$?
expect_rc "cuda-native-info manual renders as printable 80-column text" "$rc" 0
grep -q -F -- '-h, --help' "$W/info-man.txt"
rc=$?
expect_rc "cuda-native-info manual documents -h beside --help" "$rc" 0
grep -q 'env CUDA_NATIVE_BACKEND=fake \\$' "$W/info-man.txt" &&
    grep -q 'python3 tests/libnvrm/schema_validate.py \\$' "$W/info-man.txt"
rc=$?
expect_rc "rendered manual examples retain their shell continuations" "$rc" 0
awk 'length($0) > 80 {
	print "manual line exceeds 80 columns: " $0
	failed = 1
}
END { exit failed }' "$W/info-man.txt"
rc=$?
expect_rc "rendered cuda-native-info manual fits 80 columns" "$rc" 0
# The sentence about the count of the provider belongs to the device-limit
# reason and to no other: the manual names the reason it belongs to, and it
# does not state it as a rule of its own.
grep -q 'For that reason the count of the provider is refused' \
    "$L/man/libcuda.3"
rc=$?
expect_rc "the manual scopes the count of the provider to the device-limit reason" \
    "$rc" 0
grep -q '^The count of the provider is refused' "$L/man/libcuda.3"
rc=$?
if [ "$rc" -eq 0 ]; then
	bad "the manual states the count of the provider as a rule of its own"
else
	ok "the manual states the count of the provider as a rule of its own"
fi
for man in "$L/man/libcuda.3" "$L/cuda-native-info/cuda-native-info.1"; do
	mandoc -T lint -W warning "$man" >"$W/mandoc.log" 2>&1
	rc=$?
	if [ "$rc" -eq 0 ] && [ ! -s "$W/mandoc.log" ]; then
		ok "mandoc -T lint -W warning is silent: $(basename "$man")"
	else
		bad "mandoc is not silent: $(basename "$man")"
		cat "$W/mandoc.log"
	fi
done
# Modules and launches: the module API on the fake launch backend, the PTX
# scan, the compiler seam against helper scripts and the nvrm launch backend
# against a scripted compute interface.  The library sources are compiled
# into the program, so the tests reach the seams that are not exported.
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" -I"$SDK" \
    -I"$T" "$T/launch_test.c" $LIBCUDA_SRCS -lthr -o "$W/bin/launch_test" \
    >"$W/build-launch.log" 2>&1
rc=$?
expect_rc "launch_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-launch.log"
if [ "$rc" -eq 0 ]; then
	run_case "module and launch API before cuInit" env \
	    CUDA_NATIVE_BACKEND=fake "$W/bin/launch_test" preinit
	run_case "modules, launches, scan, compiler seam and nvrm launch (positive and negative)" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/launch_test" main
fi
# The image of a module when it is a cuda-native cubin: read, checked, and
# its code taken or its PTX compiled (libcuda's cuda_module_cubin.c).
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" -I"$SDK" \
    -I"$T" "$T/cubin_test.c" $LIBCUDA_SRCS -lthr -o "$W/bin/cubin_test" \
    >"$W/build-cubin.log" 2>&1
rc=$?
expect_rc "cubin_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-cubin.log"
if [ "$rc" -eq 0 ]; then
	run_case "a cuda-native cubin as a module image: refusals, the code of the cubin, the compile of its PTX" \
	    env CUDA_NATIVE_BACKEND=fake TMPDIR="$W" "$W/bin/cubin_test"
fi
# Streams and events: the contract and every error path of each call on the
# fake backend, the order and the time of the work on its timeline, and the
# nvrm backend against a scripted semaphore and compute interface.  The
# library sources are compiled into each program, so the tests reach the
# timeline of the fake backend and the sync ops of the nvrm provider.
for _st in stream_test stream_order_test stream_nvrm_test; do
	cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" \
	    -I"$SDK" -I"$NVRM_INC" -I"$T" "$T/$_st.c" $LIBCUDA_SRCS -lthr \
	    -o "$W/bin/$_st" >"$W/build-$_st.log" 2>&1
	rc=$?
	expect_rc "$_st compiles with the library sources" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-$_st.log"
done
if [ -x "$W/bin/stream_test" ]; then
	run_case "streams and events before cuInit" env \
	    CUDA_NATIVE_BACKEND=fake "$W/bin/stream_test" preinit
	run_case "streams and events: every call and every error path" env \
	    CUDA_NATIVE_BACKEND=fake "$W/bin/stream_test" main
fi
if [ -x "$W/bin/stream_order_test" ]; then
	run_case "streams and events: order, time, launch, contexts, teardown, threads" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/stream_order_test"
fi
if [ -x "$W/bin/stream_nvrm_test" ]; then
	run_case "streams and events on the nvrm backend against scripted semaphores" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/stream_nvrm_test"
fi
# Compile with the registry to exercise its allocation failure path.
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" \
    -I"$SDK" -I"$NVRM_INC" -I"$T" "$T/context_stack_test.c" \
    $LIBCUDA_SRCS -lthr -o "$W/bin/context_stack_test" \
    >"$W/build-context-stack.log" 2>&1
rc=$?
expect_rc "context stack test builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	run_case "per-thread context bindings and primary flags" env \
	    CUDA_NATIVE_BACKEND=fake "$W/bin/context_stack_test"
else
	cat "$W/build-context-stack.log"
fi

# Internal fixtures need a private registry for ID exhaustion and
# provider failure injection.
for probe in legacy_launch_test profiler_test graph_child_test graph_copy_test pointer_policy_test graph_kernel_test graph_test graph_exec_test module_fatbin_test module_fatbin_arch_test context_identity_test stream_identity_test primary_reset_test; do
	cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" \
	    -I"$SDK" -I"$NVRM_INC" -I"$T" "$T/$probe.c" \
	    $LIBCUDA_SRCS -lthr -o "$W/bin/$probe" >"$W/build-$probe.log" 2>&1
	rc=$?
	expect_rc "$probe builds" "$rc" 0
	if [ "$rc" -eq 0 ]; then
		run_case "$probe with isolated registry" env \
		    CUDA_NATIVE_BACKEND=fake "$W/bin/$probe"
	else
		cat "$W/build-$probe.log"
	fi
done
# The image of a fat binary on the simulated cards of three generations: the cubin of the capability of the card, or PTX of its
# capability or of an older one, and a refusal by name (the device and the members) when nothing fits.  ga106 is sm_86, ad102 sm_89,
# gb206 sm_120 (the chip tables of libnvrm give 8.6, 8.9 and 12.0).
for profile in ga106 ad102 gb206; do
	run_case "the fat binary images of the $profile card" env CUDA_NATIVE_BACKEND=fake \
	    CUDA_NATIVE_FAKE_PROFILE=$profile "$W/bin/module_fatbin_arch_test"
done

# Public queries through the shared library.
for probe in pitched_test module_info_test function_metadata_test \
    stream_metadata_test unified_memory_test device_state_test device_bus_test \
    peer_access_test capture_mode_test context_config_test available_shared_test \
    function_cache_test pitched_fill_test affinity_test graph_actions_test graph_memory_test array_test array_copy_test \
    mipmapped_test kernel_state_test host_flags_test; do
	cc $CFLAGS -pthread -I"$SDK" -I"$T" "$T/$probe.c" -L"$O/lib" -lcuda \
	    -o "$W/bin/$probe" >"$W/build-$probe.log" 2>&1
	rc=$?
	expect_rc "$probe builds" "$rc" 0
	[ "$rc" -eq 0 ] || cat "$W/build-$probe.log"
	run_case "$probe with two devices" env LD_LIBRARY_PATH="$O/lib" \
	    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
	    "$W/bin/$probe"
done
run_case "PCI lookup respects visibility" env LD_LIBRARY_PATH="$O/lib" \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=1 "$W/bin/device_bus_test" filtered
# The build of a program of the library: the sources of the library are
# compiled into it, so the test reaches the counts of the calls and the
# backend of the provider.  The include of the program is the fourth
# argument: the copy of the tests in the teeth case needs its own.
build_program() {	# build_program OUT LOG INCLUDE SOURCE...
	_bp_out=$1
	_bp_log=$2
	_bp_inc=$3
	shift 3
	cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" \
	    -I"$SDK" -I"$NVRM_INC" -I"$_bp_inc" "$@" $LIBCUDA_SRCS -lthr \
	    -o "$_bp_out" >"$_bp_log" 2>&1
}

# Virtual memory management: the contract of each call and every error path
# of it on the fake backend, and the backend of the nvrm provider against a
# scripted libnvrm.  The library sources are compiled into each program, so
# the tests reach the counts of the calls and the backend of the provider.
for _vt in peer_volume_test peer_copy_test vmm_test vmm_handles_test vmm_nvrm_test; do
	build_program "$W/bin/$_vt" "$W/build-$_vt.log" "$T" "$T/$_vt.c"
	rc=$?
	expect_rc "$_vt compiles with the library sources" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-$_vt.log"
done
if [ -x "$W/bin/peer_volume_test" ]; then
	run_case "pitched peer volumes" env CUDA_NATIVE_BACKEND=fake \
	    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$W/bin/peer_volume_test"
fi
if [ -x "$W/bin/peer_copy_test" ]; then
	run_case "peer transfers across independent address spaces" env \
	    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
	    "$W/bin/peer_copy_test"
fi
if [ -x "$W/bin/vmm_test" ]; then
	run_case "virtual memory calls before cuInit" env \
	    CUDA_NATIVE_BACKEND=fake "$W/bin/vmm_test" preinit
	run_case "virtual memory calls: every call and every error path" env \
	    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
	    "$W/bin/vmm_test" main
fi
if [ -x "$W/bin/vmm_handles_test" ]; then
	run_case "allocation properties and retained VMM handles" env \
	    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
	    "$W/bin/vmm_handles_test"
fi
if [ -x "$W/bin/vmm_nvrm_test" ]; then
	run_case "virtual memory backend of the nvrm provider against a scripted libnvrm" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/vmm_nvrm_test"
fi
# The tests can fail: a library that gives a mapping access nobody set, and
# one that ignores the offset of a mapping, are both caught.
vmm_mutant() { job "vmm mutant $1" vmm_mutant_run "$@"; }
vmm_mutant_run() {	# vmm_mutant NAME FILE SED-EXPR
	_md=$W/vmm-mutant.$1
	mkdir -p "$_md"
	libcuda_copy "$_md"/ && cp "$L"/*.h "$_md"/ || return
	cp "$_md/$2" "$_md/$2.orig"
	sed -i '' "$3" "$_md/$2"
	if cmp -s "$_md/$2" "$_md/$2.orig"; then
		bad "vmm mutant $1: the source edit did not apply"
		return
	fi
	cc -std=gnu11 -w -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" \
	    -I"$_md" -I"$SDK" -I"$T" -I"$NVRM_INC" "$T/vmm_test.c" \
	    "$_md"/*.c -lthr -o "$_md/vmm_test" >"$_md/build.log" 2>&1
	if [ "$?" -ne 0 ]; then
		bad "vmm mutant $1: does not compile (not an assertion oracle)"
		return
	fi
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
	    "$_md/vmm_test" main >"$_md/run.log" 2>&1
	if [ "$?" -ne 0 ] && grep -q '^FAIL ' "$_md/run.log"; then
		ok "vmm mutant killed by assertions: $1"
	else
		bad "vmm mutant SURVIVED or did not fail by assertion: $1"
	fi
}
vmm_mutant access-unchecked cuda_vmm.c \
    's/return ((access \& CUDA_VMM_ACCESS_WRITE) != 0);/return (1);/'
vmm_mutant offset-ignored cuda_mem_copy.c \
    's/offset += allocation->object_offset;//'
vmm_mutant unmap-keeps-memory cuda_vmm.c \
    's/cuda_vmm_physical_unref(mapping->physical);//'
# Public allocation ranges, host aliases and stream-ordered halfword fills.
cc $CFLAGS -pthread -I"$SDK" -I"$T" -I"$L" "$T/memory_ranges_test.c" -L"$O/lib" -lcuda \
    -o "$W/bin/memory_ranges_test" >"$W/build-memory_ranges_test.log" 2>&1
rc=$?
expect_rc "memory_ranges_test builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	run_case "device allocation ranges, host aliases and halfword fills" \
	    env LD_LIBRARY_PATH="$O/lib" CUDA_NATIVE_BACKEND=fake \
	    "$W/bin/memory_ranges_test"
else
	sed -n '1,40p' "$W/build-memory_ranges_test.log"
fi
# Pointers, registered host memory and the copies and fills on a stream: the
# contract of each call and every error path of it on the fake backend.  The
# library sources are compiled into the program, so it holds and releases the
# timeline of the fake backend to show that a copy waits for its stream.
build_program "$W/bin/ptr_test" "$W/build-ptr_test.log" "$T" \
    "$T/ptr_test.c"
rc=$?
expect_rc "ptr_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-ptr_test.log"
if [ -x "$W/bin/ptr_test" ]; then
	run_case "pointer attributes, registered memory and async copies before cuInit" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/ptr_test" preinit
	run_case "pointer attributes, registered memory and async copies: every call and every error path" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/ptr_test" main
fi
# The attributes of a kernel, its occupancy and the launch with attributes:
# the contract of each call and every error path of it on the fake backend
# (a GB206 of compute capability 12.0).
build_program "$W/bin/kernel_test" "$W/build-kernel_test.log" "$T" \
    "$T/kernel_test.c"
rc=$?
expect_rc "kernel_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-kernel_test.log"
if [ -x "$W/bin/kernel_test" ]; then
	run_case "kernel attributes, occupancy and the launch with attributes before cuInit" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/kernel_test" preinit
	run_case "kernel attributes, occupancy and the launch with attributes: every call and every error path" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/kernel_test" main
fi
# The split files have teeth: a check that is false in one of them fails the
# program that includes it.  Without this case a split that moved the checks
# out of the file that reports the run would hide every failure of them.
# The case runs the program without the planted check first: a program that
# fails for another reason must not pass the case.
split_check_fails() { job "split check $2" split_check_fails_run "$@"; }
split_check_fails_run() {	# split_check_fails PROGRAM FRAGMENT SED-EXPR [ENV]
	_sc=$W/split-check.$1.$2
	mkdir -p "$_sc"
	rm -f "$_sc"/*.c "$_sc"/*.h
	cp "$T"/*.c "$T"/*.h "$_sc"/
	build_program "$_sc/$1" "$_sc/build.log" "$_sc" "$_sc/$1.c"
	rc=$?
	expect_rc "the program of the split file $2 builds" "$rc" 0
	[ "$rc" -eq 0 ] || { sed -n '1,40p' "$_sc/build.log"; return; }
	env CUDA_NATIVE_BACKEND=fake ${4:+"$4"} "$_sc/$1" main >"$_sc/plain.log" 2>&1
	rc=$?
	expect_rc "the program of the split file $2 passes without the false check" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,20p' "$_sc/plain.log"
	[ "$rc" -eq 0 ] || return
	sed -i '' "$3" "$_sc/$2"
	if cmp -s "$_sc/$2" "$T/$2"; then
		bad "the sed expression of the false check of $2 no longer matches the file: update the expression in tests/libcuda_test.sh"
		return
	fi
	ok "the false check of $2 was planted"
	build_program "$_sc/$1" "$_sc/build.log" "$_sc" "$_sc/$1.c"
	rc=$?
	expect_rc "the program of the false check of $2 builds" "$rc" 0
	[ "$rc" -eq 0 ] || { sed -n '1,40p' "$_sc/build.log"; return; }
	env CUDA_NATIVE_BACKEND=fake ${4:+"$4"} "$_sc/$1" main >"$_sc/run.log" 2>&1
	rc=$?
	if [ "$rc" -ne 0 ] && grep -qF "FAIL $_sc/$2:" "$_sc/run.log"; then
		ok "a false check in $2 fails the program that includes it"
	else
		bad "a false check in $2 fails the program that includes it (rc=$rc)"
		sed -n '1,20p' "$_sc/run.log"
	fi
}
split_check_fails kernel_test kernel_launch_test.c \
    's/CHECK_EQ(seen.grid\[0\], 3);/CHECK_EQ(seen.grid[0], 4);/'
split_check_fails kernel_test kernel_test.c \
    's/CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_SHARED_SIZE_BYTES), 0);/CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_SHARED_SIZE_BYTES), 1);/'
split_check_fails ptr_test ptr_register_test.c \
    's/CHECK_EQ(cuMemHostRegister(NULL, BYTES, 0), CUDA_ERROR_INVALID_VALUE);/CHECK_EQ(cuMemHostRegister(NULL, BYTES, 0), CUDA_SUCCESS);/'
split_check_fails ptr_test ptr_copy_test.c \
    's/CHECK_EQ(cuMemsetD8Async(a, 0, BYTES, NULL), CUDA_SUCCESS);/CHECK_EQ(cuMemsetD8Async(a, 0, BYTES, NULL), CUDA_ERROR_INVALID_VALUE);/'
# The virtual memory test runs with two devices: the location of another
# device must be refused, and one device cannot name another.  Every case of
# the program runs with that profile, the one the run of the suite uses.
split_check_fails vmm_test vmm_map_test.c \
    's/CHECK_EQ(cuMemUnmap(r, 0), CUDA_ERROR_INVALID_VALUE);/CHECK_EQ(cuMemUnmap(r, 0), CUDA_SUCCESS);/' \
    'CUDA_NATIVE_FAKE_PROFILE=gb206,gb10'
split_check_fails vmm_test vmm_data_test.c \
    's/CHECK_EQ(cuMemsetD8(r, PATTERN, 1), CUDA_ERROR_INVALID_VALUE);/CHECK_EQ(cuMemsetD8(r, PATTERN, 1), CUDA_SUCCESS);/' \
    'CUDA_NATIVE_FAKE_PROFILE=gb206,gb10'
# The module data region of the compiler's answer (NVPTXIMG 2): placed, filled,
# found by cuModuleGetGlobal, handed to the launch and freed with the module.
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" -I"$SDK" \
    -I"$T" "$T/moddata_test.c" $LIBCUDA_SRCS -lthr -o "$W/bin/moddata_test" \
    >"$W/build-moddata.log" 2>&1
rc=$?
expect_rc "moddata_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-moddata.log"
if [ "$rc" -eq 0 ]; then
	run_case "the module data region: placement, values, globals inside it, the launch, the unload, and the refusals" \
	    env CUDA_NATIVE_BACKEND=fake TMPDIR="$W" "$W/bin/moddata_test"
fi
# A fault in the library, and the test that owns the behaviour: it must fail.
source_mutant() { job "source mutant $1" source_mutant_run "$@"; }
source_mutant_run() {	# source_mutant NAME FILE SED-EXPR TEST
	_md=$W/source-mutant.$1
	mkdir -p "$_md"
	libcuda_copy "$_md"/ && cp "$L"/*.h "$_md"/ || return
	cp "$_md/$2" "$_md/$2.orig"
	sed -i '' "$3" "$_md/$2"
	if cmp -s "$_md/$2" "$_md/$2.orig"; then
		bad "source mutant $1: the source edit did not apply"
		return
	fi
	cc -std=gnu11 -w -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" \
	    -I"$_md" -I"$SDK" -I"$T" -I"$NVRM_INC" "$T/$4" "$_md"/*.c -lthr \
	    -o "$_md/test" >"$_md/build.log" 2>&1
	if [ "$?" -ne 0 ]; then
		bad "source mutant $1: does not compile (not an oracle)"
		return
	fi
	env CUDA_NATIVE_BACKEND=fake TMPDIR="$W" "$_md/test" >"$_md/run.log" 2>&1
	if [ "$?" -ne 0 ]; then
		ok "source mutant killed: $1"
	else
		bad "source mutant SURVIVED: $1"
	fi
}
source_mutant file-offset cuda_module_file.c \
    's/pread(fd, data + done, size - done, (off_t)done)/read(fd, data + done, size - done)/' \
    cubin_test.c
source_mutant global-outside-answer cuda_module_build.c \
    's/if (m->have_code \&\& m->code.nvars != 0 \&\& !g->is_const)/if (0)/' moddata_test.c
source_mutant graph-add-two-contexts cuda_graph.c \
    's/context_conflict(graph, action)/0/' graph_actions_test.c
source_mutant graph-instantiate-two-contexts cuda_graph_exec.c \
    's/!one_context(exec)/0/' graph_actions_test.c
source_mutant memory-free-over-total cuda_nvrm_memory.c \
    's/ || free > total//' vmm_nvrm_test.c
source_mutant volume-lifetime cuda_mem_copy.c \
    's/box->first += offset;/box->first += offset; cuda_registry_release(box->held);/' \
    memory_ranges_test.c
# Misuse, concurrency and leaks (testing-standard rules 17 to 20): bad and
# stale handles, double frees, use after the context is destroyed, launches
# from several threads, and what is left after N and after 10N repetitions.
# The program is built plain, under the thread sanitizer (races) and under the
# address sanitizer (leaks), and two mutants that leak must be caught.
robust_build() {	# robust_build OUT [FLAG ...]
	_out=$1
	shift
	cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" \
	    -I"$SDK" -I"$T" "$@" "$T/robust_test.c" $LIBCUDA_SRCS -lthr \
	    -o "$_out" >"$_out.log" 2>&1
}
robust_build "$W/bin/robust_test"
rc=$?
expect_rc "robust_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/bin/robust_test.log"
if [ "$rc" -eq 0 ]; then
	run_case "bad handles, double free, use after destroy, threads and leaks (fake and nvrm launch)" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test" all
fi
for _san in thread address; do
	robust_build "$W/bin/robust_test_$_san" -fsanitize=$_san
	rc=$?
	if [ "$rc" -ne 0 ]; then
		skip "robust_test under the $_san sanitizer: this toolchain cannot build it"
		continue
	fi
	env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test_$_san" all \
	    >"$W/robust-$_san.out" 2>&1
	rc=$?
	cat "$W/robust-$_san.out"
	expect_rc "robust_test passes under the $_san sanitizer" "$rc" 0
	if grep -qE 'WARNING: ThreadSanitizer|ERROR: (Address|Leak)Sanitizer' \
	    "$W/robust-$_san.out"; then
		bad "the $_san sanitizer reports nothing in robust_test"
		sed -n '1,40p' "$W/robust-$_san.out"
	else
		ok "the $_san sanitizer reports nothing in robust_test"
	fi
done
# The leak checks can fail: a cycle that leaves a block, and a cycle that
# never closes its context, are both reported.
for _mut in LEAK NOCLOSE; do
	robust_build "$W/bin/robust_test_$_mut" -DROBUST_MUTANT_$_mut
	rc=$?
	expect_rc "the robust_test mutant $_mut builds" "$rc" 0
	[ "$rc" -eq 0 ] || continue
	if env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test_$_mut" all \
	    >"$W/robust-$_mut.out" 2>&1; then
		bad "mutant caught: robust_test with $_mut passes"
	else
		ok "mutant caught: robust_test with $_mut fails"
	fi
done
# The image bounds check can fail: a library that reads four bytes of the
# image before it looks for the NUL reads past a one-byte image, and the test
# whose image ends at a guard page catches it.  The file that holds the check
# is found by the definition of the check, and it must be exactly one file:
# with two of them the mutation would reach neither, and with none of them
# the check has moved and the mutation is not applied.
rm -rf "$W/mut-image"
mkdir -p "$W/mut-image"
libcuda_copy "$W/mut-image/" && cp "$L"/*.h "$W/mut-image/"
_mut_image=$(grep -l '^cuda_module_image_check(' $LIBCUDA_SRCS)
_mut_count=$(printf '%s\n' "$_mut_image" | grep -c .)
rc=2
if [ "$_mut_count" -eq 1 ]; then
	sed 's/^\tconst unsigned char \*b = image;$/&\
\tvolatile unsigned char w = b[0] | b[1] | b[2] | b[3];\
\t(void)w;/' "$_mut_image" >"$W/mut-image/$(basename "$_mut_image")"
	cmp -s "$_mut_image" "$W/mut-image/$(basename "$_mut_image")"
	rc=$?
fi
# Only "the two differ" proves that the mutation was applied: "the two are
# the same" means the sed did not match and "cmp failed" means there was
# nothing to compare.
[ "$rc" -eq 1 ]
rc=$?
expect_rc "the image bounds mutant differs from the source" "$rc" 0
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$W/mut-image" \
    -I"$SDK" -I"$T" "$T/robust_test.c" $(libcuda_sources_in "$W/mut-image") -lthr \
    -o "$W/bin/robust_test_imagemut" >"$W/build-imagemut.log" 2>&1
rc=$?
expect_rc "the image bounds mutant builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	if env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test_imagemut" \
	    review-image >"$W/robust-imagemut.out" 2>&1; then
		bad "mutant NOT caught: robust_test review-image passed with the read-ahead mutant"; sed -n "1,20p" "$W/robust-imagemut.out"
	else
		ok "mutant caught: the image read ahead of its NUL fails"
	fi
fi
# The cancel guard of the retain can fail: without it a retain cancelled while
# it waits for a teardown leaves the registry lock held, and the test turns
# that hang into a failure with an alarm.
rm -rf "$W/mut-retain"
mkdir -p "$W/mut-retain"
libcuda_copy "$W/mut-retain/" && cp "$L"/*.h "$W/mut-retain/"
awk '/^\t\(void\)pthread_setcancelstate\(PTHREAD_CANCEL_DISABLE, &old\);$/ { \
    getline nxt; \
    if (nxt ~ /primary_retain_body\(context, device\);/) \
        print "\told = PTHREAD_CANCEL_ENABLE;"; \
    else \
        print; \
    print nxt; next } { print }' "$L/cuda_registry_context.c" \
    >"$W/mut-retain/cuda_registry_context.c"
grep -q 'result = primary_retain_body(context, device);' \
    "$W/mut-retain/cuda_registry_context.c"
rc=$?
expect_rc "the retain guard mutant still calls the retain" "$rc" 0
cmp -s "$L/cuda_registry_context.c" "$W/mut-retain/cuda_registry_context.c"
rc=$?
[ "$rc" -ne 0 ]
rc=$?
expect_rc "the retain guard mutant differs from the source" "$rc" 0
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$W/mut-retain" \
    -I"$SDK" -I"$T" "$T/robust_test.c" $(libcuda_sources_in "$W/mut-retain") -lthr \
    -o "$W/bin/robust_test_retainmut" >"$W/build-retainmut.log" 2>&1
rc=$?
expect_rc "the retain guard mutant builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test_retainmut" \
	    review-retain >"$W/robust-retainmut.out" 2>&1
	rc=$?
	# 142: the alarm of the test fired, the registry lock was left held.
	# Only the retain cancel test runs, and its own name is in the output:
	# the hang of another test does not count as the catch.
	if [ "$rc" -eq 142 ] &&
	    grep -q 'fake_cancel_retain_waiting' "$W/robust-retainmut.out"; then
		ok "mutant caught: a retain cancelled in its wait strands the lock without the guard"
	else
		bad "mutant NOT caught: robust_test review-retain ended with $rc, not the alarm (142) of fake_cancel_retain_waiting, without the retain cancel guard"
		sed -n '1,20p' "$W/robust-retainmut.out"
	fi
fi
cc $CFLAGS -pthread -I"$SDK" -o "$W/bin/launch_abi" -x c - -L"$O/lib" -lcuda \
    -lthr >"$W/build-launch-abi.log" 2>&1 <<'EOC'
#include <cuda.h>
#include <stdio.h>
#include <string.h>
/* The module calls resolve through the shared library and the proc table. */
int
main(void)
{
	static const char *names[] = { "cuModuleLoadData", "cuModuleLoadDataEx",
	    "cuModuleUnload", "cuModuleGetFunction", "cuModuleGetGlobal",
	    "cuLaunchKernel" };
	void *p;
	CUdriverProcAddressQueryResult st;
	unsigned i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		p = NULL;
		if (cuGetProcAddress_v2(names[i], &p, 13000, 0, &st) != CUDA_SUCCESS ||
		    p == NULL || st != CU_GET_PROC_ADDRESS_SUCCESS) {
			printf("FAIL %s\n", names[i]);
			return (1);
		}
	}
	return (0);
}
EOC
rc=$?
expect_rc "the module-call program builds against the shared library" "$rc" 0
[ "$rc" -eq 0 ] && run_case "the module and launch calls are in the proc table" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/launch_abi"
sh -n "$SRC/tests/libcuda_test.sh"
rc=$?
expect_rc "the test runner passes sh -n" "$rc" 0
python3 -I - "$L" "$T" "$SDK/cuda.h" "$SRC/tests/libcuda_test.sh" <<'PY'
import os, sys
roots = sys.argv[1:3]
files = []
for root in roots:
    for base, dirs, names in os.walk(root):
        for name in names:
            if not name.endswith(".json"):
                files.append(os.path.join(base, name))
files.extend(sys.argv[3:])
bad = []
for path in files:
    with open(path, errors="replace") as f:
        head = "".join(f.readline() for _ in range(12))
    if "SPDX-License-Identifier: BSD-2-Clause" not in head:
        bad.append(path)
assert not bad, bad
PY
rc=$?
expect_rc "every new source, script, Makefile and man page has BSD-2-Clause provenance" "$rc" 0

# ---- guards of the nvrm provider (negative tests) -------------------------
# The library sources are compiled into the program: the enumeration over the
# limit is refused and keeps no count, and a process with another's privilege
# (issetugid) never loads the library the environment names.
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" -I"$SDK" \
    -I"$T" "$T/nvrm_guard_test.c" $LIBCUDA_SRCS \
    -lthr -o "$W/bin/nvrm_guard_test" >"$W/build-guard.log" 2>&1
rc=$?
expect_rc "nvrm_guard_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-guard.log"
if [ "$rc" -eq 0 ]; then
	run_case "the enumeration over the device limit is refused and keeps no count" \
	    env CUDA_NATIVE_BACKEND=nvrm "$W/bin/nvrm_guard_test" enumerate
	GM=$W/guard-marker
	mkdir -p "$GM"
	cat >"$GM/ctor.c" <<'EOF2'
#include <stdio.h>
#include <stdlib.h>
__attribute__((constructor)) static void
marked(void)
{
	const char *path = getenv("GUARD_MARKER");
	FILE *f = path != NULL ? fopen(path, "w") : NULL;

	if (f != NULL)
		fclose(f);
}
EOF2
	cc -shared -fPIC -o "$GM/libguard.so" "$GM/ctor.c" >"$GM/ctor.log" 2>&1
	rc=$?
	expect_rc "the guard test library builds" "$rc" 0
	if [ "$rc" -eq 0 ]; then
		env GUARD_MARKER="$GM/plain.marker" \
		    CUDA_NATIVE_NVRM_LIBRARY="$GM/libguard.so" \
		    "$W/bin/nvrm_guard_test" env >"$GM/plain.out" 2>&1
		[ -f "$GM/plain.marker" ]
		expect_rc "an ordinary process loads the library the environment names" $? 0
		env GUARD_MARKER="$GM/priv.marker" \
		    CUDA_NATIVE_NVRM_LIBRARY="$GM/libguard.so" \
		    "$W/bin/nvrm_guard_test" env privileged >"$GM/priv.out" 2>&1
		[ ! -f "$GM/priv.marker" ]
		expect_rc "a setuid-style process does not load the library the environment names" $? 0
	fi
fi

jobs_flush
printf 'SUMMARY: %d checks passed, %d failed' "$PASS" "$FAIL"
if [ "$SKIP" -gt 0 ]; then
	printf ', %d skipped' "$SKIP"
fi
printf '\n'
[ "$FAIL" -eq 0 ]
