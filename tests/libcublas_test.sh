#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Native CUDA C1.7: the conformance checker cublas-conf and
# the cuBLAS subset.  Build and test a FRESH COPY OF THE INDEX, never the
# working tree.  Stage every new file and every edit before running.
# TMPDIR must name an existing scratch directory; never use the system /tmp.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "libcublas_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
W=$(mktemp -d "$TMPDIR/libcublas-test.XXXXXXXX") || exit 99
JOB_ORDER=
JOBTAG=
trap 'jobs_kill; rm -rf "$W"' EXIT INT TERM
unset CUDA_NATIVE_BACKEND CUBLAS_NATIVE_BACKEND FAKE_MUTANT

PASS=0
FAIL=0
SKIP=0
jobs_kill() { :; }	# until the jobs are set up (par_frame.sh)
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}

SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
rc=$?
expect_rc "fresh copy of the staged tree" "$rc" 0
L=$SRC/lib/libcublas
T=$SRC/tests/libcublas
SDKINC=$SRC/lib/cuda-native/sdk/include
[ -f "$L/conf/conf_main.c" ] && [ -f "$T/fake_cublas.c" ] &&
    [ -f "$L/schema/cublas-conf-1.schema.json" ]
rc=$?
expect_rc "the staged copy holds the checker, the fake library and the schema" "$rc" 0
[ "$rc" -eq 0 ] || exit 98
mkdir -p "$W/bin" "$W/fake" "$W/gen"

# Where the time goes: the build of libcublas with the device backend, the SDK, and
# the two libraries before them, each a Makefile that ran its compiles one after the
# between programs here, so the compiler cache of par_frame.sh has nothing to
# keep (PAR_LIB_SRCS is empty).  LIBCUBLAS_TEST_JOBS is how many compiles run at
# the same time (default: see par_frame.sh).
PAR_LIB_SRCS=
PAR_SKIP_DIR=$SRC/tests
PAR_JOBS_REQUEST=${LIBCUBLAS_TEST_JOBS:-}
. "$HERE/par_frame.sh"
LLVM=${LLVM:-/usr/local/llvm23}
build_sdk() {	# the libraries the SDK carries and the SDK; the rc of each in a file
	sh "$SRC/lib/cuda-native/mklibs.sh" "$W/cnlibs" >"$W/mklibs.log" 2>&1
	echo $? >"$W/mklibs.rc"
	CUDA_NATIVE_LIBDIR=$W/cnlibs sh "$SRC/lib/cuda-native/mksdk.sh" "$W/sdk" >"$W/mksdk.log" 2>&1
	echo $? >"$W/mksdk.rc"
}
if [ -x "$LLVM/bin/clang" ]; then job sdk build_sdk; fi
sdk_rc() {	# sdk_rc FILE: the rc a job wrote (99: the job never got so far)
	cat "$W/$1" 2>/dev/null || echo 99
}

# ---- the generated files ----------------------------------------------------
# The wrappers of the entry points with many parameters, their argument
# structs and the calls of the checker are written from the one table.
A=$L/api
for _m in header wrapper calls; do
	awk -v mode=$_m -f "$A/genapi.awk" "$A/cublas_api.def" >"$W/gen/$_m.out" 2>"$W/gen/$_m.err"
	expect_rc "genapi.awk writes the $_m file" "$?" 0
done
mv "$W/gen/header.out" "$W/gen/cublas_api_args.h"
mv "$W/gen/wrapper.out" "$W/gen/cublas_api_gen.c"
mv "$W/gen/calls.out" "$W/gen/conf_calls.inc"
awk -v mode=nosuch -f "$A/genapi.awk" "$A/cublas_api.def" >"$W/gen/none.out" 2>&1
[ "$(grep -vc '^/\* Generated' "$W/gen/none.out")" -eq 0 ]
expect_rc "an unknown genapi.awk mode writes nothing but the banner" "$?" 0

# ---- the checker builds ----------------------------------------------------
# Through the Makefile that ships, with the generated calls in the object
# directory: a glob of the sources would hide a file the Makefile lacks.
CFLAGS="-std=gnu11 -Wall -Wextra -Werror -I$SDKINC"
O=$W/obj
mkdir -p "$O/conf"
(cd "$L/conf" && MAKEOBJDIR="$O/conf" SDKINC="$SDKINC" make -j "$JOBS") >"$W/build-conf.log" 2>&1
rc=$?
expect_rc "cublas-conf builds through its Makefile with -Werror" "$rc" 0
[ "$rc" -eq 0 ] || { sed -n '1,40p' "$W/build-conf.log"; exit 98; }
cp "$O/conf/cublas-conf" "$W/bin/cublas-conf"
CONF=$W/bin/cublas-conf
unset LD_LIBRARY_PATH
FAKE_SRCS="$T/fake_cublas.c $T/fake_cublas_lt.c $W/gen/cublas_api_gen.c"
cc $CFLAGS -I"$W/gen" -I"$A" -shared -fPIC -o "$W/fake/libcublas.so.13" $FAKE_SRCS -lm \
    >"$W/build-fake.log" 2>&1
rc=$?
expect_rc "the fake library builds" "$rc" 0
[ "$rc" -eq 0 ] || { sed -n '1,40p' "$W/build-fake.log"; exit 98; }
FAKE=$W/fake/libcublas.so.13

# ---- the checker passes a correct library ----------------------------------
"$CONF" --lib "$FAKE" >"$W/green.out" 2>&1
rc=$?
expect_rc "cublas-conf passes the correct fake library" "$rc" 0
tail -n 1 "$W/green.out"
for _e in cublasSgemm_v2 cublasSgemmBatched cublasSgemmStridedBatched \
    cublasGemmEx cublasGemmBatchedEx cublasGemmStridedBatchedEx; do
	awk -v e="$_e" '$1 == e && $3 >= 60 && $3 == $4 && $5 == "pass" { f = 1 } END { exit !f }' \
	    "$W/green.out"
	expect_rc "$_e passes at least sixty cases" "$?" 0
done
"$CONF" --list >"$W/list.out"
rc=$?
expect_rc "--list answers" "$rc" 0
[ "$(wc -l <"$W/list.out" | tr -d ' ')" -eq 26 ]
expect_rc "--list names the 26 entry points" "$?" 0
grep -q 'cublasStrsmBatched	refused' "$W/list.out"
expect_rc "--list marks the refused entry points" "$?" 0

# ---- the JSON follows the schema -------------------------------------------
V="python3 -I $SRC/tests/libnvrm/schema_validate.py $L/schema/cublas-conf-1.schema.json"
"$CONF" --lib "$FAKE" --json >"$W/doc.json" 2>&1
rc=$?
expect_rc "--json passes the correct library" "$rc" 0
$V "$W/doc.json" >"$W/doc.schema" 2>&1
expect_rc "the --json document validates against cublas-conf/1" "$?" 0
python3 -I - "$W/doc.json" <<'PY'
import json
import sys

doc = json.load(open(sys.argv[1], encoding="utf-8"))
assert doc["ok"] is True and doc["failed"] == 0, doc["failed"]
v = doc["version"]
assert v["string"] == "%d.%d.%d" % (v["major"], v["minor"], v["patch"]), v
assert len(doc["entries"]) == 26
assert doc["cases"] == sum(e["cases"] for e in doc["entries"])
assert all(e["status"] == "pass" for e in doc["entries"])
PY
expect_rc "the document is consistent: version parts, totals, every entry passes" "$?" 0
"$CONF" --lib "$FAKE" --jsonl >"$W/doc.jsonl" 2>&1
rc=$?
expect_rc "--jsonl passes the correct library" "$rc" 0
$V "$W/doc.jsonl" >"$W/jsonl.schema" 2>&1
expect_rc "every --jsonl line validates against cublas-conf/1" "$?" 0
[ "$(wc -l <"$W/doc.jsonl" | tr -d ' ')" -eq 28 ]
expect_rc "--jsonl is a header, 26 entry lines and a total" "$?" 0

# ---- the checker catches every planted fault -------------------------------
# mutant NUMBER ENTRY: the fake library with that fault must fail, and the
# entry point named must be the one that fails.
mutant() {
	FAKE_MUTANT=$1 "$CONF" --lib "$FAKE" --json >"$W/m$1.json" 2>&1
	rc=$?
	expect_rc "fault $1 ($3) makes cublas-conf fail" "$rc" 1
	python3 -I - "$W/m$1.json" "$2" <<'PY'
import json
import sys

doc = json.load(open(sys.argv[1], encoding="utf-8"))
bad = [e["name"] for e in doc["entries"] if e["failed"] > 0]
want = sys.argv[2].split(",")
assert all(w in bad for w in want), (want, bad)
PY
	expect_rc "fault $1 fails $2" "$?" 0
}
# The faults of the arithmetic must fail every GEMM form, not one.
ALL_GEMM=cublasSgemm_v2,cublasSgemmBatched,cublasSgemmStridedBatched,cublasGemmEx,cublasGemmBatchedEx,cublasGemmStridedBatchedEx
mutant 1 $ALL_GEMM "beta ignored"
mutant 2 cublasSgemm_v2 "op A swapped"
mutant 3 cublasGemmEx "ldb read as ldc"
mutant 4 cublasSgemmStridedBatched "a padding row of C is written"
mutant 5 cublasSgemm_v2 "negative sizes accepted"
mutant 6 cublasGemmEx "unsupported types accepted"
mutant 7 cublasGemmStridedBatchedEx "C read when beta is zero"
mutant 8 cublasSgemmStridedBatched "second matrix of a batch not offset"
mutant 9 cublasGetStatusString "status text changed"
mutant 10 cublasStrsmBatched "refused entry point answers success"
mutant 11 cublasDestroy_v2 "destroy of a null handle succeeds"
mutant 12 $ALL_GEMM "alpha ignored"
mutant 13 cublasGemmBatchedEx "output rounded to half twice"
mutant 14 $ALL_GEMM "leading dimensions not checked"
mutant 15 cublasGetVersion_v2 "version number wrong"

# A library that lacks an entry point.
cc $CFLAGS -I"$W/gen" -I"$A" -DcublasSgemm_v2=fake_renamed_sgemm -shared -fPIC \
    -o "$W/fake/libcublas-omit.so" $FAKE_SRCS -lm >"$W/build-omit.log" 2>&1
expect_rc "the fake library without cublasSgemm_v2 builds" "$?" 0
"$CONF" --lib "$W/fake/libcublas-omit.so" >"$W/omit.out" 2>&1
rc=$?
expect_rc "a library without cublasSgemm_v2 fails" "$rc" 1
grep -q 'does not export cublasSgemm_v2' "$W/omit.out"
expect_rc "the failure names the missing entry point" "$?" 0

# A library the checker could not exercise must fail, never pass: a missing
# create, a missing member of a group the runner calls, and --entry.
cc $CFLAGS -I"$W/gen" -I"$A" -DcublasCreate_v2=fake_renamed_create -shared -fPIC \
    -o "$W/fake/libcublas-nocreate.so" $FAKE_SRCS -lm >"$W/build-nocreate.log" 2>&1
expect_rc "the fake library without cublasCreate_v2 builds" "$?" 0
"$CONF" --lib "$W/fake/libcublas-nocreate.so" --entry cublasGemmEx >"$W/nocreate.out" 2>&1
expect_rc "a library without cublasCreate_v2 fails --entry cublasGemmEx" "$?" 1
grep -q 'not run' "$W/nocreate.out"
expect_rc "the failure says the entry point did not run" "$?" 0
cc $CFLAGS -I"$W/gen" -I"$A" -DcublasLtCreate=fake_renamed_ltcreate -shared -fPIC \
    -o "$W/fake/libcublas-noltcreate.so" $FAKE_SRCS -lm >"$W/build-noltcreate.log" 2>&1
expect_rc "the fake library without cublasLtCreate builds" "$?" 0
"$CONF" --lib "$W/fake/libcublas-noltcreate.so" --entry cublasStrsmBatched >"$W/noltcreate.out" 2>&1
expect_rc "a refused entry point whose objects are missing fails, it does not crash" "$?" 1
grep -q 'does not export cublasLtCreate' "$W/noltcreate.out"
expect_rc "the failure names the export that is missing" "$?" 0
"$CONF" --lib "$W/fake/libcublas-noltcreate.so" --entry cublasLtMatmulDescCreate >/dev/null 2>&1
expect_rc "a group with a missing member fails under --entry" "$?" 1
"$CONF" --lib "$FAKE" --entry cublasCreate_v2 --json >"$W/entry-one.json" 2>&1
python3 -I - "$W/entry-one.json" <<'PY'
import json
import sys

doc = json.load(open(sys.argv[1], encoding="utf-8"))
ran = [e["name"] for e in doc["entries"] if e["cases"] > 0]
assert ran == ["cublasCreate_v2"], ran
PY
expect_rc "--entry records cases for that entry point only" "$?" 0
# A conforming library may differ from the fake in how it accumulates and
# in its release number.
FAKE_MUTANT=16 "$CONF" --lib "$FAKE" >/dev/null 2>&1
expect_rc "a library of another minor and patch of the same major passes" "$?" 0
FAKE_MUTANT=17 "$CONF" --lib "$FAKE" >/dev/null 2>&1
expect_rc "a library that accumulates a 16F compute in half precision passes" "$?" 0
mutant 18 cublasGemmEx,cublasGemmBatchedEx,cublasGemmStridedBatchedEx "the product skipped for a 16F compute type only"
# The conversions of gemm_math.h against the compiler's own: all patterns, a
# sweep of the floats and every tie.
cc -std=gnu11 -Wall -Wextra -Werror -I"$L" -I"$SDKINC" -o "$W/bin/convert_test" "$T/convert_test.c" -lm \
    >"$W/build-convert.log" 2>&1
expect_rc "the conversion test builds" "$?" 0
"$W/bin/convert_test" >"$W/convert.out" 2>&1
expect_rc "the half and bfloat16 conversions equal the compiler's, every pattern and every tie" "$?" 0
tail -1 "$W/convert.out"
# The scalars of the narrow cell (the code of the device kernels) on the host: four inputs, by value and by pointer, alpha and beta of zero.
cc -std=gnu11 -Wall -Wextra -Werror -I"$L" -I"$A" -I"$SDKINC" -o "$W/bin/lt_scalars_test" "$T/lt_scalars_test.c" -lm \
    >"$W/build-lt-scalars.log" 2>&1
expect_rc "the narrow scalars test builds" "$?" 0
"$W/bin/lt_scalars_test" >"$W/lt-scalars.out" 2>&1
expect_rc "alpha and beta of the narrow cell, by value and by pointer, with a zero alpha or beta" "$?" 0
tail -1 "$W/lt-scalars.out"
# The cross block of the two Makefiles: nothing changes without CROSS_TARGET, a target and a sysroot reach the C, the CUDA host side and the
# link, and a target without a sysroot is refused.
sh "$SRC/tests/libcublas_cross_test.sh" >"$W/cross.out" 2>&1
expect_rc "the cross block of the Makefiles (CROSS_TARGET and SYSROOT reach the compiler and the linker; without them nothing changes)" "$?" 0
tail -1 "$W/cross.out"
cc -std=gnu11 -Wall -Wextra -Werror -I"$L" -I"$A" -I"$SDKINC" \
    -o "$W/bin/plan_test" "$T/plan_test.c" >"$W/build-plan.log" 2>&1
expect_rc "the batch plan test builds" "$?" 0
"$W/bin/plan_test" >"$W/plan.out" 2>&1
expect_rc "the device runs tile every batch size around the limit" "$?" 0

# ---- usage errors ----------------------------------------------------------
"$CONF" --help >"$W/help.out" 2>&1
expect_rc "--help exits 0" "$?" 0
for _o in --lib --memory --large --entry --json --jsonl --list --version; do
	grep -q -- "^  $_o " "$W/help.out" || missing_opt="$missing_opt $_o"
done
[ -z "${missing_opt:-}" ] && grep -q '^exit: 0 every case passed' "$W/help.out"
expect_rc "--help names every option and the exit codes${missing_opt:+ (missing:$missing_opt)}" "$?" 0
"$CONF" --lib libcublas.so.13 >/dev/null 2>"$W/rel.err"
expect_rc "a library name without a slash that the linker does not find is a usage error" "$?" 2
grep -q 'give a path such as ./libcublas.so.13' "$W/rel.err"
expect_rc "the error says to give a path or set LD_LIBRARY_PATH" "$?" 0
"$CONF" --bogus >/dev/null 2>"$W/bogus.err"
expect_rc "an unknown option is a usage error" "$?" 2
grep -q -- '--bogus' "$W/bogus.err"
expect_rc "the usage error names the option" "$?" 0
"$CONF" --lib "$W/fake/nosuch.so" >/dev/null 2>&1
expect_rc "a library that cannot be loaded is a usage error" "$?" 2
"$CONF" --entry cublasNoSuch >/dev/null 2>"$W/noentry.err"
expect_rc "an unknown entry point is a usage error" "$?" 2
grep -q -- '--list' "$W/noentry.err"
expect_rc "the usage error points at --list" "$?" 0
"$CONF" --json --jsonl >/dev/null 2>&1
expect_rc "two output forms are a usage error" "$?" 2
"$CONF" --memory nowhere --lib "$FAKE" >/dev/null 2>"$W/nomem.err"
expect_rc "an unknown memory model is a usage error" "$?" 2
grep -q 'host or device' "$W/nomem.err"
expect_rc "the usage error names the memory models" "$?" 0
"$CONF" --memory device --lib "$FAKE" >/dev/null 2>"$W/nodev.err"
rc=$?
if [ "$rc" -eq 2 ]; then
	grep -q 'libcudart.so.13' "$W/nodev.err"
	expect_rc "--memory device without the runtime names libcudart.so.13" "$?" 0
fi
"$CONF" --lib "$FAKE" --entry cublasSgemm_v2 >"$W/one.out" 2>&1
expect_rc "--entry runs one entry point" "$?" 0
[ "$(grep -c 'implemented *[1-9]' "$W/one.out")" -eq 1 ]
expect_rc "--entry reports only that entry point" "$?" 0

# ---- the libraries build ----------------------------------------------------
mkdir -p "$O/lt" "$O/blas"
(cd "$L/lt" && MAKEOBJDIR="$O/lt" SDKINC="$SDKINC" make -j "$JOBS") >"$W/build-lt.log" 2>&1
rc=$?
expect_rc "libcublasLt builds with BSD make and -Werror" "$rc" 0
[ "$rc" -eq 0 ] || { sed -n '1,40p' "$W/build-lt.log"; exit 98; }
(cd "$L" && MAKEOBJDIR="$O/blas" LT_OBJ="$O/lt" SDKINC="$SDKINC" make -j "$JOBS") \
    >"$W/build-blas.log" 2>&1
rc=$?
expect_rc "libcublas builds with BSD make and -Werror" "$rc" 0
[ "$rc" -eq 0 ] || { sed -n '1,40p' "$W/build-blas.log"; exit 98; }
LIB=$O/blas/libcublas.so.13
LIBLT=$O/lt/libcublasLt.so.13
LD_LIBRARY_PATH=$O/blas:$O/lt
export LD_LIBRARY_PATH
for _l in "$LIB" "$LIBLT"; do
	readelf -p .comment "$_l" 2>/dev/null | grep -q 'Linker: LLD'
	expect_rc "$(basename "$_l") was linked by LLD" "$?" 0
done
readelf -d "$LIB" 2>/dev/null | grep -q 'SONAME.*libcublas.so.13'
expect_rc "libcublas has the soname libcublas.so.13" "$?" 0
readelf -d "$LIBLT" 2>/dev/null | grep -q 'SONAME.*libcublasLt.so.13'
expect_rc "libcublasLt has the soname libcublasLt.so.13" "$?" 0
readelf -d "$LIB" 2>/dev/null | awk '/NEEDED/ { gsub(/[][]/, "", $NF); print $NF }' |
    sort >"$W/needed.actual"
printf '%s\n' libc.so.7 libcublasLt.so.13 | sort >"$W/needed.expected"
cmp -s "$W/needed.actual" "$W/needed.expected"
expect_rc "libcublas needs libc and libcublasLt only" "$?" 0
readelf -d "$LIB" "$LIBLT" 2>/dev/null | grep -Eqi 'linux|nvidia'
[ $? -ne 0 ]
expect_rc "the libraries have no Linux or NVIDIA binary dependency" "$?" 0
map_exports() {	# map_exports MAP; one exported symbol per line
	awk '/global:/ { inside = 1; next } /local:/ { inside = 0 }
	    inside && $1 ~ /^[A-Za-z_][A-Za-z0-9_]*;$/ { sub(/;$/, "", $1); print $1 }' "$1"
}
for _pair in "$L/Version.map $LIB" "$L/lt/Version.map $LIBLT"; do
	set -- $_pair
	map_exports "$1" | sort >"$W/exports.expected"
	nm -D --defined-only "$2" 2>/dev/null |
	    awk 'NF >= 3 { sub(/@@.*/, "", $3); print $3 }' | sort >"$W/exports.actual"
	cmp -s "$W/exports.actual" "$W/exports.expected"
	expect_rc "the dynamic exports of $(basename "$2") match its version map exactly" "$?" 0
done

# Every function the public headers declare is exported by one of the two
# libraries: a declaration without an export is a link error in a program
# that uses it.
grep -ho 'cublas[A-Za-z0-9_]*(' "$SDKINC"/cublas*.h |
    sed 's/(//' | sort -u >"$W/header-all"
nm -D --defined-only "$LIB" "$LIBLT" 2>/dev/null |
    awk 'NF >= 3 { sub(/@@.*/, "", $3); print $3 }' | sort -u >"$W/exports.all"
missing=
while read -r _name; do
	grep -qx "$_name" "$W/exports.all" || missing="$missing $_name"
done <"$W/header-all"
[ -z "$missing" ]
expect_rc "every function the headers declare is exported${missing:+ (missing:$missing)}" "$?" 0

# ---- the handle entry points, on the library --------------------------------
for _e in cublasCreate_v2 cublasDestroy_v2 cublasGetVersion_v2 \
    cublasSetStream_v2 cublasSetMathMode cublasSetWorkspace_v2 \
    cublasGetStatusString; do
	"$CONF" --lib "$LIB" --entry "$_e" --json >"$W/lib-$_e.json" 2>&1
	expect_rc "cublas-conf passes $_e on libcublas" "$?" 0
done
"$CONF" --lib "$LIB" --entry cublasCreate_v2 --json >"$W/lib-create.json" 2>&1
python3 -I - "$W/lib-create.json" <<'PY'
import json
import sys

doc = json.load(open(sys.argv[1], encoding="utf-8"))
create = [e for e in doc["entries"] if e["name"] == "cublasCreate_v2"][0]
assert create["cases"] >= 3 and create["failed"] == 0, create
PY
expect_rc "the create cases ran and none failed" "$?" 0
CUBLAS_NATIVE_BACKEND=nosuch "$CONF" --lib "$LIB" --entry cublasCreate_v2 >"$W/nobackend.out" 2>&1
expect_rc "a backend the library does not have makes cublasCreate fail" "$?" 1
grep -q 'CUBLAS_NATIVE_BACKEND="nosuch" is not a backend; use "device" or "host"' "$W/nobackend.out"
expect_rc "the library says on standard error which variable and which values" "$?" 0
# The host backend: every GEMM form on the library itself, every case.
CUBLAS_NATIVE_BACKEND=host "$CONF" --lib "$LIB" --json >"$W/host.json" 2>&1
expect_rc "cublas-conf passes libcublas on the host backend" "$?" 0
python3 -I - "$W/host.json" <<'PY'
import json
import sys

doc = json.load(open(sys.argv[1], encoding="utf-8"))
assert doc["ok"] is True, doc["failed"]
by = {e["name"]: e["cases"] for e in doc["entries"]}
# The cases of each GEMM form: the positive axes (sizes, operation pairs,
# alpha and beta pairs, type combinations, batch sizes) and the negative rows
# that apply to the form.  A changed axis or row changes a number here.
SIZES, OPS, PAIRS, EX_COMBOS, BATCH_SIZES = 12, 4, 4, 6, 2
plain = SIZES * OPS * PAIRS
want = {"cublasSgemm_v2": plain + 18,
        "cublasSgemmBatched": plain * BATCH_SIZES + 20,
        "cublasSgemmStridedBatched": plain * BATCH_SIZES + 20,
        "cublasGemmEx": plain * EX_COMBOS + 26,
        "cublasGemmBatchedEx": plain * EX_COMBOS * BATCH_SIZES + 28,
        "cublasGemmStridedBatchedEx": plain * EX_COMBOS * BATCH_SIZES + 28}
for name, cases in want.items():
    assert by[name] == cases, (name, by[name], cases)
PY
expect_rc "every GEMM form ran its positive and negative cases, none dropped" "$?" 0
# A library built without the SDK has no kernels: a device GEMM answers
# NOT_SUPPORTED and says why on standard error, never a wrong result.
"$CONF" --lib "$LIB" --entry cublasSgemm_v2 >"$W/sgemm-early.out" 2>&1
expect_rc "a library built without the SDK refuses a device GEMM" "$?" 1
grep -q 'NOT_SUPPORTED (15)' "$W/sgemm-early.out"
expect_rc "the failure is the status NOT_SUPPORTED (15)" "$?" 0
grep -q 'built without device kernels; rebuild with CUDA_NATIVE_SDK=<dir> or set CUBLAS_NATIVE_BACKEND=host' "$W/sgemm-early.out"
expect_rc "the library says on standard error that it has no kernels and what to do" "$?" 0
for _e in cublasLtCreate cublasLtDestroy cublasLtMatmulDescCreate \
    cublasLtMatmulDescDestroy cublasLtMatmulDescSetAttribute \
    cublasLtMatrixLayoutCreate cublasLtMatrixLayoutDestroy \
    cublasLtMatrixLayoutSetAttribute cublasLtMatmulPreferenceCreate \
    cublasLtMatmulPreferenceDestroy cublasStrsmBatched \
    cublasLtMatmulAlgoGetHeuristic cublasLtMatmul; do
	"$CONF" --lib "$LIB" --entry "$_e" >"$W/lib-$_e.out" 2>&1
	expect_rc "cublas-conf passes $_e on the libraries" "$?" 0
done

# ---- the device backend ------------------------------------------------------
# The kernels are CUDA C++ built by the native toolchain, so this needs the
# SDK tree: mksdk.sh builds it and clang compiles the device code.  The PTX
# compiler helper is the golden one of the other suites (the fake provider
# runs no device code), so the section checks what the toolchain makes of the
# source, that the library links the runtime, and that a GEMM reaches the
# provider.  The arithmetic is checked on the host backend, which runs the
# same gemm_math.h.
grep -A1 '^.Dv CUBLAS_STATUS_INVALID_VALUE$' "$L/man/libcublas.3" |
    grep -q 'for an algorithm this library did not make' &&
    grep -q 'always 0 for no split' "$L/man/libcublas.3"
expect_rc "Lt manual matches algorithm and split-K checks" "$?" 0
python3 -I -B "$T/scalar_ptx_test.py"
expect_rc "scalar PTX lowering preserves operand offsets and types" "$?" 0
if [ -x "$LLVM/bin/clang" ]; then
	job_wait_last
	expect_rc "mklibs.sh builds the libraries the SDK carries" "$(sdk_rc mklibs.rc)" 0
	expect_rc "mksdk.sh builds the SDK" "$(sdk_rc mksdk.rc)" 0
	cc $CFLAGS "$T/matrix_transfer_test.c" "$W/sdk/lib64/libcuda.so.1" \
	    "$W/sdk/lib64/libcudart.so.13" -o "$W/bin/matrix_transfer_test" &&
	    LD_LIBRARY_PATH=$O/lt:$W/sdk/lib64 CUDA_NATIVE_BACKEND=fake \
	    "$W/bin/matrix_transfer_test" "$LIB"
	expect_rc "matrix transfers preserve padding and mapped and runtime memory" "$?" 0
	# The kernels compile with $LLVM's clang: its --cuda-path is the SDK's
	# view of its major, whose libdevice that major built
	# (cuda-native-toolchain(7)); the SDK root serves the SDK's own clang,
	# which the library's Makefile uses.
	llvm_major=$("$LLVM/bin/clang++" --version 2>/dev/null | sed -n 's/.*clang version \([0-9][0-9]*\)\..*/\1/p' | sed -n 1p)
	llvm_cuda_path=$W/sdk/libexec/cuda-native/clang/$llvm_major
	[ -n "$llvm_major" ] && [ -d "$llvm_cuda_path" ] || llvm_cuda_path=$W/sdk
	"$LLVM/bin/clang++" -x cuda --cuda-path="$llvm_cuda_path" --cuda-gpu-arch=sm_120 \
	    --cuda-device-only -S -O2 -Wno-unknown-cuda-version -Wall -Wextra -Werror \
	    -I"$L" -I"$A" -o "$W/device.ptx" "$L/device/cublas_device.cu" \
	    >"$W/device-ptx.log" 2>&1
	expect_rc "the kernels compile to PTX for sm_120 with -Werror" "$?" 0
	grep -q '^\.visible \.entry .*gemm_strided_kernel' "$W/device.ptx" &&
	    grep -q '^\.visible \.entry .*gemm_pointer_kernel' "$W/device.ptx"
	expect_rc "the PTX has the two kernels as entries" "$?" 0
	grep -Eq '^[[:space:]]*\.extern' "$W/device.ptx"
	[ $? -eq 1 ]
	expect_rc "the PTX has no external function: nothing outside the SDK is called" "$?" 0
	mkdir -p "$W/fxptx"
	cat >"$W/fxptx/nvptx-compile" <<'FXEOF'
#!/bin/sh
case $1 in
--help) echo "usage: nvptx-compile --sm N"; exit 0 ;;
esac
cat >/dev/null
cat "$GOLDEN_IMG"
FXEOF
	chmod 755 "$W/fxptx/nvptx-compile"
	GOLDEN_IMG=$SRC/tests/data/ptxas/vector_add.sm120.nvptximg
	CUDA_NATIVE_PTX_COMPILER=$W/fxptx/nvptx-compile
	export GOLDEN_IMG CUDA_NATIVE_PTX_COMPILER
	mkdir -p "$O/dev"
	# the plain mode is asked for by name: the default of the Makefile is the scalar mode
	(cd "$L" && MAKEOBJDIR="$O/dev" LT_OBJ="$O/lt" SDKINC="$SDKINC" CUDA_NATIVE_SDK="$W/sdk" CB_SCALAR_PTX=no make -j "$JOBS") \
	    >"$W/build-dev.log" 2>&1
	rc=$?
	expect_rc "libcublas builds with the device backend" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-dev.log"
	dev_rc=$rc
	# The build that the test boot kit asks for is the scalar mode (CB_SCALAR_PTX=yes: device/scalar_ptx.py lowers every kernel before it
	# is assembled).  This suite once built the plain mode only, and a tree whose scalar build stopped at one kernel (a guard of the
	# lowering that refused cublas_matinv.cu) was green while it had no libcublas.so.  The scalar build is a plain make, with no -k, of
	# both libraries, and every device object of the Makefile has to be there.
	mkdir -p "$O/ltscalar" "$O/devscalar"
	(cd "$L/lt" && MAKEOBJDIR="$O/ltscalar" SDKINC="$SDKINC" CUDA_NATIVE_SDK="$W/sdk" \
	    CB_SCALAR_PTX=yes make -j "$JOBS") >"$W/build-lt-scalar.log" 2>&1
	rc=$?
	expect_rc "libcublasLt builds in the scalar mode of the test boot kit" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-lt-scalar.log"
	(cd "$L" && MAKEOBJDIR="$O/devscalar" LT_OBJ="$O/ltscalar" SDKINC="$SDKINC" CUDA_NATIVE_SDK="$W/sdk" \
	    CB_SCALAR_PTX=yes make -j "$JOBS") >"$W/build-dev-scalar.log" 2>&1
	rc=$?
	expect_rc "libcublas builds in the scalar mode of the test boot kit, with no -k" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-dev-scalar.log"
	missing=
	_device_objs=$(cd "$L" && make -V OBJS CUDA_NATIVE_SDK="$W/sdk" CB_SCALAR_PTX=yes SDKINC="$SDKINC")
	for _o in $_device_objs; do
		[ -f "$O/devscalar/$_o" ] || missing="$missing $_o"
	done
	[ -n "$_device_objs" ] && [ -z "$missing" ] && [ -f "$O/devscalar/libcublas.so.13" ]
	expect_rc "every device object of the Makefile is in the scalar build, and the library is made (missing:$missing)" "$?" 0
	if [ "$dev_rc" -eq 0 ]; then
		DEVLIB=$O/dev/libcublas.so.13
		readelf -d "$DEVLIB" 2>/dev/null | grep -q 'NEEDED.*libcudart.so.13'
		expect_rc "the device library needs the runtime" "$?" 0
		readelf -d "$DEVLIB" 2>/dev/null | grep -Eqi 'linux|nvidia'
		[ $? -ne 0 ]
		expect_rc "the device library has no Linux or NVIDIA binary dependency" "$?" 0
		# On the fake provider a launch is accepted and runs nothing: the
		# checker must see an output that was never computed, as a failure of
		# the result, not of the status and not a crash.
		for entry in cublasSgemm_v2 cublasGemmEx cublasGemmBatchedEx \
		    cublasGemmStridedBatchedEx; do
			output=$W/dev-$entry.out
			LD_LIBRARY_PATH=$O/dev:$O/lt:$W/sdk/lib64 CUDA_NATIVE_BACKEND=fake \
			    "$CONF" --lib "$DEVLIB" --memory device --entry "$entry" \
			    >"$output" 2>&1
			expect_rc "$entry detects a device that computes nothing" "$?" 1
			grep -q 'got ' "$output" && ! grep -q 'NOT_SUPPORTED' "$output"
			expect_rc "$entry launch was accepted and returned a wrong result" "$?" 0
		done

		cc $CFLAGS "$T/pointer_device_test.c" "$DEVLIB" "$LIBLT" \
		    "$W/sdk/lib64/libcudart.so.13" -o "$W/bin/pointer_device_test" \
		    >"$W/build-pointer-device.log" 2>&1
		rc=$?
		expect_rc "the device pointer mode regression links" "$rc" 0
		if [ "$rc" -eq 0 ]; then
			LD_LIBRARY_PATH=$O/dev:$O/lt:$W/sdk/lib64 CUDA_NATIVE_BACKEND=fake \
			    CUDA_NATIVE_STUB_TRACE=$W/pointer-device.trace \
			    "$W/bin/pointer_device_test" fake >"$W/pointer-device.log" 2>&1
			expect_rc "device pointer mode submits work using device scalar addresses" "$?" 0
			awk '/"event":"launch"/ { count++; if (/"status":0/) successful++ }
			    END { exit !(count == 1 && successful == 1) }' "$W/pointer-device.trace"
			expect_rc "valid device scalars launch once and invalid scalars never launch" "$?" 0
		else
			sed -n '1,25p' "$W/build-pointer-device.log"
		fi
	fi
else
	printf 'skip the device backend: no clang in %s/bin\n' "$LLVM"
fi

# ---- the manual -------------------------------------------------------------
for _man in "$L/conf/cublas-conf.1" "$L/man/libcublas.3"; do
	mandoc -T lint -W warning "$_man" >"$W/mandoc.out" 2>&1
	rc=$?
	[ "$rc" -eq 0 ] && [ ! -s "$W/mandoc.out" ]
	expect_rc "$(basename "$_man") passes mandoc -T lint" "$?" 0
done

jobs_flush
printf '\n%d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
