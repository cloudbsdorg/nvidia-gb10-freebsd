#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_ptxas_test.sh - ptxas of the cuda-native SDK,
# on a FRESH COPY of the STAGED content (checkout-index; stage new files
# before running it).  ptxas is a C program over the PTX compiler helper
# nvptx-compile; this suite builds it, and the tools that read its cubin,
# from the sources, and runs it against a fixture nvptx-compile that answers
# with the golden answer of the compiler of our Mesa fork
# (tests/data/ptxas/vector_add.sm120.nvptximg) or with whatever a case
# needs.  No GPU, no clang and no real compiler are needed.
#
# Steps: the shell stand-in is gone and the sources are in place; ptxas, cuda-
# objdump and nvfatbin build; the cubin round-trips (header, digests, PTX,
# code); -v prints the registers and the shared memory of the answer; a
# refusing helper fails the build with its words; --gpu-name must equal
# .target; -maxrregcount and -O are passed only to a helper that has them;
# --ptx-only-on-refusal; every refusal of the command line and of the input;
# a corrupt cubin is refused by every reader; the C unit test of the cubin
# reader; the manuals lint.
#
# Exit status: failure count capped at 76 by finish(), or 99 on setup failure.
# Env: TMPDIR (scratch; default /tmp). Set CUDA_NATIVE_PTX_COMPILER to
# also compare Blackwell cubin code with direct native helper output.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=${CUDA_NATIVE_TEST_REPO:-$(CDPATH= cd -- "$HERE/.." && pwd)}
W=$(mktemp -d "${TMPDIR:-/tmp}/cuda-native-ptxas-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
native_helper=${CUDA_NATIVE_PTX_COMPILER:-}
unset CUDA_NATIVE_PTX_COMPILER CUDA_NATIVE_PTX_TIMEOUT_MS CUDA_NATIVE_TRACE

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
finish() {
	printf '%d passed, %d failed, 0 skipped\n' "$PASS" "$FAIL"
	[ "$FAIL" -le 76 ] || FAIL=76
	exit "$FAIL"
}

# ---- fresh copy ----------------------------------------------------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
rc=$?
expect_rc "fresh copy of the staged tree" $rc 0
CN=$SRC/lib/cuda-native
D=$SRC/tests/data/ptxas
[ -f "$CN/ptxas/ptxas_main.c" ] && [ -f "$CN/fatbin/cncubin.c" ] &&
    [ -f "$D/vector_add.sm120.nvptximg" ] && [ -f "$CN/man/nvptxas.1" ]
rc=$?
expect_rc "the fresh copy holds the sources of ptxas, the cubin reader, the golden answer and the manual" $rc 0
if [ $rc -ne 0 ]; then
	echo "The test runs on the staged tree: stage the files first." >&2
	printf '%d passed, %d failed, 0 skipped\n' "$PASS" "$FAIL"
	exit 99
fi
[ ! -e "$CN/tools/nvptxas.sh" ] && [ ! -e "$CN/tools/cuda-native-tool-lib.sh" ]
expect_rc "the shell stand-in nvptxas.sh and its tool library are gone" $? 0
! grep -rq 'nvptxas.sh' "$CN/mksdk.sh" "$CN/sources.sh"
expect_rc "mksdk.sh builds ptxas from C and installs no shell script for it" $? 0

# ---- build the tools -------------------------------------------------------
macro() { sed -n "s/^#define $1 \\([0-9][0-9]*\\)\$/\\1/p" "$CN/sdk/include/cuda.h"; }
api=$(macro CUDA_VERSION)
rel=$(macro CUDA_NATIVE_VERSION)
rel_major=$((rel / 10000))
rel_minor=$((rel % 10000 / 100))
rel_patch=$((rel % 100))
rel_version=$rel_major.$rel_minor.$rel_patch
substitute() {
	sed -e "s/@CUDA_NATIVE_VERSION@/$rel_version/g" \
	    -e "s/@CUDA_NATIVE_VERSION_MAJOR@/$rel_major/g" \
	    -e "s/@CUDA_NATIVE_VERSION_MINOR@/$rel_minor/g" \
	    -e "s/@CUDA_NATIVE_VERSION_PATCH@/$rel_patch/g" \
	    -e "s/@CUDA_API_MAJOR@/$((api / 1000))/g" \
	    -e "s/@CUDA_API_MINOR@/$((api % 1000 / 10))/g" "$1" >"$2"
}
B=$W/build
BIN=$W/bin
mkdir -p "$B" "$BIN"
PTXAS_SRCS=$(sh "$CN/sources.sh" ptxas "$SRC") &&
    FATBIN_SRCS=$(sh "$CN/sources.sh" fatbin "$SRC")
expect_rc "sources.sh names the sources of ptxas and of the fatbin tools" $? 0
for f in $PTXAS_SRCS $FATBIN_SRCS; do
	substitute "$SRC/$f" "$B/$(basename "$f")" || exit 99
done
cp "$CN"/ptxas/ptxas.h "$CN"/ptxas/ptx_lower.h "$CN"/ptxas/ptx_lower_ops.h "$CN"/ptxas/ptx_lower_mma.h "$CN"/ptxas/ptxas_options.def "$CN"/fatbin/*.h "$B/"
substitute "$CN/ptxas/ptxas.h" "$B/ptxas.h"
awk '{ gsub(/\\/, "\\\\"); gsub(/"/, "\\\""); printf "\t\"%s\\n\"\n", $0 }' \
    "$CN/schema/cuda-objdump-1.schema.json" >"$B/schema.inc"
CC=${CC:-cc}
CFLAGS="-std=gnu11 -O2 -Wall -Wextra -Werror -fuse-ld=lld -I$B"
PTXAS_FILES=$(for f in $PTXAS_SRCS; do printf '%s ' "$B/$(basename "$f")"; done)
$CC $CFLAGS -o "$BIN/ptxas" $PTXAS_FILES "$B/nvfatbin_args.c" "$B/cntool.c" \
    "$B/cncubin.c" "$B/cncubin_write.c" "$B/cnfatbin_sha256.c" >"$W/build-ptxas.log" 2>&1
expect_rc "ptxas builds with -Werror" $? 0
[ -x "$BIN/ptxas" ] || { sed -n 1,20p "$W/build-ptxas.log"; finish; }
$CC $CFLAGS -o "$BIN/cuda-objdump" "$B/cuda-objdump.c" "$B/cuda-objdump-elf.c" \
    "$B/cuda-objdump-cubin.c" "$B/cncubin.c" "$B"/cnfatbin*.c "$B/cntool.c" \
    -lelf >"$W/build-objdump.log" 2>&1
expect_rc "cuda-objdump builds with -Werror" $? 0
$CC $CFLAGS -o "$BIN/nvfatbin" "$B/nvfatbin.c" "$B/nvfatbin_args.c" "$B/cncubin.c" "$B/cncubin_write.c" \
    "$B"/cnfatbin*.c "$B/cntool.c" >"$W/build-nvfatbin.log" 2>&1
expect_rc "nvfatbin builds with -Werror" $? 0
[ -x "$BIN/cuda-objdump" ] && [ -x "$BIN/nvfatbin" ] || {
	sed -n 1,20p "$W/build-objdump.log" "$W/build-nvfatbin.log"
	finish
}
PT=$BIN/ptxas
OD=$BIN/cuda-objdump
FB=$BIN/nvfatbin

# ---- the fixtures ----------------------------------------------------------
FX=$W/fx
mkdir -p "$FX"
GOLD=$D/vector_add.sm120.nvptximg
# A fixture nvptx-compile.  FX_ANSWER names the answer (default: the golden
# one); FX_REFUSE makes it refuse with that text; FX_OPTS is the list of
# options its --help names; FX_LOG gets its command line and the sha256 of
# its input; FX_SLEEP makes it slow; FX_NOEXIT makes it close its output and
# keep running.
cat >"$FX/nvptx-compile" <<'EOF'
#!/bin/sh
if [ "$1" = --help ]; then
	echo "usage: nvptx-compile --sm N ${FX_OPTS:-}"
	exit 0
fi
[ -z "${FX_LOG:-}" ] || {
	printf 'args:' >>"$FX_LOG"
	for a; do printf ' %s' "$a" >>"$FX_LOG"; done
	printf '\n' >>"$FX_LOG"
}
if [ -n "${FX_SLEEP:-}" ]; then
	sleep "$FX_SLEEP"
fi
if [ -n "${FX_REFUSE:-}" ]; then
	cat >/dev/null
	printf '%s\n' "$FX_REFUSE" >&2
	exit 1
fi
if [ -n "${FX_CAPTURE:-}" ]; then
	cat >"$FX_CAPTURE"
elif [ -n "${FX_LOG:-}" ]; then
	sha256 -q >>"$FX_LOG"
else
	cat >/dev/null
fi
cat "${FX_ANSWER:?}"
EOF
chmod 755 "$FX/nvptx-compile"
CUDA_NATIVE_PTX_COMPILER=$FX/nvptx-compile
export CUDA_NATIVE_PTX_COMPILER FX_ANSWER=$GOLD
cat >"$W/vadd.ptx" <<'EOF'
//
// a PTX module the fixture compiler never reads
//
.version 8.7
.target sm_120
.address_size 64

.visible .entry _Z4vaddPKfS0_Pf(
	.param .u64 a, .param .u64 b, .param .u64 c)
{
	ret;
}
EOF
printf 'PTX-ONLY-KERNEL' >/dev/null
# ptx_sha256: the digest of the file the way sha256(1) gives it.
PTX_SHA=$(sha256 -q "$W/vadd.ptx")
GOLD_SHA=$(sha256 -q "$GOLD")
GOLD_BYTES=$(wc -c <"$GOLD" | tr -d ' ')
PTX_BYTES=$(wc -c <"$W/vadd.ptx" | tr -d ' ')

# ---- --version, --help and the refusals of the command line -----------------
"$PT" --version >"$W/ver.out" 2>"$W/ver.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/ver.err" ] &&
    grep -Fqx "BSD Native CUDA PTX assembler $rel_version" "$W/ver.out" &&
    grep -Eqx "Cuda compilation tools, release $((api / 1000)).$((api % 1000 / 10)), V$((api / 1000)).$((api % 1000 / 10)).$rel_patch" "$W/ver.out" &&
    grep -Fqx "Build cuda-native_$rel_version" "$W/ver.out"
expect_rc "ptxas --version prints the three lines build systems parse" $? 0
"$PT" --version --json >"$W/ver.json" 2>"$W/ver-json.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/ver-json.err" ] &&
    python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$CN/schema/nvptxas-version-1.schema.json" "$W/ver.json" >"$W/ver-json.val" 2>&1
expect_rc "ptxas --version --json validates against nvptxas-version-1" $? 0
python3 -I - "$W/ver.json" "$rel_version" "$rel_major" "$rel_minor" "$rel_patch" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1], encoding="utf-8"))
assert doc["tool"] == "nvptxas" and doc["version"] == sys.argv[2]
assert [doc["version_major"], doc["version_minor"], doc["version_patch"]] == [int(x) for x in sys.argv[3:6]]
assert doc["cubin_format"] == 2 and doc["system"] == "BSD"
assert doc["cuda_version"] == "%d.%d.%d" % (doc["cuda_major"], doc["cuda_minor"], doc["cuda_patch"])
PY
expect_rc "the JSON version carries every part as an integer and the cubin format" $? 0
"$PT" -h >"$W/help.out" 2>"$W/help.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/help.err" ] && grep -q '^usage: ptxas ' "$W/help.out" &&
    awk 'length($0) > 80 { bad = 1 } END { exit bad }' "$W/help.out"
expect_rc "-h prints the usage on stdout, 80 columns at most" $? 0
for form in '[-m64]' '[-O0|-O1|-O2|-O3]' '[-g]' '[-lineinfo]' '[-v]' \
    '[-maxrregcount N]' '[--ptx-only-on-refusal]' '--gpu-name ARCH' \
    '[--output-file FILE]' '[--] INPUT.ptx' '--version [--json]' '-h|--help'; do
	grep -Fq -- "$form" "$W/help.out"
	expect_rc "the usage names $form" $? 0
done
# refuse CMD...: ptxas must exit 2 with a diagnostic holding TEXT.
refuse() {	# refuse NAME TEXT ARGS...
	_n=$1
	_t=$2
	shift 2
	"$PT" "$@" >"$W/r.out" 2>"$W/r.err"
	_rc=$?
	[ $_rc -eq 2 ] && grep -Fq -- "$_t" "$W/r.err" && [ ! -s "$W/r.out" ]
	expect_rc "ptxas refuses $_n with status 2 and says why" $? 0
}
refuse "an unknown option" "unsupported option --frobnicate" --frobnicate --gpu-name sm_120 "$W/vadd.ptx"
refuse "an unknown short option" "unsupported option -x" -x --gpu-name sm_120 "$W/vadd.ptx"
refuse "no --gpu-name" "--gpu-name is required" -o "$W/o.cubin" "$W/vadd.ptx"
refuse "no input" "one PTX input is required" --gpu-name sm_120
refuse "two inputs" "only one PTX input is accepted" --gpu-name sm_120 "$W/vadd.ptx" "$W/vadd.ptx"
refuse "a bad architecture" "--gpu-name must be sm_<N>" --gpu-name compute_120 "$W/vadd.ptx"
refuse "an architecture with a bad suffix" "--gpu-name must be sm_<N>" --gpu-name sm_120x "$W/vadd.ptx"
refuse "--gpu-name without a value" "option requires an argument: --gpu-name" --gpu-name
refuse "--json without --version" "--json belongs to --version" --json --gpu-name sm_120 "$W/vadd.ptx"
refuse "an argument after --version --json" "only --json may follow --version" --version --json x
refuse "--version after another option" "--version must be the first argument" -g --version
refuse "-maxrregcount 0" "-maxrregcount takes a number from 1 to 255" -maxrregcount 0 --gpu-name sm_120 "$W/vadd.ptx"
refuse "-maxrregcount 256" "-maxrregcount takes a number from 1 to 255" -maxrregcount=256 --gpu-name sm_120 "$W/vadd.ptx"
refuse "-maxrregcount abc" "-maxrregcount takes a number from 1 to 255" --maxrregcount abc --gpu-name sm_120 "$W/vadd.ptx"
refuse "a bad boolean" "--allow-expensive-optimizations takes true or false" --allow-expensive-optimizations=maybe --gpu-name sm_120 "$W/vadd.ptx"
refuse "a control character in an argument" "control characters in" "--gpu-name" "sm_120
x" "$W/vadd.ptx"
refuse "an argument that is not UTF-8" "invalid UTF-8" --gpu-name sm_120 -o "$(printf '\377bad.o')" "$W/vadd.ptx"
# After -- every word is the input, even a word that looks like an option.
cp "$W/vadd.ptx" "$W/-g"
(cd "$W" && "$PT" --gpu-name sm_120 -o dash.cubin -- -g) >"$W/dash.out" 2>"$W/dash.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$W/dash.cubin" ]
expect_rc "after -- a word that looks like an option is the input" $? 0

# ---- the cubin round-trips --------------------------------------------------
"$PT" -m64 -O3 --gpu-name sm_120 --output-file "$W/vadd.cubin" "$W/vadd.ptx" >"$W/rt.out" 2>"$W/rt.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/rt.out" ] && [ ! -s "$W/rt.err" ] && [ -s "$W/vadd.cubin" ]
expect_rc "ptxas assembles the PTX through the helper and says nothing" $? 0
head -c 20 "$W/vadd.cubin" >"$W/magic"
printf 'CUDA-NATIVE-CUBIN 2\n' >"$W/magic.want"
cmp -s "$W/magic" "$W/magic.want"
expect_rc "the cubin starts with the magic line CUDA-NATIVE-CUBIN 2" $? 0
"$OD" --extract-ptx "$W/rt.ptx" "$W/vadd.cubin" >"$W/x1.out" 2>"$W/x1.err"
rc=$?
[ $rc -eq 0 ] && cmp -s "$W/rt.ptx" "$W/vadd.ptx"
expect_rc "the PTX round-trips byte for byte" $? 0
sed 's/ret;/.reg .s32 %r; abs.s32 %r,%r; ret;/' "$W/vadd.ptx" >"$W/abs.ptx"
FX_CAPTURE="$W/helper.ptx" "$PT" --gpu-name sm_120 -o "$W/abs.cubin" "$W/abs.ptx" &&
    grep -Fq 'shr.s32' "$W/helper.ptx" &&
    ! grep -Fq 'abs.s32' "$W/helper.ptx" &&
    "$OD" --extract-ptx "$W/original.ptx" "$W/abs.cubin" &&
    cmp -s "$W/original.ptx" "$W/abs.ptx"
expect_rc "only the compiler sees the expanded signed absolute value" $? 0
"$OD" --extract-code "$W/rt.code" "$W/vadd.cubin" >"$W/x2.out" 2>"$W/x2.err"
rc=$?
[ $rc -eq 0 ] && cmp -s "$W/rt.code" "$GOLD"
expect_rc "the answer of the helper round-trips byte for byte" $? 0
sed -n '1,11p' "$W/vadd.cubin" >"$W/head.txt"
cat >"$W/head.want" <<EOF
CUDA-NATIVE-CUBIN 2
arch=sm_120
ptx-version=8.7
ptx-sha256=$PTX_SHA
code-sha256=$GOLD_SHA
compiler=nvptx-compile
opt-level=3
debug=0
lineinfo=0
ptx-bytes=$PTX_BYTES
code-bytes=$GOLD_BYTES
EOF
cmp -s "$W/head.txt" "$W/head.want"
expect_rc "the header names the architecture, the PTX version, both digests, the compiler and the sizes" $? 0
sed -n '12p' "$W/vadd.cubin" | grep -qx -- '---'
expect_rc "the header ends with a separator line" $? 0
"$OD" "$W/vadd.cubin" >"$W/od.out" 2>"$W/od.err"
rc=$?
[ $rc -eq 0 ] && grep -Fq ': cubin, format 2, arch sm_120, PTX 8.7, compiler nvptx-compile, opt-level 3, debug 0, lineinfo 0' "$W/od.out" &&
    grep -Fq "ptx size=$PTX_BYTES sha256=$PTX_SHA" "$W/od.out" &&
    grep -Fq "code size=$GOLD_BYTES sha256=$GOLD_SHA kernels=1" "$W/od.out" &&
    grep -Fq '[0] entry _Z4vaddPKfS0_Pfi code=416 registers=24 smem=0 lmem=0' "$W/od.out"
expect_rc "cuda-objdump lists the header, the digests and the kernel of the cubin" $? 0
"$OD" --json "$W/vadd.cubin" >"$W/od.json" 2>"$W/od-json.err"
rc=$?
[ $rc -eq 0 ] && python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$CN/schema/cuda-objdump-1.schema.json" "$W/od.json" >"$W/od-json.val" 2>&1
expect_rc "cuda-objdump --json of a cubin validates against cuda-objdump-1" $? 0
python3 -I - "$W/od.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1], encoding="utf-8"))
assert d["source"] == "cubin" and d["cubin_format"] == 2 and d["arch"] == "sm_120" and d["sm"] == 120
assert (d["ptx_major"], d["ptx_minor"]) == (8, 7) and d["opt_level"] == 3
assert d["debug"] is False and d["lineinfo"] is False
k = d["kernels"]
assert len(k) == 1 and k[0]["registers"] == 24 and k[0]["code_bytes"] == 416 and k[0]["name"] == "_Z4vaddPKfS0_Pfi"
PY
expect_rc "the JSON of a cubin has the integers of the header and of every kernel" $? 0
"$OD" --jsonl "$W/vadd.cubin" >"$W/od.jsonl" 2>"$W/od-jsonl.err"
rc=$?
[ $rc -eq 0 ] && [ "$(wc -l <"$W/od.jsonl" | tr -d ' ')" -eq 2 ] &&
    python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$CN/schema/cuda-objdump-1.schema.json" "$W/od.jsonl" >"$W/od-jsonl.val" 2>&1
expect_rc "the JSON lines of a cubin are a header line and a line per kernel, both valid" $? 0

# ---- -v prints what the answer says ----------------------------------------
{
	printf 'NVPTXIMG 1\n'
	printf 'entry alpha 4 17 128 16\nabcd\n'
	printf 'entry beta 2 255 0 4096\nxy\n'
	printf 'end\n'
} >"$W/two.img"
FX_ANSWER=$W/two.img "$PT" -v --gpu-name sm_120 -o "$W/v.cubin" "$W/vadd.ptx" >"$W/v.out" 2>"$W/v.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/v.out" ] &&
    grep -Fqx "ptxas info    : Compiling entry function 'alpha' for 'sm_120'" "$W/v.err" &&
    grep -Fqx 'ptxas info    : Function properties for alpha' "$W/v.err" &&
    grep -Fqx 'ptxas info    : Used 17 registers, 128 bytes smem, 16 bytes lmem' "$W/v.err" &&
    grep -Fqx 'ptxas info    : Used 255 registers, 0 bytes smem, 4096 bytes lmem' "$W/v.err"
expect_rc "-v prints the registers, the shared memory and the local memory of every kernel" $? 0
"$PT" -v --gpu-name sm_120 -o "$W/v2.cubin" "$W/vadd.ptx" >"$W/v2.out" 2>"$W/v2.err"
grep -Fqx 'ptxas info    : Used 24 registers, 0 bytes smem, 0 bytes lmem' "$W/v2.err"
expect_rc "-v prints the numbers of the golden answer" $? 0
"$PT" --verbose --gpu-name sm_120 -o "$W/v3.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/v3.err"
grep -Fq 'Function properties for _Z4vaddPKfS0_Pfi' "$W/v3.err"
expect_rc "--verbose is -v" $? 0
"$OD" "$W/v.cubin" >"$W/v.od" 2>&1
grep -Fq '[0] entry alpha code=4 registers=17 smem=128 lmem=16' "$W/v.od" &&
    grep -Fq '[1] entry beta code=2 registers=255 smem=0 lmem=4096' "$W/v.od"
expect_rc "cuda-objdump lists the two kernels of the answer in order" $? 0

# ---- the helper refuses, answers badly, is missing or is slow ----------------
FX_REFUSE='unsupported instruction mma.sync in _Z4vaddPKfS0_Pf' "$PT" --gpu-name sm_120 -o "$W/refused.cubin" "$W/vadd.ptx" >"$W/rf.out" 2>"$W/rf.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/refused.cubin" ] &&
    grep -Fq 'unsupported instruction mma.sync in _Z4vaddPKfS0_Pf' "$W/rf.err" &&
    grep -Fq "$W/vadd.ptx" "$W/rf.err"
expect_rc "a refusing helper makes ptxas exit 1 with the helper's text and no output" $? 0
printf 'not an answer\n' >"$W/garbage.img"
FX_ANSWER=$W/garbage.img "$PT" --gpu-name sm_120 -o "$W/g.cubin" "$W/vadd.ptx" >"$W/ga.out" 2>"$W/ga.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/g.cubin" ] && grep -Fq 'gave an answer that does not fit its contract' "$W/ga.err"
expect_rc "an answer that is not NVPTXIMG 1 fails the build and writes nothing" $? 0
printf 'NVPTXIMG 1\nentry k 9 4 0 0\nshort\nend\n' >"$W/short.img"
FX_ANSWER=$W/short.img "$PT" --gpu-name sm_120 -o "$W/s.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/sh.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'does not fit its contract' "$W/sh.err"
expect_rc "an answer shorter than its entry says is refused" $? 0
CUDA_NATIVE_PTX_COMPILER=$W/no-such-compiler "$PT" --gpu-name sm_120 -o "$W/m.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/mi.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'is not installed: install it or set CUDA_NATIVE_PTX_COMPILER' "$W/mi.err"
expect_rc "a missing helper is named and says how to fix it" $? 0
cp "$FX/nvptx-compile" "$W/noexec"
chmod 644 "$W/noexec"
CUDA_NATIVE_PTX_COMPILER=$W/noexec "$PT" --gpu-name sm_120 -o "$W/ne.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/ne.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'is not executable' "$W/ne.err"
expect_rc "a helper that is not executable is named" $? 0
FX_SLEEP=3 CUDA_NATIVE_PTX_TIMEOUT_MS=300 "$PT" --gpu-name sm_120 -o "$W/t.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/to.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/t.cubin" ] && grep -Fq 'did not finish within 300 ms' "$W/to.err"
expect_rc "a helper that is too slow is stopped and the timeout is named" $? 0
# A helper that stops reading its input: ptxas must not die of SIGPIPE.
cat >"$FX/deaf" <<'EOF'
#!/bin/sh
cat "${FX_ANSWER:?}"
EOF
chmod 755 "$FX/deaf"
head -c 3000000 /dev/zero | tr '\0' ' ' >"$W/big.pad"
{ cat "$W/vadd.ptx"; cat "$W/big.pad"; } >"$W/big.ptx"
CUDA_NATIVE_PTX_COMPILER=$FX/deaf "$PT" --gpu-name sm_120 -o "$W/deaf.cubin" "$W/big.ptx" >/dev/null 2>"$W/deaf.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$W/deaf.cubin" ] && "$OD" "$W/deaf.cubin" >/dev/null 2>&1
expect_rc "a helper that answers without reading a large input does not kill ptxas" $? 0

CUDA_NATIVE_PTX_COMPILER=$W/no-such-compiler "$PT" -maxrregcount 32 --gpu-name sm_120 -o "$W/mr4.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/mr4.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'is not installed' "$W/mr4.err" && [ ! -e "$W/mr4.cubin" ]
expect_rc "-maxrregcount with a missing helper says the helper is missing (status 1), not that it lacks the option" $? 0
cat >"$FX/crash" <<'CEOF'
#!/bin/sh
kill -9 $$
CEOF
chmod 755 "$FX/crash"
CUDA_NATIVE_PTX_COMPILER=$FX/crash "$PT" --ptx-only-on-refusal --gpu-name sm_120 -o "$W/cr.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/cr.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/cr.cubin" ] && grep -Fq 'was ended by a signal' "$W/cr.err"
expect_rc "a helper that crashes is a failure, not a refusal: --ptx-only-on-refusal does not hide it" $? 0
printf '#!/bin/sh\ncase $1 in --help) echo "this compiler does not take any option"; exit 0;; esac\ncat >/dev/null\ncat "$FX_ANSWER"\n' >"$FX/nohelp"
chmod 755 "$FX/nohelp"
CUDA_NATIVE_PTX_COMPILER=$FX/nohelp "$PT" -maxrregcount 32 --gpu-name sm_120 -o "$W/nh.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/nh.err"
rc=$?
[ $rc -eq 2 ] && grep -Fq 'has no --maxrregcount option' "$W/nh.err"
expect_rc "a help text that does not name --maxrregcount as a word gives no option" $? 0

# ---- --ptx-only-on-refusal ---------------------------------------------------
FX_REFUSE='unsupported instruction mma.sync' "$PT" --ptx-only-on-refusal --gpu-name sm_120 -o "$W/po.cubin" "$W/vadd.ptx" >"$W/po.out" 2>"$W/po.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$W/po.cubin" ] &&
    grep -Fq 'warning: the PTX compiler refused' "$W/po.err" &&
    grep -Fq 'unsupported instruction mma.sync' "$W/po.err" &&
    grep -Fq 'PTX-only cubin' "$W/po.err"
expect_rc "--ptx-only-on-refusal turns a refusal into a warning and a PTX-only cubin" $? 0
"$OD" "$W/po.cubin" >"$W/po.od" 2>&1
rc=$?
[ $rc -eq 0 ] && grep -Fq 'code size=0 ' "$W/po.od" && grep -Fq 'PTX only' "$W/po.od"
expect_rc "cuda-objdump says the cubin is PTX only" $? 0
"$OD" --extract-ptx "$W/po.ptx" "$W/po.cubin" >/dev/null 2>&1 && cmp -s "$W/po.ptx" "$W/vadd.ptx"
expect_rc "the PTX of a PTX-only cubin round-trips" $? 0
"$OD" --extract-code "$W/po.code" "$W/po.cubin" >"$W/poc.out" 2>"$W/poc.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'holds no code' "$W/poc.err" && [ ! -e "$W/po.code" ]
expect_rc "extracting the code of a PTX-only cubin is refused" $? 0
FX_REFUSE='unsupported instruction' "$PT" --gpu-name sm_120 -o "$W/po2.cubin" "$W/vadd.ptx" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/po2.cubin" ]
expect_rc "without the option the refusal still fails the build (the default is off)" $? 0
CUDA_NATIVE_PTX_COMPILER=$W/no-such "$PT" --ptx-only-on-refusal --gpu-name sm_120 -o "$W/po3.cubin" "$W/vadd.ptx" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/po3.cubin" ]
expect_rc "a missing helper is not a refusal: --ptx-only-on-refusal does not hide it" $? 0
FX_ANSWER=$W/garbage.img "$PT" --ptx-only-on-refusal --gpu-name sm_120 -o "$W/po4.cubin" "$W/vadd.ptx" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/po4.cubin" ]
expect_rc "a bad answer is not a refusal either" $? 0

# ---- --gpu-name and the PTX --------------------------------------------------
"$PT" --gpu-name sm_121 -o "$W/mm.cubin" "$W/vadd.ptx" >"$W/mm.out" 2>"$W/mm.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/mm.cubin" ] &&
    grep -Fq '.target sm_120 does not match --gpu-name sm_121' "$W/mm.err"
expect_rc "--gpu-name that differs from .target is refused naming both" $? 0
"$PT" --gpu-name sm_120a -o "$W/mm2.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/mm2.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq '.target sm_120 does not match --gpu-name sm_120a' "$W/mm2.err"
expect_rc "sm_120a is not sm_120" $? 0
sed 's/^\.target sm_120$/.target sm_120, debug/' "$W/vadd.ptx" >"$W/dbg.ptx"
"$PT" -g --gpu-name sm_120 -o "$W/dbg.cubin" "$W/dbg.ptx" >/dev/null 2>"$W/dbg.err"
rc=$?
"$OD" "$W/dbg.cubin" >"$W/dbg.od" 2>&1
[ $rc -eq 0 ] && grep -Fq 'arch sm_120,' "$W/dbg.od" && grep -Fq 'debug 1' "$W/dbg.od"
expect_rc "a .target with a debug suffix is the target and -g is recorded" $? 0
"$PT" -lineinfo --gpu-name sm_120 -o "$W/li.cubin" "$W/vadd.ptx" >/dev/null 2>&1
"$OD" "$W/li.cubin" 2>&1 | grep -Fq 'lineinfo 1'
expect_rc "-lineinfo is recorded in the header" $? 0
"$PT" -O1 --gpu-name sm_120 -o "$W/o1.cubin" "$W/vadd.ptx" >/dev/null 2>&1
"$OD" "$W/o1.cubin" 2>&1 | grep -Fq 'opt-level 1'
expect_rc "-O1 is recorded in the header" $? 0
{ printf '.version 8.7\n.target sm_120, debug\n.target sm_120\n'; } >"$W/two-targets.ptx"
"$PT" --gpu-name sm_120 -o "$W/tt.cubin" "$W/two-targets.ptx" >/dev/null 2>"$W/tt.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'multiple .target lines' "$W/tt.err" && [ ! -e "$W/tt.cubin" ]
expect_rc "two .target lines are refused" $? 0
printf '.version 8.7\n.address_size 64\n' >"$W/no-target.ptx"
"$PT" --gpu-name sm_120 -o "$W/nt.cubin" "$W/no-target.ptx" >/dev/null 2>"$W/nt.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'input has no .target line' "$W/nt.err"
expect_rc "a PTX without .target is refused" $? 0
printf '.target sm_120\n' >"$W/no-version.ptx"
"$PT" --gpu-name sm_120 -o "$W/nv.cubin" "$W/no-version.ptx" >/dev/null 2>"$W/nv.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'input has no .version line' "$W/nv.err" && [ ! -e "$W/nv.cubin" ]
expect_rc "a PTX without .version is refused" $? 0
printf '.version 8.x\n.target sm_120\n' >"$W/bad-version.ptx"
"$PT" --gpu-name sm_120 -o "$W/bv.cubin" "$W/bad-version.ptx" >/dev/null 2>"$W/bv.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'malformed .version line' "$W/bv.err" && grep -Fq '<major>.<minor>' "$W/bv.err"
expect_rc "a .version that is not <major>.<minor> is refused as malformed, not as absent" $? 0
printf '.version 65536.0\n.target sm_120\n' >"$W/big-version.ptx"
"$PT" --gpu-name sm_120 -o "$W/bgv.cubin" "$W/big-version.ptx" >/dev/null 2>"$W/bgv.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'malformed .version line' "$W/bgv.err" && [ ! -e "$W/bgv.cubin" ]
expect_rc "a .version beyond 65535 is refused and writes no cubin that nothing could read" $? 0
printf '.version 8.7\n.target sm_120\n\0' >"$W/nul.ptx"
"$PT" --gpu-name sm_120 -o "$W/nul.cubin" "$W/nul.ptx" >/dev/null 2>"$W/nul.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'has a NUL byte' "$W/nul.err"
expect_rc "a PTX with a NUL byte is refused" $? 0
: >"$W/empty.ptx"
"$PT" --gpu-name sm_120 -o "$W/em.cubin" "$W/empty.ptx" >/dev/null 2>"$W/em.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'cannot read a nonempty PTX input' "$W/em.err" && grep -Fq 'input is empty' "$W/em.err"
expect_rc "an empty PTX is refused" $? 0
"$PT" --gpu-name sm_120 -o "$W/ab.cubin" "$W/absent.ptx" >/dev/null 2>"$W/ab.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'no such file' "$W/ab.err"
expect_rc "a PTX that is not there is refused with the reason" $? 0
mkdir "$W/ptx-dir"
"$PT" --gpu-name sm_120 -o "$W/di.cubin" "$W/ptx-dir" >/dev/null 2>"$W/di.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'input is a directory' "$W/di.err"
expect_rc "a directory as the PTX is refused with the reason" $? 0

# ---- the output --------------------------------------------------------------
mkdir "$W/out-dir"
"$PT" --gpu-name sm_120 -o "$W/out-dir" "$W/vadd.ptx" >/dev/null 2>"$W/od1.err"
rc=$?
[ $rc -eq 1 ] && [ -z "$(ls -A "$W/out-dir")" ] && grep -Fq 'output is a directory' "$W/od1.err"
expect_rc "an output that is a directory is refused before anything is written" $? 0
"$PT" --gpu-name sm_120 -o "$W/no-such-dir/x.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/od2.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'output directory does not exist' "$W/od2.err"
expect_rc "an output directory that is not there is refused" $? 0
(cd "$W" && "$PT" --gpu-name sm_120 "$W/vadd.ptx") >/dev/null 2>&1
rc=$?
[ $rc -eq 0 ] && [ -s "$W/elf.o" ]
expect_rc "without -o the output is elf.o in the current directory" $? 0
rm -f "$W/elf.o"
printf 'old' >"$W/exists.cubin"
FX_REFUSE=nope "$PT" --gpu-name sm_120 -o "$W/exists.cubin" "$W/vadd.ptx" >/dev/null 2>&1
[ "$(cat "$W/exists.cubin")" = old ]
expect_rc "a failed build leaves an existing output as it was" $? 0
"$PT" --gpu-name sm_120 -o "$W/exists.cubin" "$W/vadd.ptx" >/dev/null 2>&1
cmp -s "$W/exists.cubin" "$W/vadd.cubin"
expect_rc "a good build replaces an existing output, and the same input gives the same bytes" $? 0
[ -z "$(find "$W" -name '.nvptxas.*' | head -1)" ]
expect_rc "no temporary file is left behind by any run" $? 0

# ---- options forwarded to the helper only when it has them ---------------------
FX_LOG=$W/fxlog.1 "$PT" -maxrregcount 32 --gpu-name sm_120 -o "$W/mr.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/mr.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/mr.cubin" ] &&
    grep -Fq -- '-maxrregcount is not supported: the PTX compiler' "$W/mr.err" &&
    grep -Fq -- '--maxrregcount option' "$W/mr.err"
expect_rc "-maxrregcount is refused with the reason when the helper has no such option" $? 0
FX_OPTS='[--maxrregcount N]' FX_LOG=$W/fxlog.2 "$PT" -maxrregcount 32 --gpu-name sm_120 -o "$W/mr2.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/mr2.err"
rc=$?
[ $rc -eq 0 ] && grep -Fqx 'args: --sm 120 --maxrregcount 32' "$W/fxlog.2"
expect_rc "-maxrregcount N is forwarded as --maxrregcount N to a helper that has it" $? 0
FX_OPTS='--maxrregcount' FX_LOG=$W/fxlog.3 "$PT" --maxrregcount=64 --gpu-name sm_120 -o "$W/mr3.cubin" "$W/vadd.ptx" >/dev/null 2>&1
grep -Fqx 'args: --sm 120 --maxrregcount 64' "$W/fxlog.3"
expect_rc "--maxrregcount=N is the same option" $? 0
FX_LOG=$W/fxlog.4 "$PT" -O0 --gpu-name sm_120 -o "$W/op.cubin" "$W/vadd.ptx" >/dev/null 2>&1
rc=$?
[ $rc -eq 0 ] && grep -Fqx 'args: --sm 120' "$W/fxlog.4"
expect_rc "-O0 is accepted and not passed to a helper that has no --opt" $? 0
FX_OPTS='[--opt N]' FX_LOG=$W/fxlog.5 "$PT" -O0 --gpu-name sm_120 -o "$W/op2.cubin" "$W/vadd.ptx" >/dev/null 2>&1
grep -Fqx 'args: --sm 120 --opt 0' "$W/fxlog.5"
expect_rc "-O0 is passed as --opt 0 to a helper that has it" $? 0
FX_OPTS='[--opt N]' FX_LOG=$W/fxlog.6b "$PT" -O3 --gpu-name sm_120 -o "$W/op4.cubin" "$W/vadd.ptx" >/dev/null 2>&1
grep -Fqx 'args: --sm 120 --opt 3' "$W/fxlog.6b"
expect_rc "an explicit -O3 is passed too: the level asked for is the level the helper gets" $? 0
FX_OPTS='[--opt N]' FX_LOG=$W/fxlog.6 "$PT" --gpu-name sm_120 -o "$W/op3.cubin" "$W/vadd.ptx" >/dev/null 2>&1
grep -Fqx 'args: --sm 120' "$W/fxlog.6"
expect_rc "without -O the helper gets only --sm (its own default is the default)" $? 0
sed 's/sm_120/sm_121/' "$W/vadd.ptx" >"$W/vadd121.ptx"
FX_LOG=$W/fxlog.7 "$PT" --gpu-name sm_121 -o "$W/s121.cubin" "$W/vadd121.ptx" >/dev/null 2>&1
grep -Fqx 'args: --sm 121' "$W/fxlog.7"
expect_rc "the architecture number goes to the helper as --sm 121" $? 0
# A comment is whitespace even when adjacent to the architecture token.
for sm in 121 100 103; do
	cat >"$W/target.ptx" <<EOF_PTX
.version 8.8
.target sm_$sm// device
.address_size 64
.visible .entry probe(.param .u64 ptr) {
	.reg .b64 %rd;
	.reg .b32 %a; .reg .b32 %b; .reg .b32 %d;
	ld.param.u64 %rd,[ptr];
	ld.global.b32 %a,[%rd];
	ld.global.b32 %b,[%rd+4];
	add.u32 %d,%a,%b;
	st.global.b32 [%rd],%d;
	ret;
}
EOF_PTX
	FX_LOG="$W/args.$sm" "$PT" --gpu-name "sm_$sm" -o "$W/$sm.cubin" "$W/target.ptx" &&
	    grep -Fqx "args: --sm $sm" "$W/args.$sm" &&
	    [ "$(sed -n 2p "$W/$sm.cubin")" = "arch=sm_$sm" ] &&
	    "$OD" --extract-ptx "$W/$sm.ptx" "$W/$sm.cubin" &&
	    cmp -s "$W/target.ptx" "$W/$sm.ptx"
	expect_rc "sm_$sm reaches the helper and retains the adjacent comment" $? 0
	if [ -n "$native_helper" ]; then
		"$native_helper" --sm "$sm" <"$W/target.ptx" >"$W/$sm.expected" &&
		    CUDA_NATIVE_PTX_COMPILER="$native_helper" "$PT" --gpu-name "sm_$sm" \
		    -o "$W/$sm.native" "$W/target.ptx" &&
		    "$OD" --extract-code "$W/$sm.code" "$W/$sm.native" &&
		    grep -aq '^entry probe ' "$W/$sm.code" &&
		    cmp -s "$W/$sm.expected" "$W/$sm.code"
		expect_rc "sm_$sm native load/add/store image round-trips" $? 0
	fi
done
for suffix in '/bad' '/' 'x// comment' 'a// comment'; do
	sed "s|^\.target .*|.target sm_121$suffix|" "$W/target.ptx" >"$W/bad-target.ptx"
	rm -f "$W/bad-target.cubin" || exit 99
	"$PT" --gpu-name sm_121 -o "$W/bad-target.cubin" "$W/bad-target.ptx" \
	    >"$W/bad-target.out" 2>"$W/bad-target.err"
	[ "$?" -eq 1 ] && [ ! -e "$W/bad-target.cubin" ] &&
	    grep -Fq 'does not match --gpu-name sm_121' "$W/bad-target.err"
	expect_rc "a target suffix of $suffix still fails the architecture check" $? 0
done
FX_LOG=$W/fxlog.8 "$PT" --gpu-name sm_120 -o "$W/in.cubin" "$W/vadd.ptx" >/dev/null 2>&1
[ "$(sed -n 2p "$W/fxlog.8")" = "$PTX_SHA" ]
expect_rc "the helper reads the PTX on its standard input, unchanged" $? 0
for accepted in -m64 --dont-merge-basicblocks --return-at-end --warn-on-spills -warn-on-spills \
    --allow-expensive-optimizations --allow-expensive-optimizations=true -allow-expensive-optimizations=false \
    --device-debug --generate-line-info; do
	"$PT" $accepted --gpu-name sm_120 -o "$W/acc.cubin" "$W/vadd.ptx" >/dev/null 2>"$W/acc.err"
	expect_rc "ptxas accepts $accepted" $? 0
done

# ---- the trace ---------------------------------------------------------------
: >"$W/trace.jsonl"
CUDA_NATIVE_TRACE=$W/trace.jsonl "$PT" --gpu-name sm_120 -o "$W/tr.cubin" "$W/vadd.ptx" >/dev/null 2>&1
CUDA_NATIVE_TRACE=$W/trace.jsonl FX_REFUSE=x "$PT" --ptx-only-on-refusal --gpu-name sm_120 -o "$W/tr2.cubin" "$W/vadd.ptx" >/dev/null 2>&1
python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$CN/schema/nvptxas-trace-2.schema.json" "$W/trace.jsonl" >"$W/trace.val" 2>&1
expect_rc "the trace records validate against nvptxas-trace-2" $? 0
python3 -I - "$W/trace.jsonl" <<'PY'
import json, sys
r = [json.loads(l) for l in open(sys.argv[1], encoding="utf-8") if l.strip()]
assert len(r) == 2 and r[0]["tool"] == "nvptxas" and r[0]["schema"] == 2
assert r[0]["kernels"] == 1 and r[0]["kernel_code_bytes"] == 416 and r[0]["ptx_only"] is False
assert r[1]["kernels"] == 0 and r[1]["kernel_code_bytes"] == 0 and r[1]["ptx_only"] is True
PY
expect_rc "the trace says how many kernels and bytes of code, and when the cubin is PTX only" $? 0
: >"$W/trace-none.jsonl"
FX_REFUSE=x CUDA_NATIVE_TRACE=$W/trace-none.jsonl "$PT" --gpu-name sm_120 -o "$W/tr3.cubin" "$W/vadd.ptx" >/dev/null 2>&1
[ ! -s "$W/trace-none.jsonl" ]
expect_rc "a failed run leaves no trace record" $? 0

# ---- a corrupt cubin is refused by every reader ---------------------------------
python3 -I - "$W/vadd.cubin" "$W" <<'PY'
import sys
data = open(sys.argv[1], "rb").read()
w = sys.argv[2]
hdr_end = data.index(b"---\n") + 4
def put(name, blob):
    open("%s/bad-%s.cubin" % (w, name), "wb").write(blob)
put("ptx", data[:-3] + bytes([data[-3] ^ 1]) + data[-2:])
put("code", data[:hdr_end + 40] + bytes([data[hdr_end + 40] ^ 1]) + data[hdr_end + 41:])
put("short", data[:hdr_end + 10])
put("long", data + b"x")
put("magic", b"CUDA-NATIVE-CUBIN 3\n" + data[20:])
put("arch", data.replace(b"arch=sm_120\n", b"arch=sm_12x\n", 1))
put("order", data.replace(b"arch=sm_120\nptx-version=8.7\n", b"ptx-version=8.7\narch=sm_120\n", 1))
put("version", data.replace(b"ptx-version=8.7", b"ptx-version=8_7", 1))
put("sha", data.replace(b"ptx-sha256=", b"ptx-sha256=Z", 1))
put("opt", data.replace(b"opt-level=3", b"opt-level=9", 1))
put("huge", data.replace(b"code-bytes=466", b"code-bytes=99999999999", 1))
put("nosep", data.replace(b"---\n", b"--x\n", 1))
put("trunc-header", data[:30])
put("ctl", data.replace(b"compiler=nvptx-compile", b"compiler=\x1b]52;c;QQ==\x07", 1))
put("magic-only", b"CUDA-NATIVE-CUBIN 2\n")
put("empty-ptx", data[:hdr_end].replace(b"ptx-bytes=%d" % (len(open(sys.argv[1], "rb").read()) - hdr_end - 466), b"ptx-bytes=0", 1))
PY
for name in ptx code short long magic arch order version sha opt huge nosep trunc-header empty-ptx ctl magic-only; do
	"$OD" "$W/bad-$name.cubin" >"$W/bad.out" 2>"$W/bad.err"
	rc=$?
	[ $rc -ne 0 ] && [ ! -s "$W/bad.out" ] && [ -s "$W/bad.err" ]
	expect_rc "cuda-objdump refuses a cubin with a bad $name" $? 0
done
"$OD" "$W/bad-ptx.cubin" 2>&1 | grep -Fq 'the PTX of the cubin does not match its digest'
expect_rc "the refusal names the PTX digest" $? 0
"$OD" "$W/bad-code.cubin" 2>&1 | grep -Fq 'the code of the cubin does not match its digest'
expect_rc "the refusal names the code digest" $? 0
"$OD" "$W/bad-order.cubin" 2>&1 | grep -Fq 'missing, malformed or out of order'
expect_rc "the refusal names a header line out of order" $? 0
"$OD" "$W/bad-arch.cubin" 2>&1 | grep -Fq 'not sm_<N>'
expect_rc "the refusal names a bad architecture" $? 0
"$OD" --extract-ptx "$W/x.ptx" "$W/bad-ptx.cubin" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/x.ptx" ]
expect_rc "a corrupt cubin gives up no PTX" $? 0
"$OD" --extract-ptx "$W/x.ptx" "$W/vadd.ptx" >/dev/null 2>"$W/xp.err"
rc=$?
[ $rc -ne 0 ] && grep -Fq 'take a cuda-native cubin' "$W/xp.err"
expect_rc "--extract-ptx of a file that is not a cubin is refused" $? 0
"$OD" --extract 0 "$W/x.bin" "$W/vadd.cubin" >/dev/null 2>"$W/xc.err"
rc=$?
[ $rc -eq 2 ] && grep -Fq 'a cubin has --extract-ptx and --extract-code' "$W/xc.err"
expect_rc "--extract of a cubin points at --extract-ptx and --extract-code" $? 0
"$OD" --extract-ptx "$W/x.ptx" --json "$W/vadd.cubin" >/dev/null 2>"$W/xj.err"
rc=$?
[ $rc -eq 2 ] && grep -Fq 'cannot be combined' "$W/xj.err"
expect_rc "--extract-ptx with --json is refused" $? 0
"$OD" --extract-ptx >/dev/null 2>"$W/xn.err"
rc=$?
[ $rc -eq 2 ] && grep -Fq 'option requires one argument, once: --extract-ptx' "$W/xn.err"
expect_rc "--extract-ptx without an output is a usage error" $? 0

# ---- nvfatbin takes a cubin of version 2 and checks it ------------------------
"$FB" -64 --create "$W/two.fatbin" --image3=kind=elf,sm=120,file="$W/vadd.cubin" \
    --image3=kind=ptx,sm=120,file="$W/vadd.ptx" >"$W/fb.out" 2>"$W/fb.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$W/two.fatbin" ]
expect_rc "nvfatbin takes the cubin of ptxas as an elf member" $? 0
"$OD" "$W/two.fatbin" >"$W/fbod.out" 2>&1
grep -Fq '[0] cubin arch=sm_120' "$W/fbod.out" && grep -Fq '[1] ptx arch=sm_120' "$W/fbod.out"
expect_rc "the container lists the compiled member and the PTX member" $? 0
"$OD" --extract 0 "$W/m0.cubin" "$W/two.fatbin" >/dev/null 2>&1 && cmp -s "$W/m0.cubin" "$W/vadd.cubin"
expect_rc "the compiled member comes out of the container as the cubin that went in" $? 0
"$OD" "$W/m0.cubin" >/dev/null 2>&1
expect_rc "and cuda-objdump reads it again" $? 0
"$FB" -64 --create "$W/mism.fatbin" --image3=kind=elf,sm=90,file="$W/vadd.cubin" >/dev/null 2>"$W/mism.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/mism.fatbin" ] && grep -Fq 'is for sm_120 but its image says sm=90' "$W/mism.err" &&
    grep -Fq 'must name the same architecture' "$W/mism.err"
expect_rc "nvfatbin refuses a cubin whose architecture is not the sm= of its image, naming both" $? 0
"$FB" -64 --create "$W/bad.fatbin" --image3=kind=elf,sm=120,file="$W/bad-code.cubin" >/dev/null 2>"$W/fbc.err"
grep -Fq 'the code of the cubin does not match its digest' "$W/fbc.err"
expect_rc "nvfatbin says why a cubin is refused" $? 0
for name in ptx code short sha; do
	"$FB" -64 --create "$W/bad.fatbin" --image3=kind=elf,sm=120,file="$W/bad-$name.cubin" >/dev/null 2>"$W/fbb.err"
	rc=$?
	[ $rc -eq 1 ] && grep -Fq 'not a cuda-native cubin' "$W/fbb.err" && [ ! -e "$W/bad.fatbin" ]
	expect_rc "nvfatbin refuses a cubin with a bad $name" $? 0
done
printf 'CUDA-NATIVE-STUB-CUBIN 1\nold\n' >"$W/old-stub.cubin"
"$FB" -64 --create "$W/old.fatbin" --image3=kind=elf,sm=120,file="$W/old-stub.cubin" >/dev/null 2>&1
expect_rc "nvfatbin still takes the placeholder cubin of version 1 (existing fat binaries)" $? 0

# ---- the C unit test of the cubin reader ---------------------------------------
$CC -std=gnu11 -O2 -Wall -Wextra -Werror -fuse-ld=lld -I"$B" -I"$SRC/tests/cuda-native" -o "$BIN/cncubin_test" \
    "$SRC/tests/cuda-native/cncubin_test.c" "$B/cncubin.c" "$B/cncubin_write.c" "$B/cnfatbin_sha256.c" \
    >"$W/build-unit.log" 2>&1
rc=$?
expect_rc "the unit test of the cubin reader builds with -Werror" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/build-unit.log"
if [ $rc -eq 0 ]; then
	"$BIN/cncubin_test" >"$W/unit.out" 2>&1
	rc=$?
	sed -n '1,40p' "$W/unit.out" | grep -v '^ok ' | sed -n 1,20p
	expect_rc "the unit test of the cubin reader passes" $rc 0
fi

# ---- a module with no kernel (CMake's compiler identification) -------------
# CMake identifies a CUDA compiler by compiling a source with no kernel in it
# for each architecture; the PTX holds no .entry.  ptxas writes a cubin for
# it without asking the helper, which refuses a module with no kernel; a
# kernel named only in a comment does not count.
cat >"$W/nokernel.ptx" <<'EOF2'
// a .entry in a comment is not a kernel
.version 8.7
.target sm_120
.address_size 64

/*
.entry old_kernel()
*/
.func helper()
{
	ret;	// .entry again
}
/* .visible .entry at_the_end_of_a_comment */
EOF2
rm -f "$W/nokernel.log" "$W/nokernel.cubin"
FX_REFUSE="nvptx-compile: the module has no kernel" FX_LOG="$W/nokernel.log" \
    "$PT" -m64 -O0 -v --gpu-name sm_120 --output-file "$W/nokernel.cubin" "$W/nokernel.ptx" >"$W/nk.out" 2>"$W/nk.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$W/nokernel.cubin" ]
expect_rc "ptxas assembles a module with no kernel without the helper" $? 0
[ ! -e "$W/nokernel.log" ]
expect_rc "the helper was not run for the module with no kernel" $? 0
"$OD" "$W/nokernel.cubin" >"$W/nk-od.out" 2>"$W/nk-od.err"
expect_rc "cuda-objdump reads the cubin of a module with no kernel" $? 0
grep -Fq "ptxas info    : no .entry in $W/nokernel.ptx" "$W/nk.err"
expect_rc "-v says on the standard error that the module has no kernel" $? 0
FX_REFUSE="nvptx-compile: the module has no kernel" "$PT" -m64 --gpu-name sm_120 --output-file "$W/nokernel-q.cubin" "$W/nokernel.ptx" >"$W/nkq.out" 2>"$W/nkq.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/nkq.err" ]
expect_rc "without -v the module with no kernel is assembled in silence" $? 0
# A kernel the scan can see goes to the helper however the directive is
# spelled, so a refusal there is the helper's.
for form in '.visible .entry k()' '.visible.entry k()' '.entry k()' '.weak .entry k()'; do
	printf '.version 8.7\n.target sm_120\n.address_size 64\n/* a comment */\n%s\n{\n\tret;\n}\n' "$form" >"$W/kform.ptx"
	FX_REFUSE="nvptx-compile: asked on purpose" "$PT" --gpu-name sm_120 --output-file "$W/kform.cubin" "$W/kform.ptx" >"$W/kf.out" 2>"$W/kf.err"
	rc=$?
	[ $rc -eq 1 ] && grep -Fq 'asked on purpose' "$W/kf.err"
	expect_rc "the helper is asked about a module that spells its kernel: $form" $? 0
done
FX_REFUSE="nvptx-compile: refused on purpose" "$PT" --gpu-name sm_120 --output-file "$W/withk.cubin" "$W/vadd.ptx" >"$W/wk.out" 2>"$W/wk.err"
rc=$?
[ $rc -eq 1 ] && grep -Fq 'refused on purpose' "$W/wk.err"
expect_rc "a module with a kernel still goes to the helper and its refusal fails the build" $? 0

# The scan skips comments and strings, and it reads a directive as a word.  A
# comment mark inside a string (a .file path) does not start a comment and
# hide a kernel; .entry_x is not a kernel; the last bytes of a file count; an
# unterminated block comment hides what follows it and ends the scan.
for case in 'file-star:.file 1 "/src/*.cu"\n.visible .entry k()' \
    'file-slashes:.file 1 "http://x/a.cu"\n.entry k()' \
    'escaped-quote:.file 1 "a\\"/*b"\n.entry k()' \
    'escaped-newline:.file 1 "a\\\n.entry k()' \
    'last-bytes:.entry'; do
	name=${case%%:*}
	printf '.version 8.7\n.target sm_120\n.address_size 64\n' >"$W/c-$name.ptx"
	printf "${case#*:}" >>"$W/c-$name.ptx"
	FX_REFUSE="nvptx-compile: asked on purpose" "$PT" --gpu-name sm_120 --output-file "$W/c-$name.cubin" "$W/c-$name.ptx" >"$W/c.out" 2>"$W/c.err"
	rc=$?
	[ $rc -eq 1 ] && grep -Fq 'asked on purpose' "$W/c.err"
	expect_rc "the helper is asked about a module whose kernel the scan must not miss: $name" $? 0
done
for case in 'entry-word:.entry_x k()' 'unterminated:/* .entry k()' \
    'string-entry:.file 1 ".entry"'; do
	name=${case%%:*}
	printf '.version 8.7\n.target sm_120\n.address_size 64\n' >"$W/n-$name.ptx"
	printf '%s\n' "${case#*:}" >>"$W/n-$name.ptx"
	rm -f "$W/n.log"
	FX_REFUSE="nvptx-compile: the module has no kernel" FX_LOG="$W/n.log" "$PT" --gpu-name sm_120 --output-file "$W/n-$name.cubin" "$W/n-$name.ptx" >"$W/n.out" 2>"$W/n.err"
	rc=$?
	[ $rc -eq 0 ] && [ ! -e "$W/n.log" ] && [ -s "$W/n-$name.cubin" ]
	expect_rc "a module with no kernel is assembled without the helper: $name" $? 0
done

# ---- the manuals -----------------------------------------------------------------
for man in nvptxas.1 cuda-objdump.1 nvptxas.5; do
	[ -f "$CN/man/$man" ] || { bad "the manual $man exists"; continue; }
	mandoc -T lint -W warning "$CN/man/$man" >"$W/mandoc.out" 2>&1
	rc=$?
	[ $rc -eq 0 ] && [ ! -s "$W/mandoc.out" ]
	expect_rc "$man is mandoc -T lint -W warning clean" $? 0
	[ -s "$W/mandoc.out" ] && sed -n 1,10p "$W/mandoc.out"
done
for opt in m64 O0 O1 O2 O3 g lineinfo v maxrregcount -warn-on-spills \
    -allow-expensive-optimizations -dont-merge-basicblocks -return-at-end \
    -ptx-only-on-refusal -gpu-name -output-file -version -json -device-debug \
    -generate-line-info -verbose -maxrregcount; do
	grep -Fq "Fl $opt" "$CN/man/nvptxas.1"
	expect_rc "nvptxas(1) documents -$opt" $? 0
done
for env in CUDA_NATIVE_PTX_COMPILER CUDA_NATIVE_PTX_TIMEOUT_MS CUDA_NATIVE_TRACE; do
	grep -Fq "$env" "$CN/man/nvptxas.1"
	expect_rc "nvptxas(1) documents $env" $? 0
done
grep -Fq 'CUDA-NATIVE-CUBIN 2' "$CN/man/nvptxas.5" && grep -Fq 'code-sha256' "$CN/man/nvptxas.5"
expect_rc "nvptxas(5) documents the cubin format" $? 0
grep -Fq '### ptxas, the PTX assembler' "$SRC/README.md" && grep -Fq -- '--ptx-only-on-refusal' "$SRC/README.md"
expect_rc "the README has a ptxas section" $? 0

finish
