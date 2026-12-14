#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libdevice_test.sh - the libdevice of the cuda-native SDK (Track #2433, S4b),
# on a FRESH COPY of the STAGED content (checkout-index; stage new files
# before running it).
#
# Steps: the sources are in place; libdevice.cu builds for the device
# (sm_50, the architecture mksdk.sh uses) as bitcode with no diagnostics; the
# set of __nv_ functions it defines is exactly the set clang's
# __clang_cuda_libdevice_declares.h declares minus tests/data/libdevice/
# pending.names (the list shrinks to empty as the domains land); the same
# sources build as host C++ with cuda_native_host_math.h and the ULP suite
# runs per domain, each row at or under its documented bound; the checker
# itself is proven to fail a function above its bound; the refusals of the
# suite's command line; atomicAdd lowers to device scope (atom.gpu).  The host
# steps need a 113-bit long double (IEEE quad): tests/libdevice_host_probe.sh
# says whether the host has one, and where it has not they are skipped.
#
# Exit status: the number of failures (at most 120), 99 when the setup failed.
# Env: TMPDIR (scratch; default /tmp), CUDA_NATIVE_CLANG (a clang++ with the
# NVPTX target; default the SDK order of tools/cuda-native-clang.sh).
# LIBDEVICE_NESTED and LIBDEVICE_PROBE_CXX are the suite's own test hook (the
# not-quad run it makes of itself); a normal run always probes the compiler it
# builds with.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=${CUDA_NATIVE_TEST_REPO:-$(CDPATH= cd -- "$HERE/.." && pwd)}
W=$(mktemp -d "${TMPDIR:-/tmp}/libdevice-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
SKIP=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
skip_n() {
	SKIP=$((SKIP + $1))
	printf 'skip %s (%d steps)\n' "$2" "$1"
}
finish() {
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	[ "$FAIL" -le 120 ] || FAIL=120
	exit "$FAIL"
}

# ---- fresh copy ----------------------------------------------------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
expect_rc "fresh copy of the staged tree" $? 0
LD=$SRC/lib/cuda-native/libdevice
T=$SRC/tests/cuda-native
[ -f "$LD/libdevice.cu" ] && [ -f "$LD/prim.h" ] && [ -f "$LD/cuda_native_host_math.h" ] &&
    [ -f "$T/libdevice_ulp_test.cu" ] && [ -f "$T/libdevice/harness.h" ]
rc=$?
expect_rc "the fresh copy holds libdevice, its host shim and the ULP suite" $rc 0
[ $rc -eq 0 ] || { echo "The test runs on the staged tree: stage the files first." >&2; exit 99; }

# ---- the compiler ----------------------------------------------------------
CXX=${CUDA_NATIVE_CLANG:-}
if [ -z "$CXX" ]; then
	for c in /usr/bin/clang++ /usr/local/llvm21/bin/clang++ /usr/local/llvm22/bin/clang++ /usr/local/llvm23/bin/clang++; do
		if [ -x "$c" ] && "$c" --print-targets 2>/dev/null | grep -q '^ *nvptx64 '; then CXX=$c; break; fi
	done
fi
[ -x "$CXX" ]
expect_rc "a clang++ with the NVPTX target is found ($CXX)" $? 0
[ -x "$CXX" ] || exit 99
BINDIR=$(dirname "$CXX")
NM=$BINDIR/llvm-nm
[ -x "$NM" ] || NM=llvm-nm
RES=$("$CXX" -print-resource-dir)
DECL=$RES/include/__clang_cuda_libdevice_declares.h

# ---- the device build ------------------------------------------------------
"$CXX" -x cuda --cuda-device-only -nocudainc -nocudalib --cuda-gpu-arch=sm_50 \
    -emit-llvm -c -O3 -Wall -Werror -Wno-unknown-cuda-version -I"$LD" \
    -o "$W/libdevice.bc" "$LD/libdevice.cu" >"$W/device.log" 2>&1
expect_rc "libdevice.cu builds for sm_50 as bitcode with -Wall -Werror" $? 0
[ -f "$W/libdevice.bc" ] || sed -n 1,30p "$W/device.log"

# The definitions agree with clang's declarations (no conflicting types).
printf '#include "libdevice.cu"\n' >"$W/decl-check.cu"
"$CXX" -x cuda --cuda-device-only -nocudainc -nocudalib --cuda-gpu-arch=sm_50 \
    -emit-llvm -c -O1 -Wno-unknown-cuda-version "-D__device__=__attribute__((device))" \
    -D__CUDA__ -I"$LD" -include "$DECL" -o "$W/decl-check.bc" "$W/decl-check.cu" >"$W/decl.log" 2>&1
expect_rc "libdevice.cu compiles together with clang's declarations of the __nv_ functions" $? 0
sed -n 1,12p "$W/decl.log"

# The names it defines against the names clang declares.
grep -o '__nv_[A-Za-z0-9_]*' "$DECL" | sort -u >"$W/declared.txt"
"$NM" --defined-only "$W/libdevice.bc" 2>/dev/null | awk '$2 ~ /^[TtDd]$/ && $3 ~ /^__nv_/ { print $3 }' | sort -u >"$W/defined.txt"
[ -s "$W/declared.txt" ] && [ -s "$W/defined.txt" ]
rc=$?
n_decl=$(wc -l <"$W/declared.txt" | tr -d ' ')
n_def=$(wc -l <"$W/defined.txt" | tr -d ' ')
expect_rc "the declared and the defined __nv_ lists are not empty ($n_decl declared, $n_def defined)" $rc 0
sort -u "$SRC/tests/data/libdevice/pending.names" >"$W/pending.txt"
comm -23 "$W/declared.txt" "$W/defined.txt" >"$W/missing.txt"
n_missing=$(wc -l <"$W/missing.txt" | tr -d ' ')
n_declared=$(wc -l <"$W/declared.txt" | tr -d ' ')
cmp -s "$W/missing.txt" "$W/pending.txt"
rc=$?
expect_rc "the undefined __nv_ names are exactly pending.names ($n_missing of $n_declared)" $rc 0
[ $rc -eq 0 ] || diff "$W/missing.txt" "$W/pending.txt" | sed -n 1,10p
comm -13 "$W/declared.txt" "$W/defined.txt" >"$W/extra.txt"
[ ! -s "$W/extra.txt" ]
expect_rc "libdevice defines no __nv_ name clang does not declare" $? 0

# ---- atomicAdd has device scope ---------------------------------------------
# CUDA defines atomicAdd at device scope; clang's __iAtomicAdd lowers to a
# system-scope atomic, and the SDK header must not.  The kernels are compiled to PTX for sm_70 and sm_120 and the scope of
# every atom is read from the text.
for arch in sm_70 sm_120; do
	"$CXX" -x cuda --cuda-device-only -nocudainc -nocudalib --cuda-gpu-arch=$arch -S -O2 \
	    -Wno-unknown-cuda-version "-D__device__=__attribute__((device))" "-D__global__=__attribute__((global))" \
	    -D__CUDACC__ -I"$SRC/lib/cuda-native/sdk/include" -o "$W/atomic-$arch.ptx" "$T/atomic_add_scope.cu" >"$W/atomic-$arch.log" 2>&1
	expect_rc "atomicAdd kernels compile to PTX for $arch" $? 0
	n_atoms=$(grep -c 'atom\.' "$W/atomic-$arch.ptx")
	n_gpu=$(grep -c 'atom\.[a-z.]*gpu\.[a-z.]*add\.' "$W/atomic-$arch.ptx")
	[ "$n_atoms" -eq 3 ] && [ "$n_gpu" -eq 3 ]
	expect_rc "atomicAdd on $arch is three device-scope atoms (atom.gpu), not system scope ($n_gpu of $n_atoms)" $? 0
done

# ---- the generated constants ------------------------------------------------
# fp64/tables.inc is the output of mkconsts.py, byte for byte: the file cannot
# drift from its generator, and a drifted copy is detected.
python3 -I "$SRC/tests/data/libdevice/mkconsts.py" >"$W/tables.generated" 2>"$W/tables.err"
expect_rc "mkconsts.py runs" $? 0
[ -s "$W/tables.generated" ]
expect_rc "mkconsts.py prints a table" $? 0
cmp -s "$W/tables.generated" "$LD/fp64/tables.inc"
expect_rc "fp64/tables.inc is exactly the output of mkconsts.py" $? 0
sed 's/0x1\.921fb54442d18p+1/0x1.921fb54442d19p+1/' "$LD/fp64/tables.inc" >"$W/tables.drift"
cmp -s "$W/tables.drift" "$LD/fp64/tables.inc"
expect_rc "the drifted copy used as the negative case does differ from the table" $? 1
cmp -s "$W/tables.generated" "$W/tables.drift"
expect_rc "a table that drifts from the generator is detected" $? 1

# ---- the host suite --------------------------------------------------------
# The ULP reference products are exact only with a 113-bit long double (IEEE
# quad), and harness_round.h refuses to build without one.  A host whose long
# double is not quad (amd64: the 64-bit mantissa of the x87 type) skips every
# host-suite step with one printed reason and counts them as skipped; the
# device-side steps still run.  A probe that cannot compile is an error, not a
# skip.  The probe asks the compiler the host suite is built with; only the
# nested run below (LIBDEVICE_NESTED) may point it elsewhere, to drive the
# not-quad branch on a quad host.
PROBE=$SRC/tests/libdevice_host_probe.sh
PROBE_OK=0
PROBE_NOT_QUAD=10
PROBE_CXX=$CXX
[ -z "${LIBDEVICE_NESTED:-}" ] || PROBE_CXX=${LIBDEVICE_PROBE_CXX:-$CXX}
mkdir "$W/probe"
sh "$PROBE" "$PROBE_CXX" "$W/probe" >"$W/probe.log" 2>&1
probe_rc=$?
case $probe_rc in
$PROBE_OK) HOST_QUAD=yes ;;
$PROBE_NOT_QUAD) HOST_QUAD=no ;;
*) HOST_QUAD=error ;;
esac
[ "$HOST_QUAD" != error ]
expect_rc "the host long-double probe compiles and answers (status $probe_rc)" $? 0
[ "$HOST_QUAD" != error ] || sed -n 1,10p "$W/probe.log"
# The host steps: the build and --list, one step per domain of the program
# (counted from its table), and the fixed steps of the checker's own tests.
# Every one goes through host_expect, and a quad host proves the count.
HOST_FIXED_STEPS=19
HOST_DOMAINS=$(grep '^	{"[a-z0-9-]*", run_' "$T/libdevice_ulp_test.cu" | grep -vc '"selftest"')
HOST_STEPS=$((HOST_FIXED_STEPS + HOST_DOMAINS))
HOST_RAN=0
host_expect() {
	HOST_RAN=$((HOST_RAN + 1))
	expect_rc "$@"
}
if [ "$HOST_QUAD" = no ]; then
	skip_n $HOST_STEPS "$(sed -n 1p "$W/probe.log")"
fi
if [ "$HOST_QUAD" = yes ]; then
	HFLAGS="-x c++ -std=c++17 -O2 -ffp-contract=off -frounding-math -fno-math-errno -DCN_LIBDEVICE_HOST -I$LD -I$T -Wall -Werror"
	"$CXX" $HFLAGS -o "$W/ldt" "$T/libdevice_ulp_test.cu" >"$W/host.log" 2>&1
	host_expect "the libdevice parts and the ULP suite build as host C++ with -Wall -Werror" $? 0
	[ -x "$W/ldt" ] || { sed -n 1,30p "$W/host.log"; finish; }
	"$W/ldt" --list >"$W/domains.txt"
	host_expect "--list prints the domains" $? 0
	for d in $(cat "$W/domains.txt"); do
		"$W/ldt" --domain "$d" >"$W/dom-$d.log" 2>&1
		rc=$?
		n_ok=$(grep -c '^ok' "$W/dom-$d.log")
		host_expect "domain $d: every row at or under its bound ($n_ok rows)" $rc 0
		grep '^FAIL' "$W/dom-$d.log" | sed -n 1,8p
	done
fi

# The completeness check is falsifiable too: a pending list that is wrong
# must fail the comparison it feeds.
printf '__nv_not_a_function\n' >"$W/pending-wrong.txt"
cmp -s "$W/missing.txt" "$W/pending-wrong.txt"
expect_rc "a pending list that differs from the undefined names fails the comparison" $? 1

# ---- the checker is falsifiable ---------------------------------------------
if [ "$HOST_QUAD" = yes ]; then
	"$CXX" $HFLAGS -DLIBDEVICE_SELFTEST_BROKEN -o "$W/ldt-broken" "$T/libdevice_ulp_test.cu" >"$W/broken.log" 2>&1
	host_expect "the broken-function variant builds" $? 0
	"$W/ldt-broken" --domain selftest >"$W/broken-run.log" 2>&1
	host_expect "a function above its bound is a failed row (exit 1)" $? 1
	for row in __selftest_one_ulp_over __selftest_run2_asym __selftest_round_wrong __selftest_d2f_wrong __selftest_run3_wrong; do
		grep -q "^FAIL $row" "$W/broken-run.log"
		host_expect "the failed row $row names the function" $? 0
	done
	grep -q 'worst at x=.* y=.* z=' "$W/broken-run.log"
	host_expect "a failed row prints the arguments of its worst error (three arguments)" $? 0
	for row in __selftest_run2_ok __selftest_round_ok __selftest_seeds_differ; do
		grep -q "^ok   $row" "$W/broken-run.log"
		host_expect "the row $row of a correct function is ok" $? 0
	done
	grep -q '^ok   __selftest_exact' "$W/broken-run.log"
	host_expect "a function inside its bound in the same run is an ok row" $? 0
	"$W/ldt" --domain nonesuch >"$W/neg1.log" 2>&1
	host_expect "an unknown domain is a usage error (exit 2)" $? 2
	"$W/ldt" --bogus >"$W/neg2.log" 2>&1
	host_expect "an unknown argument is a usage error (exit 2)" $? 2
	"$W/ldt" --domain >"$W/neg3.log" 2>&1
	host_expect "--domain without a name is a usage error (exit 2)" $? 2
	"$W/ldt" --help >"$W/help.log" 2>&1
	host_expect "--help exits 0" $? 0
	grep -q -- '--domain' "$W/help.log"
	host_expect "--help names --domain" $? 0
fi

# ---- the libdevice-ulp row of the test boot ---------------------------------
sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/no-such-sdk" >"$W/row-nosdk.log" 2>&1
expect_rc "the row script exits 0 even when the SDK is missing" $? 0
grep -q '^libdevice-ulp failed no nvcc at ' "$W/row-nosdk.log"
expect_rc "a missing SDK is a failed row with its reason, not a skipped success" $? 0
sh "$SRC/tests/libdevice_ulp_row.sh" --bogus >"$W/row-bogus.log" 2>&1
expect_rc "the row script refuses an unknown argument (exit 2)" $? 2
sh "$SRC/tests/libdevice_ulp_row.sh" --sdk >"$W/row-noarg.log" 2>&1
expect_rc "the row script refuses --sdk without a directory (exit 2)" $? 2
sh "$SRC/tests/libdevice_ulp_row.sh" --help >"$W/row-help.log" 2>&1
expect_rc "the row script's --help exits 0" $? 0
# A fake SDK: its nvcc installs FAKE_PROGRAM as the program named by -o (or fails
# the build with FAKE_BUILD_FAIL); the program prints the rows in FAKE_ROWS, then
# its own "N rows, M failed" line (counted from the rows, or FAKE_SUMMARY as given),
# and exits with FAKE_STATUS.
mkdir "$W/fake-sdk" "$W/fake-sdk/bin"
cat >"$W/fake-program.sh" <<'FAKE'
#!/bin/sh
[ -z "$FAKE_ROWS" ] || printf '%s\n' "$FAKE_ROWS"
if [ -z "${FAKE_SUMMARY+x}" ]; then
	printf '%s\n' "$FAKE_ROWS" | awk '/^(ok|FAIL) /{n++} /^FAIL /{f++} END{printf "%d rows, %d failed\n", n, f}'
elif [ -n "$FAKE_SUMMARY" ]; then
	printf '%s\n' "$FAKE_SUMMARY"
fi
exit ${FAKE_STATUS:-0}
FAKE
FAKE_PROGRAM=$W/fake-program.sh
export FAKE_PROGRAM
cat >"$W/fake-sdk/bin/nvcc" <<'FAKE'
#!/bin/sh
out=
while [ $# -gt 0 ]; do
	[ "$1" = -o ] && out=$2
	[ "${1#-arch=}" != "$1" ] && echo "$1" >"$FAKE_PROGRAM.arch"
	shift
done
if [ -n "${FAKE_BUILD_FAIL:-}" ]; then
	echo "first line of the build log"
	echo "error: the useful line, second"
	exit 1
fi
cp "$FAKE_PROGRAM" "$out"
chmod 755 "$out"
FAKE
chmod 755 "$W/fake-sdk/bin/nvcc"
FAKE_BUILD_FAIL=1 sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" >"$W/row-build.log" 2>&1
expect_rc "a failing build leaves the row script exiting 0" $? 0
grep -q '^libdevice-ulp failed the build failed' "$W/row-build.log"
expect_rc "a failing build is a failed row naming the build" $? 0
grep -q 'error: the useful line, second' "$W/row-build.log"
expect_rc "a failing build shows the tail of its log, not only the first line" $? 0
FAKE_ROWS='ok   __nv_a                max_ulp=0.5000    bound=1
ok   __nv_b                max_ulp=1.2500    bound=2' sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" >"$W/row-ok.log" 2>&1
expect_rc "a passing device run exits 0" $? 0
head -n 1 "$W/row-ok.log" | grep -qx 'libdevice-ulp ok 2 rows, max 1.2500 ulp'
expect_rc "a passing run prints the documented row: rows and the largest max_ulp" $? 0
FAKE_STATUS=2 FAKE_ROWS='FAIL __nv_sentinel         max_ulp=9.0000    bound=2' sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" >"$W/row-fail.log" 2>&1
expect_rc "a run with rows above their bound exits 0" $? 0
head -n 1 "$W/row-fail.log" | grep -q '^libdevice-ulp failed 2 function rows above their bound'
expect_rc "a run above its bounds is a failed row" $? 0
grep -q '^FAIL __nv_sentinel' "$W/row-fail.log"
expect_rc "the failed row is followed by the per-function rows" $? 0
FAKE_STATUS=101 FAKE_ROWS='libdevice_ulp_device: cudaMalloc(&x): CUDA error 100' sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" >"$W/row-runtime.log" 2>&1
head -n 1 "$W/row-runtime.log" | grep -q '^libdevice-ulp failed the device run hit a CUDA runtime error'
expect_rc "a runtime error (status 101) is its own failed row, not failed function rows" $? 0
FAKE_ROWS='' sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" >"$W/row-empty.log" 2>&1
head -n 1 "$W/row-empty.log" | grep -q '^libdevice-ulp failed the device program ran and printed no rows'
expect_rc "a run that exits 0 and prints no rows is a failed row, not a pass" $? 0
FAKE_ROWS='FAIL __nv_sentinel         max_ulp=9.0000    bound=2' sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" >"$W/row-fail0.log" 2>&1
head -n 1 "$W/row-fail0.log" | grep -q '^libdevice-ulp failed 1 function rows above their bound although the program exited 0'
expect_rc "a FAIL row with exit status 0 is a failed row" $? 0
FAKE_SUMMARY='9 rows, 0 failed' FAKE_ROWS='ok   __nv_a                max_ulp=0.5000    bound=1' sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" >"$W/row-count.log" 2>&1
head -n 1 "$W/row-count.log" | grep -q '^libdevice-ulp failed the program.s own count'
expect_rc "a summary that disagrees with the rows is a failed row" $? 0
FAKE_SUMMARY='' FAKE_ROWS='ok   __nv_a                max_ulp=0.5000    bound=1' sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" >"$W/row-nosum.log" 2>&1
head -n 1 "$W/row-nosum.log" | grep -q '^libdevice-ulp failed the program.s own count'
expect_rc "a missing summary line is a failed row" $? 0
FAKE_STATUS=101 FAKE_ROWS='libdevice_ulp_device: cudaGetLastError(): CUDA error 209' sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" --arch sm_86 >"$W/row-209.log" 2>&1
head -n 1 "$W/row-209.log" | grep -q 'no kernel image for this GPU: the program was built for sm_86; pass --arch'
expect_rc "CUDA error 209 names the architecture and the --arch remedy" $? 0
grep -qx -- '-arch=sm_86' "$FAKE_PROGRAM.arch"
expect_rc "--arch reaches the nvcc command line" $? 0
for bad_arch in banana sm_ sm_1oops sm_120x sm_12.0 120; do
	sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" --arch "$bad_arch" >"$W/row-arch.log" 2>&1
	expect_rc "the architecture $bad_arch is not smNN and is refused (exit 2)" $? 2
done
sh "$SRC/tests/libdevice_ulp_row.sh" --sdk --help >"$W/row-optval.log" 2>&1
expect_rc "an option value that is another option is refused (exit 2)" $? 2
sh "$SRC/tests/libdevice_ulp_row.sh" --sdk "$W/fake-sdk" --work "$W/no-such-work" >"$W/row-work.log" 2>&1
expect_rc "a work directory that does not exist is refused (exit 2)" $? 2
grep -q 'work directory does not exist' "$W/row-work.log"
expect_rc "the refusal names the missing work directory" $? 0

# ---- the host long-double probe ---------------------------------------------
# A quad host proves the skip count: the steps it ran are the steps a not-quad
# host skips.
if [ "$HOST_QUAD" = yes ]; then
	[ "$HOST_RAN" -eq "$HOST_STEPS" ]
	expect_rc "the host steps run ($HOST_RAN) are the steps a not-quad host skips ($HOST_STEPS)" $? 0
fi
# Driven with fake compilers (a fake "compiles" by installing a program that
# prints the five traits of its long double, then exits FAKE_STATUS), so the
# not-quad branch runs on this quad host.
mkdir "$W/pq"
cat >"$W/fake-cxx" <<'FAKE'
#!/bin/sh
out=
while [ $# -gt 0 ]; do
	[ "$1" = -o ] && out=$2
	shift
done
[ -z "${FAKE_CXX_FAIL:-}" ] || { echo "fake-cxx: error: cannot compile the probe"; exit 1; }
cat >"$out" <<'PROG'
#!/bin/sh
printf '%s %s %s %s %s\n' "${FAKE_RADIX:-2}" "$FAKE_DIGITS" "${FAKE_MIN_EXP:--16381}" "${FAKE_MAX_EXP:-16384}" "${FAKE_IEC:-1}"
exit ${FAKE_STATUS:-0}
PROG
chmod 755 "$out"
FAKE
chmod 755 "$W/fake-cxx"
probe_fake() {
	env "$@" sh "$PROBE" "$W/fake-cxx" "$W/pq" >"$W/pq.log" 2>&1
}
not_ok_not_skip() {
	[ "$1" -ne $PROBE_OK ] && [ "$1" -ne $PROBE_NOT_QUAD ]
}
probe_fake FAKE_DIGITS=64
expect_rc "a 64-bit mantissa is the not-quad answer (status $PROBE_NOT_QUAD)" $? $PROBE_NOT_QUAD
grep -qx 'libdevice host suite skipped: long double has a 64-bit mantissa and is not IEEE quad .*; run the suite on a host whose long double is quad' "$W/pq.log"
expect_rc "the not-quad answer is one reason line with the mantissa bits and the way out" $? 0
[ "$(wc -l <"$W/pq.log" | tr -d ' ')" -eq 1 ]
expect_rc "the not-quad answer prints nothing else" $? 0
probe_fake FAKE_DIGITS=112
expect_rc "a 112-bit mantissa is still not quad (the bound is 113)" $? $PROBE_NOT_QUAD
probe_fake FAKE_DIGITS=113 FAKE_RADIX=10
expect_rc "a 113-digit decimal long double is not quad" $? $PROBE_NOT_QUAD
probe_fake FAKE_DIGITS=113 FAKE_MAX_EXP=1024
expect_rc "a 113-bit mantissa with the exponent range of a double is not quad" $? $PROBE_NOT_QUAD
probe_fake FAKE_DIGITS=113 FAKE_IEC=0
expect_rc "a 113-bit mantissa that is not IEC 559 is not quad" $? $PROBE_NOT_QUAD
probe_fake FAKE_DIGITS=113
expect_rc "binary128 runs the host suite (status $PROBE_OK)" $? $PROBE_OK
probe_fake FAKE_CXX_FAIL=1 FAKE_DIGITS=64
pq_rc=$?
not_ok_not_skip $pq_rc
expect_rc "a probe that cannot compile is neither a pass nor a skip (status $pq_rc)" $? 0
grep -q 'libdevice host probe failed' "$W/pq.log"
expect_rc "a probe that cannot compile is reported as an error with its reason" $? 0
grep -q 'cannot compile the probe' "$W/pq.log"
expect_rc "the compiler's own message follows the error line" $? 0
probe_fake FAKE_DIGITS=banana
pq_rc=$?
not_ok_not_skip $pq_rc
expect_rc "a probe that prints no number is an error, not a skip (status $pq_rc)" $? 0
probe_fake FAKE_DIGITS=113 FAKE_STATUS=1
expect_rc "a probe that prints binary128 and exits 1 is an error, not a pass" $? 1
probe_fake FAKE_DIGITS=64 FAKE_STATUS=1
expect_rc "a probe that prints a narrow type and exits 1 is an error, not a skip" $? 1
mkdir "$W/pq-shared"
printf '#error planted\n' >"$W/pq-shared/ldprobe.cc"
chmod 444 "$W/pq-shared/ldprobe.cc"
FAKE_DIGITS=113 sh "$PROBE" "$W/fake-cxx" "$W/pq-shared" >"$W/pq.log" 2>&1
expect_rc "a planted read-only file of the probe's old fixed name does not matter" $? $PROBE_OK
[ "$(ls "$W/pq-shared" | wc -l | tr -d ' ')" -eq 1 ]
expect_rc "the probe leaves nothing behind in the work directory" $? 0
sh "$PROBE" >"$W/pq-usage.log" 2>&1
expect_rc "the probe without arguments is a usage error (exit 2)" $? 2
# The whole script on a host the probe takes for narrow: one reason line, every
# host-suite step skipped (counted, not passed, not failed), the device-side
# steps still run.  The nested run does not nest again.
if [ -z "${LIBDEVICE_NESTED:-}" ]; then
	CUDA_NATIVE_TEST_REPO=$REPO LIBDEVICE_NESTED=1 FAKE_DIGITS=64 LIBDEVICE_PROBE_CXX=$W/fake-cxx sh "$SRC/tests/libdevice_test.sh" >"$W/nested.log" 2>&1
	expect_rc "the suite on a not-quad host exits 0" $? 0
	grep -c '^skip libdevice host suite skipped: long double has a 64-bit mantissa' "$W/nested.log" | grep -qx 1
	expect_rc "the suite on a not-quad host prints one skip reason line" $? 0
	tail -n 1 "$W/nested.log" | grep -q " 0 failed, $HOST_STEPS skipped\$"
	expect_rc "the suite on a not-quad host counts $HOST_STEPS steps skipped and none failed" $? 0
	grep -q '^ok   a missing SDK is a failed row' "$W/nested.log"
	expect_rc "the device-side steps still ran on a not-quad host" $? 0
	! grep -q 'build as host C++' "$W/nested.log"
	expect_rc "no host-suite step ran or failed on a not-quad host" $? 0
fi

finish
