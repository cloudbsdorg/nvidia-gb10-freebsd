#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Native CUDA C1.7 (Track #2432): the conformance checker cublas-conf and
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
trap 'rm -rf "$W"' EXIT INT TERM
unset CUDA_NATIVE_BACKEND CUBLAS_NATIVE_BACKEND FAKE_MUTANT

PASS=0
FAIL=0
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
CFLAGS="-std=gnu11 -Wall -Wextra -Werror -I$L/include -I$SDKINC"
O=$W/obj
mkdir -p "$O/conf"
(cd "$L/conf" && MAKEOBJDIR="$O/conf" SDKINC="$SDKINC" make) >"$W/build-conf.log" 2>&1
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
assert sys.argv[2] in bad, (sys.argv[2], bad)
PY
	expect_rc "fault $1 fails $2" "$?" 0
}
mutant 1 cublasSgemm_v2 "beta ignored"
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
mutant 12 cublasSgemm_v2 "alpha ignored"
mutant 13 cublasGemmBatchedEx "output rounded to half twice"
mutant 14 cublasSgemm_v2 "leading dimensions not checked"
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

# ---- usage errors ----------------------------------------------------------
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
(cd "$L/lt" && MAKEOBJDIR="$O/lt" SDKINC="$SDKINC" make) >"$W/build-lt.log" 2>&1
rc=$?
expect_rc "libcublasLt builds with BSD make and -Werror" "$rc" 0
[ "$rc" -eq 0 ] && (cd "$L" && MAKEOBJDIR="$O/blas" LT_OBJ="$O/lt" SDKINC="$SDKINC" make) \
    >"$W/build-blas.log" 2>&1
rc=$?
expect_rc "libcublas builds with BSD make and -Werror" "$rc" 0
[ "$rc" -eq 0 ] || { sed -n '1,40p' "$W/build-lt.log" "$W/build-blas.log"; exit 98; }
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
grep -ho 'cublas[A-Za-z0-9_]*(' "$L/include/cublas_v2.h" "$L/include/cublasLt.h" |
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
# A GEMM that cannot run answers NOT_SUPPORTED, never a wrong result.
"$CONF" --lib "$LIB" --entry cublasSgemm_v2 >"$W/sgemm-early.out" 2>&1
expect_rc "cublasSgemm_v2 is not yet implemented and cublas-conf says so" "$?" 1
grep -q 'NOT_SUPPORTED (15)' "$W/sgemm-early.out"
expect_rc "the failure is the status NOT_SUPPORTED (15)" "$?" 0
for _e in cublasLtCreate cublasLtDestroy cublasLtMatmulDescCreate \
    cublasLtMatmulDescDestroy cublasLtMatmulDescSetAttribute \
    cublasLtMatrixLayoutCreate cublasLtMatrixLayoutDestroy \
    cublasLtMatrixLayoutSetAttribute cublasLtMatmulPreferenceCreate \
    cublasLtMatmulPreferenceDestroy cublasStrsmBatched \
    cublasLtMatmulAlgoGetHeuristic cublasLtMatmul; do
	"$CONF" --lib "$LIB" --entry "$_e" >"$W/lib-$_e.out" 2>&1
	expect_rc "cublas-conf passes $_e on the libraries" "$?" 0
done

# ---- the manual -------------------------------------------------------------
for _man in "$L/conf/cublas-conf.1" "$L/man/libcublas.3"; do
	mandoc -T lint -W warning "$_man" >"$W/mandoc.out" 2>&1
	rc=$?
	[ "$rc" -eq 0 ] && [ ! -s "$W/mandoc.out" ]
	expect_rc "$(basename "$_man") passes mandoc -T lint" "$?" 0
done

printf '\n%d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
