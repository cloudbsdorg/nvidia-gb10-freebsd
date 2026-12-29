#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_nvcc_test.sh - nvcc of the cuda-native SDK, on
# a FRESH COPY of the STAGED content (checkout-index).  Stage new files before
# running it.
#
# Steps:
# - the files, the man page (lint, and every row of the option table under
#   its kind) and the schema of --version --json;
# - mksdk.sh builds the tree with bin/nvcc and the libcuda stub link;
# - a fixture clang++ that records its arguments: every row of the option
#   table has a case (the option is found in the clang line, or, for accept
#   rows, is absent from it; refuse rows exit 2 with their message), long
#   names are tried as well as short ones, an unknown option exits 2;
# - architectures, phases, the link line, --cudart, -ccbin, the SDK found
#   from the path of nvcc, clang's own status and message on a failed compile;
# - -v parses with the four patterns of CMake's CMakeNVCCParseImplicitInfo,
#   --version matches PyTorch's and CMake's regexes, --version --json
#   validates against nvcc-version-2;
# - the cuda_runtime.h templates compile with the real clang;
# - the CMake ladder on tests/cuda-native/cmake-project: nvcc as
#   CMAKE_CUDA_COMPILER identifies as NVIDIA 13.0, configures, builds with
#   the static and with the shared runtime and runs on the fake provider,
#   and clang++ with CUDAToolkit_ROOT finds the toolkit.
#
# Every check prints "ok", "FAIL" or "skip".  Exit status: the number of
# failures (at most 76), 77 when no clang 21 with NVPTX is found and every
# check that ran passed, 99 when the setup failed.
# Run: sh tests/cuda_native_nvcc_test.sh
# Env: CUDA_NATIVE_CLANG (a clang++ with the NVPTX target), TMPDIR (scratch).

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=${CUDA_NATIVE_TEST_REPO:-$(CDPATH= cd -- "$HERE/.." && pwd)}
W=$(mktemp -d "${TMPDIR:-/tmp}/cuda-native-nvcc-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
SKIP=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
skip_check() { SKIP=$((SKIP + 1)); printf 'skip %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
finish() {
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	[ "$FAIL" -le 76 ] || FAIL=76
	exit "$FAIL"
}

# ---- fresh copy ----------------------------------------------------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
expect_rc "fresh copy of the staged tree" $? 0
CN=$SRC/lib/cuda-native
NV=$CN/nvcc
K=$SRC/tests/cuda-native
[ -d "$NV" ] && [ -f "$NV/nvcc_main.c" ] && [ -f "$CN/man/nvcc.1" ] &&
    [ -f "$CN/schema/nvcc-version-2.schema.json" ] &&
    [ -f "$K/cmake-project/CMakeLists.txt" ]
rc=$?
expect_rc "the fresh copy holds nvcc's sources, man page, schema and the CMake project" $rc 0
if [ $rc -ne 0 ]; then
	echo "Stage the files first (git add lib/cuda-native tests/cuda-native tests/cuda_native_nvcc_test.sh)." >&2
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	exit 99
fi

# ---- source shape (no clang needed) ----------------------------------------
oversize=$(for f in "$NV"/*.c; do
	[ "$(wc -l <"$f")" -le 500 ] || echo "$f"
done; for f in "$NV"/*.h; do
	[ "$(wc -l <"$f")" -le 400 ] || echo "$f"
done)
[ -z "$oversize" ]
expect_rc "nvcc's C files are at most 500 lines and its headers at most 400" $? 0
[ -z "$oversize" ] || echo "$oversize"
mandoc -T lint -W warning "$CN/man/nvcc.1" >"$W/mandoc.out" 2>&1
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/mandoc.out" ]
expect_rc "nvcc.1 is mandoc -T lint -W warning clean" $? 0
[ -s "$W/mandoc.out" ] && sed -n 1,10p "$W/mandoc.out"
python3 -I -c 'import json, sys; json.load(open(sys.argv[1], encoding="utf-8"))' \
    "$CN/schema/nvcc-version-2.schema.json" >/dev/null 2>&1
expect_rc "nvcc-version-2.schema.json is valid JSON" $? 0
grep -Eq '^#+ nvcc' "$SRC/README.md" && grep -q 'nvcc(1)' "$SRC/README.md"
expect_rc "README.md has an nvcc section that names nvcc(1)" $? 0
grep -q 'lib/cuda-native/nvcc' "$SRC/PROVENANCE.md"
expect_rc "PROVENANCE.md has an entry for lib/cuda-native/nvcc" $? 0

# ---- the SDK tree ----------------------------------------------------------
SDK=$W/sdk
# The libraries the tree carries are built first (mklibs.sh) and copied by
# mksdk.sh: the runtime, its static archive and the device runtime archive.
sh "$CN/mklibs.sh" "$W/libs" >"$W/mklibs.log" 2>&1
rc=$?
expect_rc "mklibs.sh builds libcuda, libcudart, libcudart_static.a and libcudadevrt.a" $rc 0
[ $rc -eq 0 ] || { sed -n 1,10p "$W/mklibs.log"; finish; }
CUDA_NATIVE_LIBDIR=$W/libs
export CUDA_NATIVE_LIBDIR
sh "$CN/mksdk.sh" "$SDK" >"$W/mksdk.log" 2>&1
rc=$?
if [ $rc -ne 0 ]; then
	bad "mksdk.sh builds the SDK with bin/nvcc (rc=$rc)"
	sed -n 1,10p "$W/mksdk.log"
	grep -q 'no clang' "$W/mksdk.log" && {
		skip_check "no supported clang (21 or later) with the NVPTX target (pkg install llvm23, or set CUDA_NATIVE_CLANG): nothing else can run"
		printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
		[ "$FAIL" -eq 0 ] && exit 77
		[ "$FAIL" -le 76 ] || FAIL=76
		exit "$FAIL"
	}
	finish
fi
ok "mksdk.sh builds the SDK with bin/nvcc"
[ -x "$SDK/bin/nvcc" ]
expect_rc "the SDK tree has bin/nvcc" $? 0
[ -L "$SDK/lib64/stubs/libcuda.so" ] &&
    [ "$(readlink "$SDK/lib64/stubs/libcuda.so")" = "../libcuda.so.1" ]
expect_rc "lib64/stubs/libcuda.so is a link to ../libcuda.so.1" $? 0
[ -f "$SDK/share/cuda-native/schema/nvcc-version-2.schema.json" ]
expect_rc "the schema is installed beside the tools" $? 0

# The PTX compiler helper that ptxas runs for every device compile of this
# suite answers with the golden answer of the compiler of our Mesa fork.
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

# ---- the fixture: a fake SDK, a recording clang++ and a recording fatbinary
FIX=$W/fix
FAKE=$W/fake
mkdir -p "$FIX" "$FAKE/bin" "$FAKE/include" "$FAKE/lib64/stubs" "$FAKE/nvvm/libdevice" \
    "$FAKE/libexec/cuda-native/offload" "$FAKE/nvvm/libdevice/21" "$FAKE/libexec/cuda-native/clang/21"
# The SDK's view for clang 21 (the fixture clang's major): the --cuda-path
# nvcc gives clang 21, whose nvvm/libdevice is the libdevice of clang 21.
FAKE_VIEW=$FAKE/libexec/cuda-native/clang/21
cp "$SDK/bin/nvcc" "$FAKE/bin/nvcc"
# The SDK's clang configuration, which nvcc names on every clang command.
FAKE_CFG=$FAKE/libexec/cuda-native/offload/clang.cfg
printf '%s\n' '-B<CFGDIR>' >"$FAKE_CFG"
cat >"$FIX/clang++" <<'EOF'
#!/bin/sh
case $1 in
--print-targets) echo '  nvptx64    - NVIDIA PTX 64-bit'; exit 0 ;;
--version) echo 'clang version 21.1.8'; exit 0 ;;
-fdriver-only) exit 0 ;;
esac
printf 'clang++' >>"$FIXLOG"
for a; do printf ' %s' "$a" >>"$FIXLOG"; done
printf ' \n' >>"$FIXLOG"
prev=
for a; do
	[ "$prev" = -o ] && : >"$a"
	prev=$a
done
if [ -n "${FIX_FAIL:-}" ]; then
	echo "$FIX_FAIL" >&2
	exit "${FIX_RC:-1}"
fi
exit 0
EOF
cat >"$FAKE/bin/fatbinary" <<'EOF'
#!/bin/sh
printf 'fatbinary' >>"$FIXLOG"
for a; do printf ' %s' "$a" >>"$FIXLOG"; done
printf ' \n' >>"$FIXLOG"
exit 0
EOF
cat >"$FIX/cuda-native-info" <<'EOF'
#!/bin/sh
printf '%s\n' "$FIX_INFO"
EOF
chmod 755 "$FIX/clang++" "$FAKE/bin/fatbinary" "$FIX/cuda-native-info"
FIXLOG=$W/fix.log
export FIXLOG

# nvc ARGS...: run the fake nvcc with the fixture clang; log in $FIXLOG.
# stdout in $W/out, stderr in $W/err, status in $RC.
# Time: O(run).  Space: O(1).
nvc() {
	: >"$FIXLOG"
	CUDA_NATIVE_CLANG=$FIX/clang++ CUDA_NATIVE_INFO=$FIX/cuda-native-info \
	    "$FAKE/bin/nvcc" "$@" >"$W/out" 2>"$W/err"
	RC=$?
}
# has_line TEXT: a command of the log holds TEXT as whole words.
has_line() { grep -qF -- " $1 " "$FIXLOG"; }
# step_count: the number of commands the log holds that start with WORD.
steps() { grep -c "^$1" "$FIXLOG"; }

# ---- --help and the table --------------------------------------------------
nvc --help
expect_rc "--help exits 0" $RC 0
grep -q '^usage: nvcc' "$W/out" && grep -q '^phase options:' "$W/out" &&
    grep -q '^refuse options:' "$W/out"
expect_rc "--help prints the usage and the options by kind" $? 0
cp "$W/out" "$W/help.txt"
# name alias kind per row, from the help text.
awk '/^[a-z]+ options:$/ { kind = $1; next }
    /^  -/ { n = $1; a = ""; if (n ~ /,$/) { sub(/,$/, "", n); a = $2 }
             sub(/\.\.\.$/, "", n)
             print n, (a == "" ? "-" : a), kind }' "$W/help.txt" >"$W/rows"
rows=$(wc -l <"$W/rows" | tr -d ' ')
[ "$rows" -ge 60 ]
expect_rc "the table lists its rows ($rows)" $? 0

# Each case: NAME|ARGS|EXPECT.  @N@ stands for the option, spelled with its
# name and again with its alias.  EXPECT: words that must be in a clang
# command; !WORDS that must not be in any; =TEXT an exit 2 whose message
# holds TEXT.
cat >"$W/cases" <<'EOF'
-E|@N@ t.cu|-E
-M|@N@ t.cu|-M
-MM|@N@ t.cu|-MM
-c|@N@ t.cu|-c
-ptx|@N@ t.cu|--cuda-device-only -S
-cubin|@N@ t.cu|--cuda-device-only -c
-fatbin|@N@ t.cu|--cuda-device-only -c
-link|@N@ t.cu|-lcudart_static
-D|@N@ FOO=1 -c t.cu|-DFOO=1
-D|-DBAR -c t.cu|-DBAR
-U|@N@ FOO -c t.cu|-UFOO
-I|@N@ /inc -c t.cu|-I/inc
-I|-I/joined -c t.cu|-I/joined
-isystem|@N@ /sysinc -c t.cu|-isystem /sysinc
-include|@N@ pre.h -c t.cu|-include pre.h
-O|-O3 -c t.cu|-O3
-g|@N@ -c t.cu|-g
-o|@N@ out.o -c t.cu|-o out.o
-std|@N@=c++17 -c t.cu|-std=c++17
-l|@N@ m t.cu|-lm
-L|@N@ /libs t.cu|-L/libs
-shared|@N@ t.cu|-shared
-m64|@N@ -c t.cu|-m64
-w|@N@ -c t.cu|-w
-MD|@N@ -c t.cu|-MD
-MMD|@N@ -c t.cu|-MMD
-MT|@N@ t.o -MD -c t.cu|-MT t.o
-MF|@N@ t.d -MD -c t.cu|-MF t.d
-W|-Wall -c t.cu|-Wall
-f|-fPIC -c t.cu|-fPIC
-arch|@N@=sm_121 -c t.cu|--cuda-gpu-arch=sm_121
-gencode|@N@ arch=compute_120,code=sm_120 -c t.cu|--cuda-gpu-arch=sm_120
-gencode|@N@=arch=compute_120,code=[compute_120,sm_121] -c t.cu|--cuda-include-ptx=sm_120
-code|-arch=compute_120 @N@ sm_121 -c t.cu|--cuda-gpu-arch=sm_121
-x|@N@ cu -c x.cpp|-x cuda
-lineinfo|@N@ -c t.cu|-gline-tables-only
-G|@N@ -c t.cu|-g -O0
--use_fast_math|@N@ -c t.cu|-ffast-math -fcuda-flush-denormals-to-zero
-maxrregcount|@N@ 64 -c t.cu|-Xcuda-ptxas -maxrregcount=64
--cudart|@N@ shared t.cu|-lcudart
-v|@N@ -c t.cu|-c
--version|@N@|!clang
--json|@N@ --version|!clang
-h|@N@|!clang
-Xcompiler|@N@ -fPIC,-Wall -c t.cu|-Xarch_host -fPIC -Xarch_host -Wall
-Xlinker|@N@ -rpath,/x t.cu|-Wl,-rpath,/x
-Xptxas|@N@ -v -c t.cu|-Xcuda-ptxas -v
-Xfatbin|@N@ -compress-all -c t.cu|-Xcuda-fatbinary -compress-all
--expt-relaxed-constexpr|@N@ -c t.cu|!--expt-relaxed-constexpr
--expt-extended-lambda|@N@ -c t.cu|!--expt-extended-lambda
--extended-lambda|@N@ -c t.cu|!--extended-lambda
-Xcudafe|@N@ --diag_suppress=177 -c t.cu|!--diag_suppress=177
--diag-suppress|@N@ 177 -c t.cu|!177
--diag-warn|@N@ 177 -c t.cu|!177
--diag-error|@N@ 177 -c t.cu|!177
--threads|@N@ 7 -c t.cu|!7
-Wno-deprecated-gpu-targets|@N@ -c t.cu|!-Wno-deprecated-gpu-targets
--compress-all|@N@ -c t.cu|!--compress-all
-ccbin|@N@ @CLANG@ -c t.cu|!-ccbin
-forward-unknown-to-host-compiler|@N@ -zzunknown-option -c t.cu|-Xarch_host -zzunknown-option
-rdc=false|@N@ -c t.cu|!-rdc=false
--keep|@N@ -c t.cu|!--keep
--keep-dir|@N@ keepdir -c t.cu|!keepdir
-dc|@N@ t.cu|=separate device compilation is not supported yet; build with -rdc=false
-dlink|@N@ t.cu|=separate device compilation is not supported yet
-dw|@N@ t.cu|=separate device compilation is not supported yet
-dlto|@N@ t.cu|=separate device compilation is not supported yet
-rdc=true|@N@ t.cu|=separate device compilation is not supported yet
-lib|@N@ t.cu|=compile with -c and run ar(1)
--run|@N@ t.cu|=run the program yourself
EOF

# One check for every row, with its short and its long name.
# Time: O(rows x run).  Space: O(1).
set -f
rows_done=0
while read -r name alias kind; do
	grep -q "^$name|" "$W/cases" || {
		bad "row $name has no case in this test"
		continue
	}
	rows_done=$((rows_done + 1))
	grep "^$name|" "$W/cases" >"$W/row.cases"
	for spelling in "$name" "$alias"; do
		[ "$spelling" != - ] || continue
		while IFS='|' read -r cname cargs cexp; do
			case $cargs in
			*@N@*) ;;
			*) [ "$spelling" = "$name" ] || continue ;;
			esac
			args=$(printf '%s' "$cargs" | sed -e "s|@N@|$spelling|" -e "s|@CLANG@|$FIX/clang++|")
			nvc $args
			case $cexp in
			=*)
				want=${cexp#=}
				[ $RC -eq 2 ] && grep -qF -- "$want" "$W/err"
				expect_rc "$kind row $spelling: exit 2 with its reason" $? 0
				;;
			!*)
				want=${cexp#!}
				if [ $RC -eq 0 ] && ! has_line "$want"; then
					ok "$kind row $spelling: accepted, not given to clang"
				else
					bad "$kind row $spelling: accepted, not given to clang (rc=$RC)"
				fi
				;;
			*)
				has_line "$cexp"
				expect_rc "$kind row $spelling: clang gets $cexp" $? 0
				;;
			esac
		done <"$W/row.cases"
	done
done <"$W/rows"
set +f
[ "$rows_done" -gt 0 ] && [ "$rows_done" -eq "$(wc -l <"$W/rows" | tr -d ' ')" ]
expect_rc "every row of the nvcc option table is translated by a case of its own" $? 0

# Each row is documented in nvcc.1, under the heading of its kind.
awk '/^\.Ss [a-z]+ options$/ { kind = $2; next }
    /^\.Ss / { kind = "" }
    /^\.It / && kind != "" {
	line = $0
	while (match(line, /Fl [^ ,]+/)) {
		print kind "|-" substr(line, RSTART + 3, RLENGTH - 3)
		line = substr(line, RSTART + RLENGTH)
	}
    }' "$CN/man/nvcc.1" | sort -u >"$W/man.tokens"
while read -r name alias kind; do
	for spelling in "$name" "$alias"; do
		[ "$spelling" != - ] || continue
		grep -qxF -- "$kind|$spelling" "$W/man.tokens"
		expect_rc "nvcc.1 documents $spelling under $kind options" $? 0
	done
done <"$W/rows"

# ---- usage errors -----------------------------------------------------------
nvc --no-such-option t.cu
[ $RC -eq 2 ] && grep -q 'unknown option --no-such-option' "$W/err" && [ ! -s "$FIXLOG" ]
expect_rc "an unknown option exits 2, names itself and runs nothing" $? 0
nvc -c
[ $RC -eq 2 ] && grep -q 'no input file' "$W/err"
expect_rc "no input file exits 2" $? 0
nvc -D
[ $RC -eq 2 ] && grep -q 'needs a value' "$W/err"
expect_rc "an option that lacks its value exits 2" $? 0
nvc -c -o out.o a.cu b.cu
[ $RC -eq 2 ] && grep -q -- '-o with several' "$W/err"
expect_rc "-o with -c and two inputs exits 2" $? 0
nvc -ccbin /bin/sh -c t.cu
[ $RC -eq 2 ] && grep -q 'not a clang' "$W/err"
expect_rc "-ccbin that is not a clang exits 2" $? 0
nvc -x ptx -c t.cu
[ $RC -eq 2 ] && grep -q 'input type' "$W/err"
expect_rc "-x with a type clang cannot take exits 2" $? 0
CUDA_NATIVE_CLANG=/nonexistent/clang++ "$FAKE/bin/nvcc" -c t.cu >"$W/out" 2>"$W/err"
rc=$?
[ $rc -eq 2 ] && grep -q 'no clang 21' "$W/err" && grep -q 'pkg install llvm23' "$W/err"
expect_rc "no clang: exit 2 with the remedy" $? 0
nvc -c a.cu b.cu
[ "$(grep -c '^clang++ ' "$FIXLOG")" -eq 2 ]
expect_rc "-c with two inputs runs one clang per input" $? 0

# ---- the SDK's clang configuration --------------------------------------------
# nvcc names libexec/cuda-native/offload/clang.cfg on every clang command, the
# compiles and the link, so an offload link finds the SDK's
# clang-linker-wrapper with no flag; with the file gone nvcc says so and runs
# nothing.
# Time: O(run).  Space: O(1).
nvc -o prog a.cu b.cu
n_clang=$(grep -c '^clang++ ' "$FIXLOG")
n_cfg=$(grep -cF -- " --config=$FAKE_CFG " "$FIXLOG")
[ "$RC" -eq 0 ] && [ "$n_clang" -ge 3 ] && [ "$n_cfg" -eq "$n_clang" ]
expect_rc "nvcc names the SDK's clang configuration on each of its $n_clang clang commands" $? 0
mv "$FAKE_CFG" "$FAKE_CFG.away"
nvc -c t.cu
[ "$RC" -eq 1 ] && [ ! -s "$FIXLOG" ] && grep -qF "$FAKE_CFG" "$W/err" && grep -q 'missing' "$W/err"
expect_rc "nvcc refuses a missing clang configuration, names it and runs nothing" $? 0
mv "$FAKE_CFG.away" "$FAKE_CFG"

# ---- architectures ----------------------------------------------------------
nvc -c t.cu
has_line "--cuda-gpu-arch=sm_120"
expect_rc "no -arch: the default architecture is given to clang" $? 0
nvc -c -arch=sm_121 t.cu
has_line "--cuda-gpu-arch=sm_121" && ! has_line "--cuda-gpu-arch=sm_120"
expect_rc "-arch=sm_121 replaces the default" $? 0
nvc -c -gencode arch=compute_120,code=sm_120 -gencode arch=compute_121,code=sm_121 t.cu
has_line "--cuda-gpu-arch=sm_120" && has_line "--cuda-gpu-arch=sm_121"
expect_rc "-gencode is repeatable" $? 0
nvc -c -gencode arch=compute_120a,code=sm_120a t.cu
has_line "--cuda-gpu-arch=sm_120a" && ! has_line "--cuda-gpu-arch=sm_120"
expect_rc "-gencode takes the architecture-specific compute_120a and sm_120a (ggml-cuda and CMake pass them)" $? 0
nvc -c -arch=sm_121a t.cu
has_line "--cuda-gpu-arch=sm_121a"
expect_rc "-arch=sm_121a is the architecture-specific cubin" $? 0
nvc -c -gencode=arch=compute_120a,code=[sm_120a,compute_120a] t.cu
has_line "--cuda-gpu-arch=sm_120a" && has_line "--cuda-include-ptx=sm_120a"
expect_rc "-gencode code=[sm_120a,compute_120a] gives the cubin and the PTX of the specific architecture" $? 0
nvc -c -arch=sm_120b t.cu
[ $RC -eq 2 ] && grep -q "unknown architecture 'sm_120b'" "$W/err"
expect_rc "an architecture suffix other than a and f is refused with the name" $? 0
nvc -v -c -gencode arch=compute_120a,code=sm_120a t.cu
grep -q 'cuda-native device -arch compute_120a -code sm_120a' "$W/out" "$W/err"
expect_rc "-v records the specific architecture the way CMake reads it" $? 0
nvc -c -gencode arch=compute_120,code=compute_120 t.cu
has_line "--cuda-include-ptx=sm_120" && has_line "--cuda-gpu-arch=sm_120"
expect_rc "code=compute_ adds PTX (and the matching code clang needs)" $? 0
nvc -c -gencode arch=compute_120,code=sm_120 t.cu
! grep -q 'include-ptx' "$FIXLOG"
expect_rc "code=sm_ alone adds no PTX" $? 0
nvc -c -gencode=arch=compute_120,code=[sm_120,compute_120] t.cu
has_line "--cuda-gpu-arch=sm_120" && has_line "--cuda-include-ptx=sm_120"
expect_rc "code=[sm_,compute_] gives both" $? 0
nvc -c -arch sm_121 t.cu
has_line "--cuda-gpu-arch=sm_121"
expect_rc "-arch with its value as the next argument" $? 0
nvc -c -arch=bogus t.cu
[ $RC -eq 2 ] && grep -q "architecture 'bogus'" "$W/err"
expect_rc "-arch with a bad name exits 2" $? 0
nvc -c -arch=all t.cu
[ $RC -eq 2 ] && grep -q 'name the architectures' "$W/err"
expect_rc "-arch=all exits 2 and says to name them" $? 0
nvc -ptx -gencode arch=compute_120,code=sm_120 -gencode arch=compute_121,code=sm_121 t.cu
[ $RC -eq 2 ] && grep -q 'one architecture' "$W/err"
expect_rc "-ptx with two architectures exits 2" $? 0
FIX_INFO='{"schema":"cuda-native-info/1","kind":"document","backend":"fake","device_count":2,"devices":[{"ordinal":0,"attributes":{"compute_capability_major":12,"compute_capability_minor":1}},{"ordinal":1,"attributes":{"compute_capability_major":12,"compute_capability_minor":0}}]}'
export FIX_INFO
nvc -c -arch=native t.cu
has_line "--cuda-gpu-arch=sm_121" && has_line "--cuda-gpu-arch=sm_120"
expect_rc "-arch=native names the architecture of each device" $? 0
FIX_INFO='{"schema":"cuda-native-info/1","kind":"document","backend":"fake","device_count":0,"devices":[]}'
nvc -c -arch=native t.cu
[ $RC -eq 2 ] && grep -q 'no CUDA device' "$W/err" && grep -q 'sm_120' "$W/err"
expect_rc "-arch=native with no device exits 2 with the reason" $? 0
FIX_INFO='{"kind":"error"}'
nvc -c -arch=native t.cu
[ $RC -eq 2 ] && grep -q 'no CUDA device' "$W/err"
expect_rc "-arch=native with an error document exits 2" $? 0
CUDA_NATIVE_CLANG=$FIX/clang++ CUDA_NATIVE_INFO=/nonexistent/info "$FAKE/bin/nvcc" -c -arch=native t.cu >"$W/out" 2>"$W/err"
[ $? -eq 2 ] && grep -q 'cannot run' "$W/err"
expect_rc "-arch=native with no cuda-native-info exits 2 with the reason" $? 0
unset FIX_INFO

# ---- phases, link line, --cudart ----------------------------------------------
nvc t.cu
[ "$(grep -c '^clang++ ' "$FIXLOG")" -eq 2 ]
expect_rc "the default build is a compile and a link" $? 0
has_line "-lcudadevrt" && has_line "-lcudart_static" && has_line "-lrt" &&
    has_line "-lpthread" && has_line "-ldl" && has_line "-L$FAKE/lib64"
expect_rc "the host link adds -L<sdk>/lib64 -lcudadevrt -lcudart_static -lrt -lpthread -ldl" $? 0
grep -q -- "-L$FAKE/lib64/stubs" "$FIXLOG"
expect_rc "the link line names the stubs directory" $? 0
nvc --cudart=shared t.cu
has_line "-lcudart" && ! has_line "-lcudart_static" && ! has_line "-lcudadevrt"
expect_rc "--cudart=shared links libcudart and no archive" $? 0
nvc --cudart=none t.cu
! has_line "-lcudart" && ! has_line "-lcudart_static" && ! has_line "-lcudadevrt"
expect_rc "--cudart=none links no CUDA runtime" $? 0
nvc --cudart=sideways t.cu
[ $RC -eq 2 ] && grep -q 'static, shared or none' "$W/err"
expect_rc "--cudart with a bad value exits 2" $? 0
nvc -o prog t.cu
grep -q -- ' -o prog ' "$FIXLOG"
expect_rc "-o names the linked program" $? 0
nvc -c t.cu
! grep -q -- '-lcudart' "$FIXLOG"
expect_rc "-c does not link" $? 0
nvc -E t.cu
[ "$(grep -c '^clang++ ' "$FIXLOG")" -eq 1 ] && has_line "-E" && ! has_line "-c"
expect_rc "-E is one preprocessing command" $? 0
nvc -ptx t.cu
has_line "--cuda-device-only" && has_line "-S" && grep -q -- '-o t.ptx ' "$FIXLOG"
expect_rc "-ptx writes t.ptx by default" $? 0
nvc -cubin -o k.cubin t.cu
grep -q -- '-o k.cubin ' "$FIXLOG"
expect_rc "-cubin honours -o" $? 0
nvc -fatbin -arch=sm_120 t.cu
grep -q '^fatbinary' "$FIXLOG" && grep -q -- '--image3=kind=elf,sm=120,file=' "$FIXLOG"
expect_rc "-fatbin runs fatbinary with the cubin of the architecture" $? 0
nvc -fatbin -gencode arch=compute_120,code=[sm_120,compute_120] t.cu
grep -q -- '--image3=kind=ptx,sm=120,file=' "$FIXLOG" && grep -q -- '--create' "$FIXLOG"
expect_rc "-fatbin with code=compute_ adds the PTX member" $? 0
nvc -c -x cu -DFROM_CU x.cpp
has_line "-D__NVCC__" && has_line "-D__CUDACC_VER_MAJOR__=13" &&
    has_line "-D__CUDACC_VER_MINOR__=0"
expect_rc "a CUDA source gets -D__NVCC__ and __CUDACC_VER_MAJOR__ and MINOR" $? 0
grep -q -- '-D__CUDACC_VER_BUILD__=[0-9]' "$FIXLOG"
expect_rc "a CUDA source gets __CUDACC_VER_BUILD__" $? 0
nvc -c plain.cpp
! grep -q -- '__NVCC__\|__CUDACC_VER' "$FIXLOG"
expect_rc "a plain C++ source gets no __NVCC__ or version macros" $? 0
nvc -c t.cu
has_line "-Wno-unknown-cuda-version" && has_line "--cuda-path=$FAKE_VIEW" && has_line "-x cuda"
expect_rc "clang gets -Wno-unknown-cuda-version, --cuda-path=<the SDK's view for its major> and -x cuda" $? 0
# A clang of a major the SDK has no libdevice for is refused by name, with
# the majors the SDK has, and nothing runs.
cat >"$FIX/clang22++" <<'EOF'
#!/bin/sh
case $1 in
--print-targets) echo '  nvptx64    - NVIDIA PTX 64-bit'; exit 0 ;;
--version) echo 'clang version 22.1.0'; exit 0 ;;
-fdriver-only) exit 0 ;;
esac
printf 'clang22++ %s\n' "$*" >>"$FIXLOG"
exit 0
EOF
chmod 755 "$FIX/clang22++"
: >"$FIXLOG"
CUDA_NATIVE_CLANG=$FIX/clang22++ "$FAKE/bin/nvcc" -c t.cu >"$W/out" 2>"$W/err"
rc=$?
[ $rc -eq 1 ] && [ ! -s "$FIXLOG" ] && grep -qF "$FIX/clang22++ is clang 22" "$W/err" &&
    grep -q 'libdevice only for clang 21' "$W/err"
expect_rc "nvcc refuses a clang 22 by name, with the majors the SDK has, and runs nothing" $? 0
mkdir -p "$W/bin2"
ln -s "$FAKE/bin/nvcc" "$W/bin2/nvcc"
: >"$FIXLOG"
CUDA_NATIVE_CLANG=$FIX/clang++ "$W/bin2/nvcc" -c t.cu >/dev/null 2>&1
has_line "--cuda-path=$FAKE_VIEW"
expect_rc "the SDK is found through a symbolic link to nvcc" $? 0
: >"$FIXLOG"
CUDA_NATIVE_CLANG=$FIX/clang++ PATH="$FAKE/bin:$PATH" nvcc -c t.cu >/dev/null 2>&1
has_line "--cuda-path=$FAKE_VIEW"
expect_rc "the SDK is found when nvcc is run by name from PATH" $? 0
nvc -c -Xcompiler -fPIC -Xcompiler=-Wall t.cu
has_line "-Xarch_host -fPIC" && has_line "-Xarch_host -Wall"
expect_rc "-Xcompiler wraps each item with -Xarch_host, in both spellings" $? 0
nvc -c -Xcompiler "-Wall -Wextra,-fPIC" t.cu
has_line "-Xarch_host -Wall" && has_line "-Xarch_host -Wextra" && has_line "-Xarch_host -fPIC" &&
    ! grep -qF -- '-Xarch_host -Wall -Wextra' "$FIXLOG"
expect_rc "-Xcompiler cuts an item at blanks too: CMake projects pass their host flags as one string" $? 0
nvc .c -Xcompiler --version
has_line "--version" && ! has_line "-Xarch_host --version"
expect_rc "-Xcompiler --version reaches clang as the question, not behind -Xarch_host (ggml-cuda asks the host compiler's version)" $? 0
nvc .c -Xcompiler "-dumpfullversion -dumpversion"
has_line "-dumpfullversion" && has_line "-dumpversion" && ! grep -qF -- '-Xarch_host -dump' "$FIXLOG"
expect_rc "-Xcompiler -dumpfullversion -dumpversion reach clang as questions" $? 0
nvc -c t.cu -MD -MF t.d -MT t.o
has_line "-MD" && has_line "-MF t.d" && has_line "-MT t.o"
expect_rc "-MD -MF -MT reach clang with the compile" $? 0
nvc -c -Xptxas -v,-O2 t.cu
has_line "-Xcuda-ptxas -v" && has_line "-Xcuda-ptxas -O2"
expect_rc "-Xptxas takes a comma list" $? 0

# ---- clang's own status and message ----------------------------------------
FIX_FAIL='bad.cu:3:1: error: expected ;'
FIX_RC=1
export FIX_FAIL FIX_RC
nvc -c bad.cu
[ $RC -eq 1 ] && [ "$(cat "$W/err")" = 'bad.cu:3:1: error: expected ;' ] && [ ! -s "$W/out" ]
expect_rc "a failed compile: clang's status 1 and message, nothing added" $? 0
FIX_FAIL=killed
FIX_RC=7
nvc -c bad.cu
[ $RC -eq 7 ]
expect_rc "a failed compile: clang's status 7 is nvcc's status" $? 0
FIX_RC=3
nvc t.cu
[ $RC -eq 3 ] && [ "$(grep -c '^clang++ ' "$FIXLOG")" -eq 1 ]
expect_rc "a failed compile stops the link: status 3, no link command" $? 0
unset FIX_FAIL FIX_RC

# ---- -v and the CMake patterns -------------------------------------------------
nvc -v t.cu
cp "$W/out" "$W/v.out"
# The four patterns of CMakeNVCCParseImplicitInfo.cmake, as grep and sed.
grep -Eq '^#\$ +PATH= *[^ ]' "$W/v.out"
expect_rc "-v: a PATH= line" $? 0
grep -Eq '^#\$ +INCLUDES= *"?-I' "$W/v.out"
expect_rc "-v: an INCLUDES= line with -I<sdk>/include" $? 0
grep -Eq '^#\$ +SYSTEM_INCLUDES=' "$W/v.out"
expect_rc "-v: a SYSTEM_INCLUDES= line" $? 0
grep -Eq '^#\$ +LIBRARIES= *.*-L' "$W/v.out"
expect_rc "-v: a LIBRARIES= line with -L" $? 0
grep -Eq '^#\$ +TOP=' "$W/v.out" && grep -Eq '^#\$ +NVVMIR_LIBRARY_DIR=.*nvvm/libdevice$' "$W/v.out"
expect_rc "-v: TOP= and NVVMIR_LIBRARY_DIR= lines (CMake's toolkit find)" $? 0
grep -Eq -- '-arch compute_[0-9]+' "$W/v.out"
expect_rc "-v: a '-arch compute_NN' default architecture line" $? 0
# The link line: the last line, not a variable assignment, that holds the
# value of LIBRARIES= (the test the CMake macro makes).
libs=$(sed -n 's/^#\$ *LIBRARIES= *//p' "$W/v.out" | sed -n 1p)
sed -e '/^#\$ *[^= ]*=/d' -e 's/^#\$ //' "$W/v.out" >"$W/v.lines"
link=$(grep -F -- "$libs" "$W/v.lines" | tail -n 1)
[ -n "$libs" ] && [ -n "$link" ] && printf '%s\n' "$link" | grep -q -- '-lcudadevrt' &&
    printf '%s\n' "$link" | grep -q -- '-lcudart_static'
expect_rc "-v: the host link line holds LIBRARIES= and -lcudadevrt -lcudart_static" $? 0
printf '%s\n' "$link" | grep -Eq -- '-lrt .*-lpthread .*-ldl'
expect_rc "-v: the link line names -lrt -lpthread -ldl" $? 0
grep -q '^clang++' "$FIXLOG"
expect_rc "-v still runs clang" $? 0
nvc -v -c -arch=sm_121 t.cu
grep -Eq -- '-arch compute_121' "$W/out"
expect_rc "-v: the -arch line follows the architecture asked for" $? 0
nvc -c t.cu
! grep -q '^#\$' "$W/out"
expect_rc "without -v nothing is printed" $? 0
nvc -v __cmake_determine_cuda
grep -Eq '^#\$ +TOP=' "$W/out"
expect_rc "-v prints its record before it looks at the inputs (CMake's toolkit probe)" $? 0

# ---- --version ---------------------------------------------------------------
nvc --version
vt=$(cat "$W/out")
[ $RC -eq 0 ] && [ "$(wc -l <"$W/out" | tr -d ' ')" -eq 4 ]
expect_rc "--version prints four lines" $? 0
sed -n 1p "$W/out" | grep -q '^BSD Native CUDA compiler [0-9][0-9.]*$'
expect_rc "--version line 1 names BSD Native CUDA compiler" $? 0
sed -n 2p "$W/out" | grep -qx 'Compatible with: nvcc: NVIDIA (R) Cuda compiler driver'
expect_rc "--version holds the phrase CMake finds the CUDA vendor by" $? 0
python3 -I -c '
import re, sys
t = sys.stdin.read()
m = re.search(r"release (\d+[.]\d+)", t)
assert m and m.group(1) == "13.0", t
m = re.search(r"V([0-9]+\.[0-9]+\.[0-9]+)", t)
assert m and m.group(1).startswith("13.0."), t
' <"$W/out"
expect_rc "--version matches PyTorch's release regex and CMake's V regex" $? 0
sed -n 4p "$W/out" | grep -q '^Build cuda-native_'
expect_rc "--version line 4 is the build" $? 0
nvc --help
grep -q "BSD Native CUDA compiler" "$W/out"
expect_rc "--help names the BSD Native CUDA compiler" $? 0
nvc --version --json
cp "$W/out" "$W/version.json"
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$CN/schema/nvcc-version-2.schema.json" "$W/version.json" >"$W/schema.out" 2>&1
expect_rc "--version --json validates against nvcc-version-2" $? 0
python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
assert d["tool"] == "nvcc" and d["cuda_major"] == 13 and d["cuda_minor"] == 0
assert d["system"] == "BSD" and d["product"] == "BSD Native CUDA compiler", d
assert d["cuda_version"].startswith("13.0.") and isinstance(d["version_major"], int)
' "$W/version.json"
expect_rc "--version --json carries the CUDA release and our version as numbers" $? 0
nvc --json
[ $RC -eq 2 ] && grep -q -- '--json' "$W/err"
expect_rc "--json without --version exits 2" $? 0

# ---- mutants: the checks above must notice a broken nvcc -------------------------
# mutant NAME FILE SEDEXPR: build nvcc from the sources with one change, into
# $W/mutants/NAME/bin/nvcc (the same compile as mksdk.sh).
# Time: O(compile).  Space: O(sources).
mutant() {
	md=$W/mutants/$1
	mkdir -p "$md/src" "$md/bin"
	for f in "$NV"/*.c "$NV"/*.h "$NV"/*.def "$CN"/fatbin/cn_clang.c "$CN"/fatbin/cn_clang.h; do
		sed -e 's/@CUDA_NATIVE_VERSION@/0.1.0/g' -e 's/@CUDA_NATIVE_VERSION_MAJOR@/0/g' \
		    -e 's/@CUDA_NATIVE_VERSION_MINOR@/1/g' -e 's/@CUDA_NATIVE_VERSION_PATCH@/0/g' \
		    -e 's/@CUDA_API_MAJOR@/13/g' -e 's/@CUDA_API_MINOR@/0/g' "$f" >"$md/src/${f##*/}"
	done
	sed -i '' "$3" "$md/src/$2"
	cc -std=gnu11 -O2 -fuse-ld=lld -I"$md/src" -o "$md/bin/nvcc" "$md"/src/*.c >"$md/cc.log" 2>&1 ||
	    { bad "mutant $1 does not build"; return 1; }
	cmp -s "$md/src/$2" "$NV/$2" 2>/dev/null && { bad "mutant $1 changed nothing"; return 1; }
	return 0
}
# in_fake NAME ARGS...: run the mutant as the fake SDK's nvcc.
in_mutant() {
	name=$1
	shift
	mkdir -p "$W/mutants/$name/sdk/bin" "$W/mutants/$name/sdk/include" \
	    "$W/mutants/$name/sdk/libexec/cuda-native/offload" \
	    "$W/mutants/$name/sdk/nvvm/libdevice/21" "$W/mutants/$name/sdk/libexec/cuda-native/clang/21"
	cp "$W/mutants/$name/bin/nvcc" "$W/mutants/$name/sdk/bin/nvcc"
	cp "$FAKE_CFG" "$W/mutants/$name/sdk/libexec/cuda-native/offload/clang.cfg"
	: >"$FIXLOG"
	CUDA_NATIVE_CLANG=$FIX/clang++ "$W/mutants/$name/sdk/bin/nvcc" "$@" >"$W/out" 2>"$W/err"
	RC=$?
	[ $RC -eq 0 ] || [ $RC -eq 2 ] || bad "mutant $name ran badly (rc=$RC)"
}
mutant m1 nvcc_options.def '/"-rdc=true"/s/, REFUSE, NONE,/, NONE, NONE,/'
in_mutant m1 -rdc=true t.cu
[ $RC -ne 2 ]
expect_rc "mutant: a refuse row turned into accept is caught by the refuse check" $? 0
mutant m2 nvcc_verbose.c '/record_words("LIBRARIES"/d'
in_mutant m2 -v -c t.cu
! grep -Eq '^#\$ +LIBRARIES=' "$W/out"
expect_rc "mutant: a -v record without LIBRARIES= is caught by the record check" $? 0
mutant m3 nvcc_clang.c 's/strstr(out, CLANG_VERSION_MARK) == NULL/0/;s/nvcc_capture(args, out, sizeof(out)) != 0 ||/0 ||/'
in_mutant m3 -ccbin /bin/sh -c t.cu
[ $RC -ne 2 ]
expect_rc "mutant: -ccbin that takes any program is caught" $? 0
mutant m4 nvcc.h 's/#define NVCC_DEFAULT_ARCH 120/#define NVCC_DEFAULT_ARCH 52/'
in_mutant m4 -c t.cu
! grep -qF -- ' --cuda-gpu-arch=sm_120 ' "$FIXLOG"
expect_rc "mutant: another default architecture is caught" $? 0
mutant m5 nvcc_arch.c 's/arch_of(piece + ak, &n) != ARCH_COMPUTE/0/'
in_mutant m5 -c -gencode arch=sm_120,code=sm_120 t.cu
[ $RC -eq 0 ]
expect_rc "mutant: -gencode that accepts arch=sm_ is caught" $? 0
nvc -c -gencode arch=sm_120,code=sm_120 t.cu
[ $RC -eq 2 ] && grep -q 'arch= takes compute_NN' "$W/err"
expect_rc "-gencode arch=sm_120 exits 2 (arch= takes compute_NN)" $? 0

nvc -c -arch=native -gencode arch=compute_120,code=sm_120 t.cu
[ $RC -eq 0 ] && has_line "--cuda-gpu-arch=sm_120"
expect_rc "-gencode wins over -arch=native, which is then not resolved" $? 0
nvc -M -MM t.cu
[ $RC -eq 2 ] && grep -q 'conflicts' "$W/err"
expect_rc "-M and -MM together exit 2" $? 0
nvc -fatbin -Xfatbin -foo t.cu
grep '^fatbinary' "$FIXLOG" | grep -q -- ' -foo '
expect_rc "-Xfatbin reaches fatbinary in the -fatbin phase" $? 0
nvc -E foo.cuh
[ $RC -eq 2 ] && [ ! -s "$FIXLOG" ] && grep -q 'needs source files' "$W/err"
expect_rc "-E of a file with no source suffix exits 2 and runs nothing" $? 0
nvc -fopenmp t.cu
grep -- '-lcudart_static' "$FIXLOG" | grep -q -- ' -fopenmp '
expect_rc "the link gets the -f options of the command line" $? 0
nvc -dc t.cu
[ "$(grep -o 'not supported' "$W/err" | wc -l | tr -d ' ')" -eq 1 ]
expect_rc "a refusal says 'not supported' once" $? 0

# ---- negative: refusals must not run anything --------------------------------
for refused in -dc -dlink -rdc=true --run -lib; do
	nvc $refused t.cu
	[ $RC -eq 2 ] && [ ! -s "$FIXLOG" ]
	expect_rc "$refused runs nothing" $? 0
done

# ---- the real clang: the Runtime API templates, a failed compile -------------------
RC_CLANG=$("$SDK/bin/cuda-native-clang" 2>/dev/null)
if [ -z "$RC_CLANG" ]; then
	skip_check "no clang 21 with NVPTX: the real compiles and the CMake ladder"
	finish
fi
"$RC_CLANG" -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 --cuda-host-only \
    -fsyntax-only -Wno-unknown-cuda-version "$K/probe_runtime_templates.cu" >"$W/tpl.log" 2>&1
expect_rc "cuda_runtime.h: the typed Runtime API templates compile" $? 0
sed -n 1,10p "$W/tpl.log" | grep -m3 'error'

printf '__global__ void k(int *p) { p[0] = 1 \n' >"$W/bad.cu"
"$SDK/bin/nvcc" -c "$W/bad.cu" -o "$W/bad.o" >"$W/n.out" 2>"$W/n.err"
nrc=$?
"$RC_CLANG" -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 -Wno-unknown-cuda-version \
    -c "$W/bad.cu" -o "$W/bad.o" >"$W/c.out" 2>"$W/c.err"
crc=$?
[ $nrc -eq $crc ] && [ $nrc -ne 0 ] && cmp -s "$W/n.err" "$W/c.err"
expect_rc "a .cu with a syntax error: clang's status and message, unchanged" $? 0

# The probe ggml-cuda runs to learn its host compiler: nvcc .c -Xcompiler --version.
"$SDK/bin/nvcc" .c -Xcompiler --version >"$W/hv.out" 2>"$W/hv.err"
[ $? -eq 0 ] && grep -q 'clang version' "$W/hv.out"
expect_rc "nvcc .c -Xcompiler --version prints the host compiler's version (the ggml-cuda probe, real clang)" $? 0
"$SDK/bin/nvcc" .c -Xcompiler "-dumpfullversion -dumpversion" >"$W/hd.out" 2>"$W/hd.err"
[ $? -eq 0 ] && grep -Eq '^[0-9]+\.[0-9]+' "$W/hd.out"
expect_rc "nvcc .c -Xcompiler -dumpfullversion -dumpversion prints the host compiler's version numbers (real clang)" $? 0

printf 'int main(void) { return 0; }\n' >"$W/ok.cpp"
"$SDK/bin/nvcc" -E "$W/ok.cpp" >"$W/pp.out" 2>"$W/pp.err"
[ $? -eq 0 ] && grep -q 'int main' "$W/pp.out"
expect_rc "nvcc -E preprocesses a C++ file with the real clang" $? 0
printf '#include <cuda_runtime.h>\n__global__ void k(int *p) { p[0] = INT_MAX; }\n' >"$W/k.cu"
"$SDK/bin/nvcc" -ptx -arch=sm_120 "$W/k.cu" -o "$W/k.ptx" >"$W/n.out" 2>"$W/n.err"
[ $? -eq 0 ] && grep -q '\.visible \.entry' "$W/k.ptx"
expect_rc "nvcc -ptx -arch=sm_120 writes PTX with an entry point (real clang)" $? 0
"$SDK/bin/nvcc" -c -arch=sm_120 "$W/k.cu" -o "$W/k.o" >"$W/n.out" 2>"$W/n.err"
[ $? -eq 0 ] && [ -s "$W/k.o" ]
expect_rc "nvcc -c -arch=sm_120 writes an object (real clang)" $? 0
[ $? -eq 0 ] || sed -n 1,6p "$W/n.err"

# ---- the CMake ladder -----------------------------------------------------------
if ! command -v cmake >/dev/null 2>&1; then
	skip_check "no cmake: the CMake ladder"
	finish
fi
PROJ=$K/cmake-project
cmake -S "$PROJ" -B "$W/cmake-nvcc" -DCMAKE_CUDA_COMPILER="$SDK/bin/nvcc" \
    -DCMAKE_CUDA_ARCHITECTURES=120 >"$W/cmake-nvcc.log" 2>&1
crc=$?
# The archives are in the tree, so the whole ladder passes: identification,
# the ABI link, configuring, building and running the project on the fake
# provider.
[ -f "$SDK/lib64/libcudadevrt.a" ] && [ -f "$SDK/lib64/libcudart_static.a" ]
expect_rc "the SDK tree carries libcudadevrt.a and libcudart_static.a" $? 0
grep -q 'The CUDA compiler identification is NVIDIA 13\.0\.' "$W/cmake-nvcc.log"
expect_rc "CMake with CMAKE_CUDA_COMPILER=<sdk>/bin/nvcc: The CUDA compiler identification is NVIDIA 13.0.x" $? 0
expect_rc "CMake with nvcc: configuring passes, the ABI link included" $crc 0
! grep -q 'ld.lld: error\|unable to find library' "$W/cmake-nvcc.log"
expect_rc "CMake with nvcc: the ABI link names no missing library" $? 0
cmake --build "$W/cmake-nvcc" >"$W/cmake-nvcc-build.log" 2>&1
expect_rc "CMake with nvcc: the project builds with -lcudadevrt -lcudart_static -lrt -lpthread -ldl" $? 0
[ -x "$W/cmake-nvcc/cn_cmake_project" ] &&
    CUDA_NATIVE_BACKEND=fake "$W/cmake-nvcc/cn_cmake_project" >"$W/cmake-nvcc-run.out" 2>&1
expect_rc "CMake with nvcc: the project runs the runtime on the fake provider" $? 0
readelf -d "$W/cmake-nvcc/cn_cmake_project" 2>/dev/null | grep NEEDED | grep -qE 'libcuda|libcudart'
expect_rc "CMake with nvcc: the static project needs neither libcuda nor libcudart" $? 1
# A mixed C++ and CUDA link with the shared runtime gets -lcudadevrt -lcudart
# and finds the SDK libraries without a path of its own on the link line.
cmake -S "$PROJ" -B "$W/cmake-shared" -DCMAKE_CUDA_COMPILER="$SDK/bin/nvcc" \
    -DCMAKE_CUDA_ARCHITECTURES=120 -DCMAKE_CUDA_RUNTIME_LIBRARY=Shared \
    >"$W/cmake-shared.log" 2>&1
expect_rc "CMake with nvcc and the shared runtime: configuring passes" $? 0
cmake --build "$W/cmake-shared" >"$W/cmake-shared-build.log" 2>&1
expect_rc "CMake with nvcc and the shared runtime: the mixed C++ and CUDA project builds" $? 0
grep -q -- "-L$SDK/lib64 " "$W/cmake-shared/CMakeFiles/cn_cmake_project.dir/link.txt" &&
    grep -q -- '-lcudadevrt -lcudart$' "$W/cmake-shared/CMakeFiles/cn_cmake_project.dir/link.txt"
expect_rc "CMake with nvcc and the shared runtime: the mixed link line is -L<sdk>/lib64 -lcudadevrt -lcudart" $? 0
# The runtime is found through the loader's path, as a toolkit's lib64 is;
# libcuda.so.1 is found beside the runtime ($ORIGIN) with no path of its own.
[ -x "$W/cmake-shared/cn_cmake_project" ] &&
    LD_LIBRARY_PATH="$SDK/lib64" CUDA_NATIVE_BACKEND=fake "$W/cmake-shared/cn_cmake_project" >"$W/cmake-shared-run.out" 2>&1
expect_rc "CMake with nvcc and the shared runtime: the project runs on the fake provider" $? 0
readelf -d "$W/cmake-shared/cn_cmake_project" 2>/dev/null | grep NEEDED | grep -q 'libcudart.so.13'
expect_rc "CMake with nvcc and the shared runtime: the program needs libcudart.so.13" $? 0
# Vendor Clang: CMake finds nvcc through CUDAToolkit_ROOT and reads the SDK
# from "nvcc -v __cmake_determine_cuda".  The identification of the compiler
# itself then compiles for sm_75 and sm_52, which the PTX compiler does not
# take for real; ptxas assembles the module with no kernel that CMake compiles
# without the compiler, so the compiler is identified as Clang.  Its link is
# an offload link: clang runs clang-linker-wrapper, which comes with the LLVM
# of that clang (llvm21 for the base clang 21).  The SDK's offload directory
# holds the one for the clang the SDK was built with, and -B names it.
cmake -S "$PROJ" -B "$W/cmake-clang" -DCMAKE_CUDA_COMPILER="$RC_CLANG" \
    -DCMAKE_CUDA_FLAGS="-B$SDK/libexec/cuda-native/offload" \
    -DCUDAToolkit_ROOT="$SDK" -DCMAKE_CUDA_ARCHITECTURES=120 >"$W/cmake-clang.log" 2>&1
grep -q 'The CUDA compiler identification is Clang' "$W/cmake-clang.log" &&
    ! grep -q 'Failed to find nvcc\|Could not find nvcc\|Couldn.t find CUDA library root' "$W/cmake-clang.log" &&
    grep -q 'Detecting CUDA compiler ABI info' "$W/cmake-clang.log"
expect_rc "CMake with CMAKE_CUDA_COMPILER=clang++ CUDAToolkit_ROOT=<sdk>: the toolkit is found" $? 0
# The SDK's clang++ is the clang that built it with the SDK's clang
# configuration, so a plain CMake CUDA project needs no flag: it configures,
# builds and links (the link is an offload link).
cmake -S "$K/cmake-plain" -B "$W/cmake-plain" -DCMAKE_CUDA_COMPILER="$SDK/bin/clang++" \
    -DCUDAToolkit_ROOT="$SDK" -DCMAKE_CUDA_ARCHITECTURES=120 >"$W/cmake-plain.log" 2>&1 &&
    cmake --build "$W/cmake-plain" >"$W/cmake-plain-build.log" 2>&1 && [ -x "$W/cmake-plain/x" ]
expect_rc "CMake with CMAKE_CUDA_COMPILER=<sdk>/bin/clang++ and no flags: a plain CUDA project configures, builds and links" $? 0
[ -x "$W/cmake-plain/x" ] || { grep -m5 'rror\|posix_spawn' "$W/cmake-plain.log" "$W/cmake-plain-build.log" 2>/dev/null; }
# Its arguments reach clang unchanged: spaces, quotes, a dollar sign, a back
# quote and a glob, as a macro the preprocessor prints back; the run is in a
# directory with files, so an expanded glob would show.
mkdir -p "$W/argv" && : >"$W/argv/one" && : >"$W/argv/two"
argv_def='V=a b "q" '"'"'r'"'"' $HOME `id` *'
(cd "$W/argv" && printf 'V\n' | "$SDK/bin/clang++" -x c++ -E -P "-D$argv_def" -) >"$W/argv.out" 2>"$W/argv.err"
rc=$?
[ $rc -eq 0 ] && [ "$(sed '/^[[:space:]]*$/d' "$W/argv.out")" = 'a b "q" '"'"'r'"'"' $HOME `id` *' ]
expect_rc "the SDK's clang++ passes an argument with spaces, quotes, \$, a back quote and * unchanged" $? 0
[ $rc -eq 0 ] || sed -n 1,5p "$W/argv.out" "$W/argv.err"
# Without its configuration the SDK's clang++ says which file is missing.
mkdir -p "$W/nocfg/bin"
cp "$SDK/bin/clang++" "$W/nocfg/bin/clang++"
"$W/nocfg/bin/clang++" --version >"$W/nocfg.out" 2>"$W/nocfg.err"
rc=$?
[ $rc -eq 1 ] && [ ! -s "$W/nocfg.out" ] &&
    grep -qF "$W/nocfg/libexec/cuda-native/offload/clang.cfg" "$W/nocfg.err" && grep -q 'missing' "$W/nocfg.err"
expect_rc "the SDK's clang++ without its configuration fails and names the file" $? 0
finish
