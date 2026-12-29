#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh - the cuda-native SDK tree, on a FRESH COPY of the STAGED content (checkout-index;
# after a commit that is the commit).  Stage new files before running it.
# No GPU and no driver are needed: it checks that a clang 21 or later with the
# NVPTX target (the CloudBSD base clang, else the llvm21 port) accepts our
# --cuda-path tree and emits PTX for sm_120 and sm_121.
#
# Steps:
# - provenance of every file and the man page lint; these need no clang;
# - mksdk.sh builds the tree, keeps a failed run from leaving anything, and
#   refuses bad output directories and a clang that is too old or has no
#   NVPTX; version.json records the clang (fixture clangs);
# - the SDK headers compile INT_MAX and texture-object probes against an
#   unpatched clang 21 resource directory, and mutants of the tree fail them;
# - clang finds the installation and includes every header of the tree;
# - device PTX for sm_120, sm_121, sm_120a, sm_121a from two kernels, checked
#   for target, version, entry and instructions;
# - host objects, full compiles for one or two architectures, a linked launch
#   that returns cudaErrorNotSupported, and schema-validated tool traces;
# - mutants of the tree and of the sources that the checks must notice.
#
# Every check prints "ok", "FAIL" or "skip".  The summary counts all three.
# Exit status: the number of failures
# (at most 76, so it never reads as 77), 77 when no clang 21 with NVPTX is
# found and every check that ran passed (the checks that need it were
# skipped, with the remedy), 99 when the setup failed (no fresh copy).
# Run: sh tests/cuda_native_toolchain_test.sh
# Env: CUDA_NATIVE_CLANG (a clang++; default: the SDK's own search, see
# lib/cuda-native/tools/cuda-native-clang.sh), TMPDIR (scratch, default /tmp).
# CUDA_NATIVE_TEST_CLANG21_RD names the unpatched clang 21 resource directory
# for the header probes (default: the chosen clang's own when it is 21, else
# /usr/lib/clang/21).
# CUDA_NATIVE_TEST_CHILD=1 marks a child run, which never starts another.
# CUDA_NATIVE_TEST_REPO overrides REPO for a child run from the staged copy.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=${CUDA_NATIVE_TEST_REPO:-$(CDPATH= cd -- "$HERE/.." && pwd)}
W=$(mktemp -d "${TMPDIR:-/tmp}/cuda-native-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
SKIP=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
# skip_check NAME: record and print a skip without counting it as a pass.
# Time: O(1).  Space: O(1).
skip_check() { SKIP=$((SKIP + 1)); printf 'skip %s\n' "$1"; }
# expect_rc NAME RC WANT: rc captured by the caller on its own line before.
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
rc=$?
expect_rc "fresh copy of the staged tree" $rc 0
[ -f "$SRC/lib/cuda-native/mksdk.sh" ] && [ -f "$SRC/tests/cuda-native/vector_add.cu" ]
rc=$?
expect_rc "the fresh copy holds mksdk.sh and the test kernels" $rc 0
if [ $rc -ne 0 ]; then
	echo "The test runs on the staged tree: stage the files first" \
	    "(git add lib/cuda-native tests/cuda-native tests/cuda_native_toolchain_test.sh)." >&2
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	exit 99
fi
CN=$SRC/lib/cuda-native
K=$SRC/tests/cuda-native

# ---- provenance (no LLVM needed) -----------------------------------------
# provenance PATH: PATH is a file or a directory.  Record each file that
# lacks our BSD-2 header, names NVIDIA Corporation, or carries a copyright
# line other than ours, and each entry that is not a regular file or a
# directory (a symbolic link could point at a toolkit file).  Only immediate
# schema/*.schema.json children of the cuda-native root passed as PATH are
# exempt from the comment header; those files must instead parse as JSON.
# Exit 0 when nothing is recorded, 1 when something is, 2 when unreadable.
# Time: O(total size under PATH).  Space: O(files).
provenance() {
	: >"$W/prov.out"
	find "$1" ! -type f ! -type d >"$W/prov.odd" || return 2
	[ -s "$W/prov.odd" ] &&
	    sed 's/^/not a regular file: /' "$W/prov.odd" >>"$W/prov.out"
	find "$1" -type f | sort >"$W/prov.files" || return 2
	while IFS= read -r f; do
		[ -r "$f" ] || return 2
		# grep: 0 found, 1 not found, anything else is an error.
		grep -q 'SPDX-License-Identifier: BSD-2-Clause' "$f"
		g1=$?
		grep -q 'Copyright (c) 2026 REVYTECH, Inc\.' "$f"
		g2=$?
		grep -Eiq 'nvidia[[:space:]]+corp' "$f"
		g3=$?
		grep -Ei 'copyright|\(c\)|©' "$f" >"$W/prov.all"
		g4=$?
		[ $g1 -le 1 ] && [ $g2 -le 1 ] && [ $g3 -le 1 ] && [ $g4 -le 1 ] || return 2
		relative=${f#"$1"/}
		schema_file=0
		case $relative in
		schema/*.schema.json)
			case ${relative#schema/} in
			*/*) ;;
			*) schema_file=1 ;;
			esac
			;;
		esac
		if [ "$schema_file" -eq 1 ]; then
			python3 -I -c 'import json, sys; json.load(open(sys.argv[1], encoding="utf-8"))' "$f" \
			    >/dev/null 2>&1 ||
			    echo "invalid JSON schema: ${f#$SRC/}" >>"$W/prov.out"
		else
			[ $g1 -eq 0 ] && [ $g2 -eq 0 ] ||
			    echo "no REVYTECH BSD-2 header: ${f#$SRC/}" >>"$W/prov.out"
		fi
		[ $g3 -eq 0 ] &&
		    echo "names NVIDIA Corporation: ${f#$SRC/}" >>"$W/prov.out"
		grep -v 'Copyright (c) 2026 REVYTECH, Inc\.' "$W/prov.all" >"$W/prov.line"
		[ -s "$W/prov.line" ] &&
		    echo "other copyright line in ${f#$SRC/}: $(sed -n 1p "$W/prov.line")" >>"$W/prov.out"
	done <"$W/prov.files"
	[ ! -s "$W/prov.out" ]
}
provenance "$CN"
rc=$?
expect_rc "lib/cuda-native: our BSD-2 header everywhere, no NVIDIA or other copyright" $rc 0
[ $rc -eq 0 ] || sed -n 1,10p "$W/prov.out"
provenance "$K"
rc=$?
expect_rc "tests/cuda-native: the same" $rc 0
# This script names the patterns it looks for, so only its header (the first
# three lines) is checked.
sed -n 1,3p "$SRC/tests/cuda_native_toolchain_test.sh" >"$W/self.sh"
provenance "$W/self.sh"
expect_rc "this test carries our BSD-2 header" $? 0

# The check must catch a foreign copyright in any spelling.
cp -R "$CN" "$W/prov-m"
printf '/* COPYRIGHT 2024 NVIDIA Corp. */\n' >>"$W/prov-m/sdk/include/cuda.h"
provenance "$W/prov-m"
rc=$?
expect_rc "mutant: a planted NVIDIA copyright is caught" $rc 1
rm -rf "$W/prov-m"
cp -R "$CN" "$W/prov-m"
sed -i '' '/SPDX-License-Identifier/d' "$W/prov-m/mksdk.sh"
provenance "$W/prov-m"
rc=$?
expect_rc "mutant: mksdk.sh without its licence header is caught" $rc 1
rm -rf "$W/prov-m"
cp -R "$CN" "$W/prov-m"
ln -s /etc/passwd "$W/prov-m/sdk/include/linked.h"
provenance "$W/prov-m"
rc=$?
expect_rc "mutant: a symbolic link among the headers is caught" $rc 1
rm -rf "$W/prov-m"
cp -R "$CN" "$W/prov-m"
printf '{not JSON}\n' >"$W/prov-m/schema/bad.schema.json"
provenance "$W/prov-m"
rc=$?
[ $rc -eq 1 ] && grep -q 'invalid JSON schema: .*schema/bad.schema.json' "$W/prov.out"
expect_rc "mutant: malformed JSON in the narrow schema exemption is caught" $? 0
rm -rf "$W/prov-m"
cp -R "$CN" "$W/prov-m"
printf '{}\n' >"$W/prov-m/sdk/include/not-a-schema.schema.json"
provenance "$W/prov-m"
rc=$?
[ $rc -eq 1 ] && grep -q 'no REVYTECH BSD-2 header: .*sdk/include/not-a-schema.schema.json' "$W/prov.out"
expect_rc "mutant: the schema suffix outside schema/ does not exempt a header" $? 0
rm -rf "$W/prov-m"

# ---- man page (no LLVM needed) ---------------------------------------------
MAN=$CN/man/cuda-native-toolchain.7
# The man page states the failure cap of finish(); keep them the same.
cap=$(sed -n 's/^	\[ "\$FAIL" -le \([0-9]*\) \] || FAIL=\1$/\1/p' "$SRC/tests/cuda_native_toolchain_test.sh")
[ -n "$cap" ] && [ "$cap" -lt 77 ] && grep -q "capped at $cap" "$MAN" &&
    grep -q "^# (at most $cap," "$SRC/tests/cuda_native_toolchain_test.sh"
expect_rc "the man page and test header state the failure cap of this test (${cap:-none})" $? 0
mandoc -T lint -W warning "$MAN" >"$W/mandoc.out" 2>&1
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/mandoc.out" ]
expect_rc "cuda-native-toolchain.7 is mandoc -T lint -W warning clean" $? 0
[ -s "$W/mandoc.out" ] && sed -n 1,10p "$W/mandoc.out"
python3 -I - "$SRC/lib/libcudart/man/libcudart.3" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    text = f.read()
paragraph = text.split("For a kernel launch written", 1)[1].split(".Pp", 1)[0]
words = ("__cudaPushCallConfiguration", "device stub",
         "__cudaPopCallConfiguration", "cudaLaunchKernel")
positions = [paragraph.find(word) for word in words]
assert all(pos >= 0 for pos in positions)
assert positions == sorted(positions) and len(set(positions)) == len(positions)
PY
expect_rc "libcudart.3 documents push, device stub, pop, then launch" $? 0
python3 -I - "$MAN" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    text = f.read()
synopsis = text.split(".Nm clang++", 2)[2].split(".Sh DESCRIPTION", 1)[0]
for option in (".Fl L Ns Ar outdir/lib64", ".Fl l Ns Cm cudart",
               ".Fl Wl,-rpath, Ns Qq $PWD/ Ns Ar outdir/lib64"):
    assert option in synopsis, option
PY
expect_rc "the full-link SYNOPSIS supplies library path, libcudart and rpath" $? 0
grep -q '^\.Op Fl m64$' "$CN/man/nvptxas.1"
expect_rc "nvptxas(1) marks -m64 as an optional compatibility flag" $? 0
grep -q '^\.Op Fl 64$' "$CN/man/nvfatbin.1"
expect_rc "nvfatbin(1) marks -64 as an optional compatibility flag" $? 0
! grep -q 'schema-checked' "$MAN" && grep -q 'events that conform to' "$MAN"
expect_rc "the runtime manual says trace events conform to, not are checked by, a schema" $? 0

# ---- the rest needs a clang 21 with NVPTX -----------------------------------
# The minimum version is the one the shell helper enforces; the C helper and
# the manual state the same number.
clang_min=$(sed -n 's/^CN_CLANG_MIN=\([0-9][0-9]*\)$/\1/p' "$CN/tools/cuda-native-clang.sh")
if [ -z "$clang_min" ]; then
	bad "cuda-native-clang.sh states CN_CLANG_MIN"
	finish
fi
# The port the remedy names: a clang 21 works, a stock FreeBSD installs this one.
clang_pkg=$(sed -n 's/^CN_CLANG_PKG=\([0-9][0-9]*\)$/\1/p' "$CN/tools/cuda-native-clang.sh")
[ -n "$clang_pkg" ] && [ "$clang_pkg" -ge "$clang_min" ]
expect_rc "cuda-native-clang.sh names the port of the remedy ($clang_pkg), not older than the minimum" $? 0
c_clang_min=$(sed -n 's/^#define CN_CLANG_MIN_MAJOR \([0-9][0-9]*\)$/\1/p' "$CN/fatbin/cn_clang.h")
[ -n "$c_clang_min" ] && [ "$c_clang_min" = "$clang_min" ]
expect_rc "the C helper cn_clang.h and the shell helper state the same clang minimum ($clang_min)" $? 0
man_clang_min=$(sed -n 's/^The compiler is clang \([0-9][0-9]*\) or later with the NVPTX target\.$/\1/p' "$MAN")
[ -n "$man_clang_min" ] && [ "$man_clang_min" = "$clang_min" ]
expect_rc "the man page clang minimum equals CN_CLANG_MIN ($clang_min)" $? 0
man_status=$(mandoc -T ascii "$MAN" | col -b | sed -n '/^EXIT STATUS$/,/^EXAMPLES$/p' | tr '\n' ' ' | sed 's/  */ /g')
printf '%s\n' "$man_status" |
    grep -Fq 'With --check-clang, mksdk.sh exits 0 when a usable clang is found and 2 otherwise, including a usage error.' &&
    ! printf '%s\n' "$man_status" | grep -Fq 'Both outcomes print'
expect_rc "the man page documents the --check-clang outcome once" $? 0
mandoc -T ascii "$MAN" | col -b | tr '\n' ' ' | sed 's/  */ /g' | grep -Fq "pkg install llvm$clang_pkg" &&
    grep -Fq 'pkg install llvm$CN_CLANG_PKG' "$CN/tools/cuda-native-clang.sh" &&
    grep -Fq "pkg install llvm$clang_pkg" "$CN/fatbin/cn_clang.c" &&
    grep -Fq "pkg install llvm$clang_pkg" "$SRC/README.md" &&
    grep -Fq "pkg install llvm$clang_pkg" "$SRC/Makefile" &&
    grep -Fq "pkg install llvm$clang_pkg" "$CN/pkg-message"
expect_rc "the stock-FreeBSD remedy (pkg install llvm$clang_pkg) is in the manual, both helpers, the README, the Makefile and pkg-message" $? 0

# clang_decision MKSDK OUTFILE: classify the --check-clang answer as run, skip
# or broken; stdout goes to OUTFILE and stderr to OUTFILE.err.  A skip is
# exit 2, nothing on stdout, and a diagnostic that starts with "mksdk: ".
# Time: O(check-clang output).  Space: O(1) beyond its output files.
clang_decision() {
	_cd_mksdk=$1
	_cd_out=$2
	sh "$_cd_mksdk" --check-clang >"$_cd_out" 2>"$_cd_out.err"
	_cd_rc=$?
	if [ "$_cd_rc" -eq 0 ] && [ "$(wc -l <"$_cd_out")" -eq 1 ] &&
	    grep -Eq '^clang: .* [0-9]+\.[0-9]+\.[0-9]+$' "$_cd_out"; then
		printf 'run\n'
	elif [ "$_cd_rc" -eq 2 ] && [ ! -s "$_cd_out" ] &&
	    grep -q '^mksdk: ' "$_cd_out.err"; then
		printf 'skip\n'
	else
		printf 'broken\n'
	fi
}

# A syntax error also exits 2; it must never turn into a no-clang skip.  The
# helper is sourced at the top of mksdk.sh, so a broken helper stops it.
cp -R "$CN" "$W/cn-broken"
fi_line=$(grep -n -m 1 '^[[:space:]]*fi[[:space:]]*$' "$W/cn-broken/tools/cuda-native-clang.sh")
fi_line=${fi_line%%:*}
[ -n "$fi_line" ] && sed -i '' "${fi_line}d" "$W/cn-broken/tools/cuda-native-clang.sh"
sh -n "$W/cn-broken/tools/cuda-native-clang.sh" >"$W/broken-syntax.out" 2>&1
broken_syntax_rc=$?
broken_decision=$(clang_decision "$W/cn-broken/mksdk.sh" "$W/broken-clang.out")
[ -n "$fi_line" ] && [ "$broken_syntax_rc" -ne 0 ] && [ "$broken_decision" = broken ]
expect_rc "a syntactically broken clang helper makes --check-clang a failure, not a skip" $? 0

decision=$(clang_decision "$CN/mksdk.sh" "$W/clang-check.out")
case $decision in
skip)
	echo "skip: no clang $clang_min with the NVPTX target: $(sed 's/^mksdk: //' "$W/clang-check.out.err"); the checks below did not run"
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	[ "$FAIL" -eq 0 ] && exit 77
	finish
	;;
broken)
	bad "mksdk.sh --check-clang gives a usable answer"
	finish
	;;
run)
	;;
esac
CXX=$(sed -n 's/^clang: \(.*\) [0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*$/\1/p' "$W/clang-check.out")
# The LLVM tools (llvm-nm, llvm-readelf, ...) sit beside the clang.
LLVM=${CXX%/bin/clang++}
[ "$LLVM" != "$CXX" ] && [ -x "$LLVM/bin/clang" ]
expect_rc "the chosen clang++ ($CXX) has its clang beside it" $? 0
export LLVM

# ---- mklibs.sh and mksdk.sh ------------------------------------------------
# The libraries the tree carries are built first; mksdk.sh copies them.
sh "$CN/mklibs.sh" "$W/libs" >"$W/mklibs.log" 2>&1
rc=$?
expect_rc "mklibs.sh builds libcuda, libcudart, libcudart_static.a and libcudadevrt.a" $rc 0
if [ $rc -ne 0 ]; then
	sed -n 1,20p "$W/mklibs.log"
	finish
fi
sh "$CN/mklibs.sh" "$W/libs" >/dev/null 2>&1
expect_rc "mklibs.sh refuses a non-empty output directory" $? 2
sh "$CN/mklibs.sh" >/dev/null 2>&1
expect_rc "mklibs.sh refuses a missing argument" $? 2
mkdir "$W/libs-nolink-target" && ln -s libs-nolink-target "$W/libs-link"
sh "$CN/mklibs.sh" "$W/libs-link" >/dev/null 2>&1
expect_rc "mklibs.sh refuses a symbolic link" $? 2
# Negative: the tree is not built without the libraries it carries.
env -u CUDA_NATIVE_LIBDIR sh "$CN/mksdk.sh" "$W/sdk-nolibs" >/dev/null 2>"$W/nolibs.err"
rc=$?
[ $rc -eq 2 ] && grep -q 'CUDA_NATIVE_LIBDIR is not set' "$W/nolibs.err" &&
    grep -q 'mklibs.sh' "$W/nolibs.err" && [ ! -e "$W/sdk-nolibs" ]
expect_rc "mksdk.sh without CUDA_NATIVE_LIBDIR refuses, names mklibs.sh and builds nothing" $? 0
mkdir "$W/libs-partial"
cp "$W/libs/libcuda.so.1" "$W/libs/libcudart.so.13" "$W/libs-partial/"
CUDA_NATIVE_LIBDIR=$W/libs-partial sh "$CN/mksdk.sh" "$W/sdk-partial" >/dev/null 2>"$W/partial.err"
rc=$?
[ $rc -eq 2 ] && grep -q 'libcudart_static.a is missing' "$W/partial.err" && [ ! -e "$W/sdk-partial" ]
expect_rc "mksdk.sh with an incomplete library directory names the missing library and builds nothing" $? 0
CUDA_NATIVE_LIBDIR=$W/libs
export CUDA_NATIVE_LIBDIR
SDK=$W/sdk
sh "$CN/mksdk.sh" "$SDK" >"$W/mksdk.log" 2>&1
rc=$?
expect_rc "mksdk.sh builds the tree" $rc 0
if [ $rc -ne 0 ]; then
	sed -n 1,20p "$W/mksdk.log"
	finish
fi
[ -d "$SDK/include" ] && [ -f "$SDK/include/cuda.h" ] && [ -d "$SDK/bin" ] &&
    [ -s "$SDK/nvvm/libdevice/libdevice.10.bc" ]
expect_rc "the tree has include/, bin/ and libdevice.10.bc" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$CN/schema/cuda-native-version-3.schema.json" "$SDK/version.json" >"$W/version.schema" 2>&1
expect_rc "version.json validates against cuda-native-version-3" $? 0
# The record of the compiler is what the clang says, probed independently.
check_version=$("$CXX" --version | sed -n 's/.*clang version \([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\).*/\1/p' | sed -n 1p)
: >"$W/empty.cu"
"$CXX" -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 --cuda-device-only -nocudalib \
    -Wno-unknown-cuda-version -S -o "$W/empty.ptx" "$W/empty.cu" >/dev/null 2>&1
expect_rc "an empty CUDA file compiles to PTX with the chosen clang" $? 0
want_archs=
# Time: O(architectures x clang run).  Space: O(1).
for _a in sm_120 sm_120a sm_121 sm_121a; do
	"$CXX" -x cuda --cuda-path="$SDK" --cuda-gpu-arch=$_a --cuda-device-only -nocudalib \
	    -Wno-unknown-cuda-version -fsyntax-only "$W/empty.cu" >/dev/null 2>&1 &&
	    want_archs="$want_archs${want_archs:+,}$_a"
done
want_ptx=$(sed -n 's/^\.version \([0-9]*\.[0-9]*\)$/\1/p' "$W/empty.ptx" | sed -n 1p)
want_layout=$("$CXX" --target=nvptx64-nvidia-cuda -S -emit-llvm -x c /dev/null -o - |
    sed -n 's/^target datalayout = "\(.*\)"$/\1/p')
python3 -I - "$SDK/version.json" "$CXX" "$check_version" "$want_layout" "$want_ptx" "$want_archs" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
path, version, layout, ptx, archs = sys.argv[2:7]
major, minor, patch = (int(p) for p in version.split("."))
pmajor, pminor = (int(p) for p in ptx.split("."))
comp = doc["compiler"]
assert comp["path"] == path, comp["path"]
assert (comp["version"], comp["major"], comp["minor"], comp["patch"]) == (version, major, minor, patch), comp
assert comp["nvptx_datalayout"] == layout, comp["nvptx_datalayout"]
assert comp["ptx_version"] == {"string": ptx, "major": pmajor, "minor": pminor}, comp["ptx_version"]
assert comp["archs"] == archs.split(","), comp["archs"]
PY
expect_rc "version.json records the clang: path, version as numbers, nvptx64 data layout, architectures, PTX version" $? 0
[ -z "$(find "$(dirname "$SDK")" -maxdepth 1 -name '.mksdk.*')" ]
expect_rc "mksdk.sh leaves no build directory behind" $? 0

sh "$CN/mksdk.sh" "$SDK" >/dev/null 2>&1
expect_rc "mksdk.sh refuses a non-empty output directory" $? 2
sh "$CN/mksdk.sh" >/dev/null 2>&1
expect_rc "mksdk.sh refuses a missing argument" $? 2
sh "$CN/mksdk.sh" -x >/dev/null 2>&1
expect_rc "mksdk.sh refuses an unknown option" $? 2
sh "$CN/mksdk.sh" -h 2>/dev/null | grep -q '^usage: '
expect_rc "mksdk.sh -h prints usage on stdout" $? 0
: >"$W/afile"
sh "$CN/mksdk.sh" "$W/afile" >/dev/null 2>&1
expect_rc "mksdk.sh refuses an output path that is a file" $? 2
ln -s "$W/elsewhere" "$W/sdk-link"
sh "$CN/mksdk.sh" "$W/sdk-link" >/dev/null 2>&1
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/elsewhere" ]
expect_rc "mksdk.sh refuses a symbolic link and writes nothing through it" $? 0
mkdir "$W/elsewhere2"
ln -s "$W/elsewhere2" "$W/sdk-link2"
sh "$CN/mksdk.sh" "$W/sdk-link2/" >/dev/null 2>&1
rc=$?
[ $rc -eq 2 ] && [ -z "$(ls -A "$W/elsewhere2")" ] && [ -L "$W/sdk-link2" ]
expect_rc "mksdk.sh refuses a symbolic link given with a trailing slash" $? 0
mkdir "$W/sdk-empty"
sh "$CN/mksdk.sh" "$W/sdk-empty" >/dev/null 2>&1
rc=$?
[ $rc -eq 0 ] && [ -f "$W/sdk-empty/include/cuda.h" ]
expect_rc "mksdk.sh fills an existing empty directory" $? 0

# Fixture clangs, each one a script that stands in for clang++:
#   old19     a clang 19 that lists nvptx64 (too old);
#   nonvptx   a clang 21 whose target list has no nvptx64 (the base clang of
#             some FreeBSD base systems);
#   nover     lists nvptx64 and prints no version;
#   nolayout  lists nvptx64 and fails every compile for it;
#   noarch121 the real clang, except that it rejects sm_121 and sm_121a;
#   noarch    the real clang, except that it rejects every architecture;
#   noptx     the real clang, except that it writes no PTX .version;
#   badlayout the real clang, except that it prints another nvptx64 layout.
mkdir -p "$W/fx"
# fake_clang NAME VERSION NVPTX BODY: a script that answers --print-targets and
# --version, and runs BODY for anything else.
fake_clang() {
	{
		printf '#!/bin/sh\ncase "$1" in\n'
		printf -- '--print-targets) printf "  Registered Targets:\\n    x86-64 - 64-bit X86\\n'
		[ "$3" = yes ] && printf '    nvptx64 - NVIDIA PTX 64-bit\\n'
		printf '"; exit 0;;\n'
		printf -- '--version) [ -n "%s" ] && echo "clang version %s"; exit 0;;\nesac\n%s\n' "$2" "$2" "$4"
	} >"$W/fx/$1"
	chmod +x "$W/fx/$1"
}
fake_clang old19 19.1.7 yes 'exit 1'
fake_clang nonvptx 21.1.8 no 'exit 1'
fake_clang nover "" yes 'exit 1'
fake_clang short21 21.1 yes 'exit 1'
fake_clang stale 23.1.0 yes 'exit 1'
# An incompatible driver may advertise the same target and major as a usable one.
sh -c '
	. "$1"
	unset CUDA_NATIVE_CLANG
	CN_CLANG_BASE=$2
	CN_CLANG_PORTS=$3
	cuda_native_clang "$4" && [ "$CN_CLANG" = "$3" ]
' sh "$CN/tools/cuda-native-clang.sh" "$W/fx/stale" "$CXX" "$CN/sdk"
expect_rc "the default search passes over an NVPTX clang that rejects the SDK" $? 0
fake_clang nolayout 21.1.8 yes '[ "$1" = -fdriver-only ] && exit 0; echo "error: unknown target triple nvptx64-nvidia-cuda" >&2; exit 1'
# real_clang NAME CASEBODY: the real clang unless a case of CASEBODY matches
# the command line.
real_clang() {
	printf '#!/bin/sh\ncase " $* " in\n%s\n*) ;;\nesac\nexec "%s" "$@"\n' "$2" "$CXX" >"$W/fx/$1"
	chmod +x "$W/fx/$1"
}
real_clang noarch121 '*sm_121*) echo "error: unsupported CUDA gpu architecture: sm_121" >&2; exit 1;;'
real_clang noarch '*--cuda-gpu-arch=sm_1*) echo "error: unsupported CUDA gpu architecture" >&2; exit 1;;'
real_clang noptx '*" -S "*empty.cu*) echo "// no version"; exit 0;;'
real_clang badlayout '*--target=nvptx64*-emit-llvm*) echo "target datalayout = \"e-i64:64-v16:16-v32:32-n16:32:64\""; exit 0;;'
# hook_clang NAME ACTION: the real clang; after it has compiled libdevice.cu
# ACTION runs (it plants something where the tree is to go, or fails).
# mksdk.sh compiles libdevice.cu once per build mode, so ACTION must give the
# same result when it runs again.
hook_clang() {
	printf '#!/bin/sh\ncase "$*" in\n*libdevice.cu*) "%s" "$@" || exit 1\n%s\n;;\n*) exec "%s" "$@" ;;\nesac\n' \
	    "$CXX" "$2" "$CXX" >"$W/fx/$1"
	chmod +x "$W/fx/$1"
}

CUDA_NATIVE_CLANG=$W/fx/old19 sh "$CN/mksdk.sh" "$W/sdk-old" >/dev/null 2>"$W/old.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/sdk-old" ] && grep -q 'old19 is version 19' "$W/old.err" &&
    grep -Fq "no clang $clang_min or later with the NVPTX target" "$W/old.err" &&
    grep -Fq "the compiler must recognize this SDK CUDA version; on FreeBSD install devel/llvm$clang_pkg (pkg install llvm$clang_pkg), or set CUDA_NATIVE_CLANG to a clang++ with the NVPTX target" "$W/old.err"
expect_rc "mksdk.sh refuses a clang older than $clang_min and names the remedy" $? 0
CUDA_NATIVE_CLANG=$W/fx/nonvptx sh "$CN/mksdk.sh" "$W/sdk-nonvptx" >/dev/null 2>"$W/nonvptx.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/sdk-nonvptx" ] &&
    grep -Fq "no clang $clang_min with the NVPTX target (looked at: $W/fx/nonvptx)" "$W/nonvptx.err" &&
    grep -Fq "pkg install llvm$clang_pkg" "$W/nonvptx.err"
expect_rc "mksdk.sh refuses a clang without the NVPTX target (rc 2, one remedy)" $? 0
CUDA_NATIVE_CLANG=$W/fx/nover sh "$CN/mksdk.sh" "$W/sdk-nover" >/dev/null 2>"$W/nover.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/sdk-nover" ] && grep -q 'is version unknown' "$W/nover.err"
expect_rc "mksdk.sh refuses a clang whose version it cannot read" $? 0
CUDA_NATIVE_CLANG=$W/fx/missing sh "$CN/mksdk.sh" "$W/sdk-missing" >/dev/null 2>"$W/missing.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/sdk-missing" ] && grep -Fq "looked at: $W/fx/missing" "$W/missing.err"
expect_rc "mksdk.sh refuses a CUDA_NATIVE_CLANG that does not exist and tries no other clang" $? 0

# The test and other callers can ask mksdk.sh for the toolchain decision
# without parsing clang --version or creating an SDK tree.
mkdir "$W/checkclang"
(cd "$W/checkclang" && sh "$CN/mksdk.sh" --check-clang) >"$W/checkclang.out" 2>"$W/checkclang.err"
rc=$?
check_version=$("$CXX" --version | sed -n 's/.*clang version \([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\).*/\1/p' | sed -n 1p)
[ $rc -eq 0 ] && [ "$(wc -l <"$W/checkclang.out")" -eq 1 ] &&
    grep -qx "clang: $CXX $check_version" "$W/checkclang.out" &&
    [ -z "$(ls -A "$W/checkclang")" ]
expect_rc "--check-clang reports the real clang and its version, succeeds and creates nothing" $? 0
mkdir "$W/checkclang-old"
(cd "$W/checkclang-old" && CUDA_NATIVE_CLANG=$W/fx/old19 sh "$CN/mksdk.sh" --check-clang) \
    >"$W/checkclang-old.out" 2>"$W/checkclang-old.err"
rc=$?
[ $rc -eq 2 ] && [ ! -s "$W/checkclang-old.out" ] &&
    grep -q 'old19 is version 19' "$W/checkclang-old.err" &&
    [ -z "$(ls -A "$W/checkclang-old")" ]
expect_rc "--check-clang refuses clang 19 with the remedy and creates nothing" $? 0
CUDA_NATIVE_CLANG=$W/fx/nonvptx sh "$CN/mksdk.sh" --check-clang >"$W/checkclang-nv.out" 2>"$W/checkclang-nv.err"
rc=$?
[ $rc -eq 2 ] && [ ! -s "$W/checkclang-nv.out" ] &&
    grep -Fq "no clang $clang_min with the NVPTX target" "$W/checkclang-nv.err" &&
    grep -Fq "pkg install llvm$clang_pkg" "$W/checkclang-nv.err"
expect_rc "--check-clang with a clang that has no nvptx64 exits 2 with the remedy" $? 0
sh "$CN/mksdk.sh" --check-llvm >"$W/checkllvm.out" 2>"$W/checkllvm.err"
rc=$?
[ $rc -eq 2 ] && [ ! -s "$W/checkllvm.out" ] && grep -Fq -- '--check-llvm is now --check-clang' "$W/checkllvm.err"
expect_rc "the old --check-llvm spelling is refused and names --check-clang" $? 0
sh "$CN/mksdk.sh" --check-clang extra >/dev/null 2>&1
expect_rc "--check-clang refuses an extra argument" $? 2

# Run this test as a child with a clang that has no NVPTX to pin the skip
# contract.  The child uses the same staged sources and returns 77 after its
# no-clang checks.  A child never starts another child.
if [ "${CUDA_NATIVE_TEST_CHILD:-0}" = 1 ]; then
	ok "skip-contract children (child run: not repeated)"
else
	CUDA_NATIVE_TEST_CHILD=1 CUDA_NATIVE_TEST_REPO="$REPO" CUDA_NATIVE_CLANG="$W/fx/nonvptx" sh "$SRC/tests/cuda_native_toolchain_test.sh" >"$W/skip.out" 2>&1
	rc=$?
	[ $rc -eq 77 ] &&
	    grep -q "^skip: no clang $clang_min with the NVPTX target" "$W/skip.out" &&
	    grep -Fq "pkg install llvm$clang_pkg" "$W/skip.out"
	expect_rc "the no-clang skip names the required version and the remedy" $? 0
	grep -Eq '^[[:space:]]*CUDA_NATIVE_TEST_CHILD=1 CUDA_NATIVE_TEST_REPO="\$REPO" CUDA_NATIVE_CLANG="\$W/fx/nonvptx" sh "\$SRC/tests/cuda_native_toolchain_test\.sh"' \
	    "$SRC/tests/cuda_native_toolchain_test.sh" &&
	    grep -Eq '^REPO=\$\{CUDA_NATIVE_TEST_REPO:-' "$SRC/tests/cuda_native_toolchain_test.sh"
	expect_rc "the no-NVPTX child is explicitly marked as a child and receives its source repository" $? 0

	# A CUDA_NATIVE_CLANG that does not exist is also a named skip.
	CUDA_NATIVE_TEST_CHILD=1 CUDA_NATIVE_TEST_REPO="$REPO" CUDA_NATIVE_CLANG="$W/fx/missing" sh "$SRC/tests/cuda_native_toolchain_test.sh" >"$W/skip-missing.out" 2>&1
	rc=$?
	[ $rc -eq 77 ] &&
	    grep -Fq "looked at: $W/fx/missing" "$W/skip-missing.out"
	expect_rc "a missing CUDA_NATIVE_CLANG is a child skip, not a compile failure" $? 0
fi

mkdir -p "$W/fail1/sdk"
CUDA_NATIVE_CLANG=$W/fx/nolayout sh "$CN/mksdk.sh" "$W/fail1/sdk" >/dev/null 2>"$W/bad.err"
rc=$?
[ $rc -eq 1 ] && [ "$(ls -A "$W/fail1")" = sdk ] && [ -z "$(ls -A "$W/fail1/sdk")" ] &&
    grep -q 'unknown target triple' "$W/bad.err" && grep -q 'set CUDA_NATIVE_CLANG' "$W/bad.err"
expect_rc "a clang that cannot compile for nvptx64: rc 1, the cause and the remedy shown, nothing left" $? 0
CUDA_NATIVE_CLANG=$W/fx/nolayout sh "$CN/mksdk.sh" "$W/fail3/a/sdk" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/fail3" ]
expect_rc "a refused clang creates no parent directories" $? 0
mkdir "$W/fail2"
hook_clang clfail 'echo "libdevice: planted failure" >&2; exit 1'
CUDA_NATIVE_CLANG=$W/fx/clfail sh "$CN/mksdk.sh" "$W/fail2/sdk" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/fail2/sdk" ] && [ -z "$(ls -A "$W/fail2")" ]
expect_rc "a run that fails after the build directory exists leaves nothing behind" $? 0
mkdir "$W/fail4"
CUDA_NATIVE_CLANG=$W/fx/noarch sh "$CN/mksdk.sh" "$W/fail4/sdk" >/dev/null 2>"$W/noarch.err"
rc=$?
[ $rc -eq 1 ] && [ -z "$(ls -A "$W/fail4")" ] && grep -q 'accepts none of the architectures' "$W/noarch.err"
expect_rc "a clang that accepts no architecture of the tree is refused (rc 1, nothing left)" $? 0
mkdir "$W/fail5"
CUDA_NATIVE_CLANG=$W/fx/noptx sh "$CN/mksdk.sh" "$W/fail5/sdk" >/dev/null 2>"$W/noptx.err"
rc=$?
[ $rc -eq 1 ] && [ -z "$(ls -A "$W/fail5")" ] && grep -q 'writes no PTX .version' "$W/noptx.err"
expect_rc "a clang that writes no PTX .version is refused (rc 1, nothing left)" $? 0
sh "$CN/mksdk.sh" "$W/fail1/sdk" >/dev/null 2>&1
expect_rc "the same directory builds on the next run" $? 0

# OUT changes while the tree is built: a clang that compiles libdevice with the
# real one and then plants a directory, or a symbolic link, where the tree is
# to go.
# Time: O(1) per case.  Space: O(tree).
hook_clang cfile ": >\"$W/file/sdk\""
hook_clang crace "mkdir -p \"$W/race/sdk/held\""
hook_clang clink "mkdir -p \"$W/linked\"; [ -L \"$W/link/sdk\" ] || ln -s \"$W/linked\" \"$W/link/sdk\""
mkdir "$W/race" "$W/link"
CUDA_NATIVE_CLANG=$W/fx/crace sh "$CN/mksdk.sh" "$W/race/sdk" >/dev/null 2>"$W/race.err"
rc=$?
[ $rc -eq 1 ] && [ "$(ls -A "$W/race/sdk")" = held ] &&
    [ -z "$(find "$W/race" -name '.mksdk.*')" ] && grep -q 'no longer empty' "$W/race.err"
expect_rc "a directory filled during the build: rc 1, the tree is not put into it" $? 0
CUDA_NATIVE_CLANG=$W/fx/clink sh "$CN/mksdk.sh" "$W/link/sdk" >/dev/null 2>"$W/link.err"
rc=$?
[ $rc -eq 1 ] && [ -z "$(ls -A "$W/linked")" ] &&
    [ -z "$(find "$W/link" -name '.mksdk.*')" ] && grep -q 'symbolic link' "$W/link.err"
expect_rc "a symbolic link planted during the build: rc 1, nothing written through it" $? 0
# A file planted at OUT makes the rename fail: the failure is reported with
# the remedy, and the build directory is removed.
mkdir "$W/file"
CUDA_NATIVE_CLANG=$W/fx/cfile sh "$CN/mksdk.sh" "$W/file/sdk" >/dev/null 2>"$W/file.err"
rc=$?
[ $rc -eq 1 ] && [ -f "$W/file/sdk" ] && [ ! -s "$W/file/sdk" ] &&
    [ -z "$(find "$W/file" -name '.mksdk.*')" ] &&
    grep -q 'cannot put the tree at' "$W/file.err" && grep -q 'run mksdk.sh again' "$W/file.err" &&
    grep -q 'mv:' "$W/file.err"
expect_rc "a file planted during the build: rc 1, remedy and mv's own error, nothing left" $? 0

# Exercise the rename into a directory that appeared after the rmdir check.
# Fail closed: keep the caller's entry and any nested copy, and name the copy.
cp -R "$CN" "$W/cn-nested"
sed -i '' '/^if ! .*mv -h /i\
mkdir -p "$OUT/held"
' "$W/cn-nested/mksdk.sh"
sh "$W/cn-nested/mksdk.sh" "$W/race2/sdk" >/dev/null 2>"$W/race2.err"
rc=$?
race2_name=$(find "$W/race2/sdk" -mindepth 1 -maxdepth 1 -type d -name '.mksdk.*' | sed -n 1p)
race2_count=$(find "$W/race2/sdk" -mindepth 1 -maxdepth 1 -type d -name '.mksdk.*' | wc -l)
[ $rc -eq 1 ] && [ -d "$W/race2/sdk/held" ] && [ "$race2_count" -eq 1 ] &&
    [ -n "$race2_name" ] && grep -Fq "a copy may be left at $race2_name" "$W/race2.err" &&
    [ -z "$(find "$W/race2" -mindepth 1 -maxdepth 1 -name '.mksdk.*')" ]
expect_rc "a nested post-mv tree is left in place and its path is named" $? 0

# If OUT becomes a link after mv, the post-mv cleanup must not follow it.
cp -R "$CN" "$W/cn-postlink"
sed -i '' "/^if \[ -L \"\$OUT\" \]/i\\
mv \"\$OUT\" \"\$OUT.moved\"; mkdir -p \"$W/victim/\${NEW##*/}\"; ln -s \"$W/victim\" \"\$OUT\"
" "$W/cn-postlink/mksdk.sh"
sh "$W/cn-postlink/mksdk.sh" "$W/postlink/sdk" >/dev/null 2>"$W/postlink.err"
rc=$?
victim_name=$(ls -A "$W/victim" 2>/dev/null)
[ $rc -eq 1 ] && [ -n "$victim_name" ] && [ -d "$W/victim/$victim_name" ] &&
    grep -q 'changed during the build' "$W/postlink.err"
expect_rc "post-mv cleanup never removes a tree through a symbolic link" $? 0

# An unreadable OUT makes ls fail; that is not proof that OUT is empty.
hook_clang cperm "mkdir -p \"$W/perm/sdk/x\"; chmod 000 \"$W/perm/sdk\""
# A skip is not a pass: the helper counts it without changing PASS.
skip_pass=$PASS
skip_total=$SKIP
skip_check "skip counter self-test" >"$W/skip-check.out" 2>&1
skip_rc=$?
[ $skip_rc -eq 0 ] && [ "$PASS" -eq "$skip_pass" ] &&
    [ "$SKIP" -eq $((skip_total + 1)) ] && grep -qx 'skip skip counter self-test' "$W/skip-check.out" &&
    grep -Eq '^[[:space:]]*skip_check "an unreadable output directory is not called empty \(root\)"[[:space:]]*$' "$SRC/tests/cuda_native_toolchain_test.sh"
skip_test_rc=$?
SKIP=$skip_total
expect_rc "skip_check counts a skip, not a pass, and handles the root case" $skip_test_rc 0
if [ "$(id -u)" -eq 0 ]; then
	skip_check "an unreadable output directory is not called empty (root)"
else
	CUDA_NATIVE_CLANG=$W/fx/cperm sh "$CN/mksdk.sh" "$W/perm/sdk" >/dev/null 2>"$W/perm.err"
	rc=$?
	chmod 755 "$W/perm/sdk"
	[ $rc -eq 1 ] && grep -q 'cannot read' "$W/perm.err" &&
	    ! grep -q 'the empty' "$W/perm.err"
	expect_rc "an unreadable output directory is not called empty" $? 0
fi

# ---- compiles ----------------------------------------------------------------
# devptx TREE ARCH SRC OUT [FLAGS...]: one device-only compile; the
# diagnostics go to OUT.log.
devptx() {
	_t=$1 _a=$2 _s=$3 _o=$4
	shift 4
	"$CXX" "$@" -x cuda --cuda-path="$_t" --cuda-gpu-arch="$_a" \
	    --cuda-device-only -S -o "$_o" "$_s" >"$_o.log" 2>&1
}

devptx "$SDK" sm_120 "$K/vector_add.cu" "$W/v.ptx" -v
rc=$?
expect_rc "baseline: the plain device compile works (the command the mutants use)" $rc 0
grep -q "Found CUDA installation: $SDK, version 13.0" "$W/v.ptx.log"
expect_rc "clang finds the cuda-native installation, version 13.0" $? 0

# includes_exactly TREE TAG: the entries under TREE/include (anything but
# directories) must be exactly the SDK headers clang includes for builtins.cu,
# device side and host side.  Lists in $W/have-TAG.txt and $W/used-TAG.txt.
# Time: O(headers).  Space: O(headers).
includes_exactly() {
	(cd "$1/include" && find . ! -type d | sed 's#^\./##' | sort) >"$W/have-$2.txt"
	"$CXX" -x cuda --cuda-path="$1" --cuda-gpu-arch=sm_120 --cuda-device-only \
	    -M "$K/builtins.cu" >"$W/dep-dev-$2.txt" 2>&1 || return 2
	"$CXX" -x cuda --cuda-path="$1" --cuda-gpu-arch=sm_120 --cuda-host-only \
	    -M "$K/builtins.cu" >"$W/dep-host-$2.txt" 2>&1 || return 2
	cat "$W/dep-dev-$2.txt" "$W/dep-host-$2.txt" | tr ' \\' '\n\n' |
	    sed -n "s#^$1/include/##p" | sort -u >"$W/used-$2.txt"
	sort -u "$W/used-$2.txt" -o "$W/used-$2.txt"
	[ -s "$W/used-$2.txt" ] || return 2
	cmp -s "$W/have-$2.txt" "$W/used-$2.txt"
}
includes_exactly "$SDK" sdk
rc=$?
expect_rc "clang includes exactly the headers of the tree" $rc 0
[ $rc -eq 0 ] || diff "$W/have-sdk.txt" "$W/used-sdk.txt" | sed -n 1,10p

# ---- libdevice: every declared function is defined and a kernel links it ----
# Time: O(size of libdevice.10.bc).  Space: O(1).
DECL=$("$CXX" -print-resource-dir)/include/__clang_cuda_libdevice_declares.h
NM=$LLVM/bin/llvm-nm
# ld_names_defined DECLARATIONS BITCODE: the names declared are all defined.  Each
# producer's status is kept apart, and two empty lists are a failure, not a match.
# Time: O(size of the bitcode).  Space: O(names).
ld_names_defined() {
	[ -r "$1" ] && [ -r "$2" ] || return 2
	grep -o '__nv_[A-Za-z0-9_]*' "$1" >"$W/ld-declared.raw"
	[ $? -le 1 ] || return 2		# 1 is "no name": an empty list, refused below
	sort -u "$W/ld-declared.raw" >"$W/ld-declared.txt" || return 2
	"$NM" --defined-only "$2" >"$W/ld-nm.txt" 2>/dev/null || return 2
	awk '$2 ~ /^[TtDd]$/ && $3 ~ /^__nv_/ { print $3 }' "$W/ld-nm.txt" | sort -u >"$W/ld-defined.txt" || return 2
	[ -s "$W/ld-declared.txt" ] || return 3
	cmp -s "$W/ld-declared.txt" "$W/ld-defined.txt"
}
ld_names_defined "$DECL" "$SDK/nvvm/libdevice/libdevice.10.bc"
rc=$?
n_declared=$(wc -l <"$W/ld-declared.txt" | tr -d ' ')
expect_rc "libdevice.10.bc defines every one of the $n_declared __nv_ functions clang declares" $rc 0
: >"$W/ld-empty.h"
ld_names_defined "$W/ld-empty.h" "$SDK/nvvm/libdevice/libdevice.10.bc"
expect_rc "a header that declares nothing is refused (status 3), not matched against an empty set" $? 3
ld_names_defined "$W/ld-no-such-header.h" "$SDK/nvvm/libdevice/libdevice.10.bc"
expect_rc "a missing declarations header is refused" $? 2
ld_names_defined "$DECL" "$W/ld-no-such.bc"
expect_rc "a missing bitcode file is refused" $? 2
devptx "$SDK" sm_120 "$K/libdevice_link.cu" "$W/ld-link.ptx" -O2 -Werror
rc=$?
expect_rc "a kernel calling every family of math functions compiles for sm_120 with -O2 -Werror" $rc 0
[ $rc -eq 0 ] || sed -n 1,10p "$W/ld-link.ptx.log"
# ptx_has_no_extern PTX: 0 when the file is readable, holds an entry and has no external function.
ptx_has_no_extern() {
	[ -s "$1" ] || return 2
	grep -Eq '^[[:space:]]*\.visible[[:space:]]+\.entry([[:space:]]|$)' "$1" || return 2
	grep -Eq '^[[:space:]]*\.extern([[:space:]]|$)' "$1"
	[ $? -eq 1 ]
}
ptx_has_no_extern "$W/ld-link.ptx"
expect_rc "that PTX has no external function: libdevice resolved every call" $? 0
ptx_has_no_extern "$W/ld-no-such.ptx"
expect_rc "a missing PTX file is not read as having no external function" $? 2
printf '.visible .entry k()\n.extern .func (.param .b32 r) __nv_foo (.param .b32 a);\n' >"$W/ld-extern.ptx"
ptx_has_no_extern "$W/ld-extern.ptx"
expect_rc "a PTX file with an external function is caught" $? 1
printf '.visible .entry k()\n    .extern .func (.param .b32 r) __nv_foo (.param .b32 a);\n' >"$W/ld-extern-indented.ptx"
ptx_has_no_extern "$W/ld-extern-indented.ptx"
expect_rc "an indented external function is caught too" $? 1
printf '    .visible .entry k()\n    .extern .func (.param .b32 r) __nv_foo (.param .b32 a);\n' >"$W/ld-extern-indented2.ptx"
ptx_has_no_extern "$W/ld-extern-indented2.ptx"
expect_rc "a PTX file indented throughout is read the same way" $? 1
devptx "$SDK" sm_120 "$K/libdevice_ulp_device.cu" "$W/ld-ulp.ptx" -O2 -std=c++17 -I"$K"
expect_rc "the device ULP program compiles for sm_120 against the SDK headers" $? 0
"$CXX" -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 --cuda-host-only -std=c++17 -I"$K" -fsyntax-only \
    "$K/libdevice_ulp_device.cu" >"$W/ld-ulp-host.log" 2>&1
expect_rc "the device ULP program's host half compiles against the SDK headers" $? 0
[ -s "$W/ld-ulp-host.log" ] && sed -n 1,6p "$W/ld-ulp-host.log"

# Fast math links against our libdevice and gives the documented FTZ
# behaviour.  clang writes the module flag nvvm-reflect-ftz (behaviour
# Override) into every device module: 0 by default, 1 under
# -fcuda-flush-denormals-to-zero, which nvcc --use_fast_math passes.  The
# bitcode must not carry it, or linking it into a fast-math compile fails on
# the two Override values.  With the flag gone the user's module alone sets
# the mode, and libdevice reads it with __nvvm_reflect("__CUDA_FTZ"): each
# __nv_ function calls its IEEE or its FTZ build (mksdk.sh).  So under
# --use_fast_math (nvcc: it implies --ftz=true; the default is false) every
# single-precision instruction of the kernel and of the libdevice functions
# it calls is the .ftz form, with clang 21 and clang 23 alike, and by default
# none is.
# Time: O(size of libdevice.10.bc).  Space: O(1).
"$CXX" --target=nvptx64-nvidia-cuda -x ir -S -emit-llvm -o "$W/ld-flags.ll" "$SDK/nvvm/libdevice/libdevice.10.bc" >"$W/ld-flags.log" 2>&1
rc=$?
[ $rc -eq 0 ] && grep -q '^!llvm.module.flags = ' "$W/ld-flags.ll" &&
    ! grep -q '"nvvm-reflect-ftz"' "$W/ld-flags.ll"
expect_rc "libdevice.10.bc carries module flags but not nvvm-reflect-ftz" $? 0
grep -q 'call i32 @llvm.nvvm.reflect(' "$W/ld-flags.ll" && grep -Fq 'c"__CUDA_FTZ\00"' "$W/ld-flags.ll" &&
    [ "$(grep -c '^define .*@__cn_ftz_' "$W/ld-flags.ll")" -eq "$(grep -c '^define .*@__cn_ieee_' "$W/ld-flags.ll")" ] &&
    [ "$(grep -c '^define .*@__cn_ieee_' "$W/ld-flags.ll")" -gt 0 ]
expect_rc "libdevice.10.bc holds an IEEE and an FTZ build and reflects __CUDA_FTZ to choose" $? 0
# mksdk.sh's drop_module_flag on its own: one flag is dropped from the node
# list and the list, a module without it is kept, and two nodes or a node the
# list does not name are refused.
# Time: O(1) per case.  Space: O(1).
sed -n '/^drop_module_flag() {$/,/^}$/p' "$CN/mksdk.sh" >"$W/dmf.sh"
printf '%s\n' '!llvm.module.flags = !{!0, !1, !2}' '!0 = !{i32 1, !"wchar_size", i32 4}' \
    '!1 = !{i32 4, !"nvvm-reflect-ftz", i32 0}' '!2 = !{i32 7, !"frame-pointer", i32 2}' >"$W/dmf-one.ll"
printf '%s\n' '!llvm.module.flags = !{!0}' '!0 = !{i32 1, !"wchar_size", i32 4}' >"$W/dmf-none.ll"
cp "$W/dmf-none.ll" "$W/dmf-none.want"
printf '%s\n' '!llvm.module.flags = !{!0, !1}' '!0 = !{i32 4, !"nvvm-reflect-ftz", i32 0}' \
    '!1 = !{i32 4, !"nvvm-reflect-ftz", i32 1}' >"$W/dmf-two.ll"
printf '%s\n' '!llvm.module.flags = !{!0}' '!0 = !{i32 1, !"wchar_size", i32 4}' \
    '!1 = !{i32 4, !"nvvm-reflect-ftz", i32 0}' >"$W/dmf-unlisted.ll"
# dmf_run CASE: drop_module_flag on dmf-CASE.ll; its status is the status.
dmf_run() {
	sh -c '. "$1"; drop_module_flag "$2" nvvm-reflect-ftz' sh "$W/dmf.sh" "$W/dmf-$1.ll" 2>"$W/dmf-$1.err"
}
dmf_run one; dmf_one=$?
dmf_run none; dmf_none=$?
dmf_run two; dmf_two=$?
dmf_run unlisted; dmf_unlisted=$?
[ -s "$W/dmf.sh" ] && [ "$dmf_one" -eq 0 ] &&
    [ "$(sed -n 1p "$W/dmf-one.ll")" = '!llvm.module.flags = !{!0, !2}' ] &&
    ! grep -q 'nvvm-reflect-ftz' "$W/dmf-one.ll" && [ "$(wc -l <"$W/dmf-one.ll")" -eq 3 ]
expect_rc "mksdk.sh drops the nvvm-reflect-ftz node and its entry in !llvm.module.flags" $? 0
[ -s "$W/dmf.sh" ] && [ "$dmf_none" -eq 0 ] && cmp -s "$W/dmf-none.ll" "$W/dmf-none.want"
expect_rc "mksdk.sh keeps a module that carries no nvvm-reflect-ftz as it is" $? 0
[ "$dmf_two" -eq 1 ] && [ "$dmf_unlisted" -eq 1 ] &&
    grep -q 'cannot be dropped' "$W/dmf-two.err" && grep -q 'cannot be dropped' "$W/dmf-unlisted.err" &&
    [ ! -e "$W/dmf-two.ll.new" ] && [ ! -e "$W/dmf-unlisted.ll.new" ]
expect_rc "mksdk.sh refuses two nvvm-reflect-ftz nodes and a node the list does not name" $? 0
# The offload link: clang runs clang-linker-wrapper, which comes with the
# LLVM of the clang (llvm21 for the base clang 21, llvm23 for clang 23).  The
# SDK's libexec/cuda-native/offload/clang-linker-wrapper runs the one beside
# the clang, else the one of the LLVM package of its major; when neither is
# there it fails with the package to install.  mksdk.sh's offload_wrapper on
# its own, against a fixture LLVM root.
# Time: O(1) per case.  Space: O(1).
sed -n '/^offload_wrapper() {$/,/^}$/p' "$CN/mksdk.sh" >"$W/ow.sh"
mkdir -p "$W/ow-root/llvm21/bin" "$W/ow-clang/bin" "$W/ow-own/bin" "$W/ow-out21" "$W/ow-out22" "$W/ow-outown"
printf '#!/bin/sh\necho "llvm21 wrapper $*"\n' >"$W/ow-root/llvm21/bin/clang-linker-wrapper"
printf '#!/bin/sh\necho "own wrapper $*"\n' >"$W/ow-own/bin/clang-linker-wrapper"
chmod 755 "$W/ow-root/llvm21/bin/clang-linker-wrapper" "$W/ow-own/bin/clang-linker-wrapper"
# ow_run CLANG MAJOR OUT: offload_wrapper for that clang against the fixture root.
ow_run() {
	sh -c '. "$1"; offload_wrapper "$2" "$3" "$4" "$5"' sh "$W/ow.sh" "$1" "$2" "$W/ow-root" "$3" 2>"$3.err"
}
ow_run "$W/ow-clang/bin/clang++" 21 "$W/ow-out21"; ow21=$?
ow_run "$W/ow-clang/bin/clang++" 22 "$W/ow-out22"; ow22=$?
ow_run "$W/ow-own/bin/clang++" 21 "$W/ow-outown"; owown=$?
[ -s "$W/ow.sh" ] && [ "$ow21" -eq 0 ] && [ ! -L "$W/ow-out21/clang-linker-wrapper" ] &&
    [ "$("$W/ow-out21/clang-linker-wrapper" -x 2>&1)" = "llvm21 wrapper -x" ]
expect_rc "the offload wrapper of a clang 21 without one beside it runs the llvm21 package's" $? 0
[ "$owown" -eq 0 ] && [ "$("$W/ow-outown/clang-linker-wrapper" -x 2>&1)" = "own wrapper -x" ]
expect_rc "the offload wrapper runs the one beside the clang first" $? 0
"$W/ow-out22/clang-linker-wrapper" -x >"$W/ow22-run.out" 2>"$W/ow22-run.err"
rc=$?
[ "$ow22" -eq 0 ] && [ $rc -eq 1 ] && [ ! -s "$W/ow22-run.out" ] &&
    grep -Fq "pkg install llvm22" "$W/ow22-run.err" && grep -Fq "$W/ow-root/llvm22/bin/clang-linker-wrapper" "$W/ow22-run.err" &&
    grep -Fq "pkg install llvm22" "$W/ow-out22.err"
expect_rc "with no wrapper for clang 22 the offload link fails naming llvm22, and mksdk.sh says so" $? 0
# The wrapper looks for the tool when it runs: installing the package after the SDK was built makes the link work.
mkdir -p "$W/ow-root/llvm22/bin"
printf '#!/bin/sh\necho "llvm22 wrapper $*"\n' >"$W/ow-root/llvm22/bin/clang-linker-wrapper"
chmod 755 "$W/ow-root/llvm22/bin/clang-linker-wrapper"
[ "$("$W/ow-out22/clang-linker-wrapper" -x 2>&1)" = "llvm22 wrapper -x" ]
expect_rc "the offload wrapper built before llvm22 was installed runs its wrapper once it is" $? 0
# A path with a quote is refused, not written into the script; a clang named without a directory does not bake in the build directory's wrapper.
mkdir -p "$W/ow-evil'; touch $W/ow-pwned; '/llvm21/bin" "$W/ow-out-evil" "$W/ow-decoy" "$W/ow-out-rel"
printf '#!/bin/sh\nexit 0\n' >"$W/ow-evil'; touch $W/ow-pwned; '/llvm21/bin/clang-linker-wrapper"
printf '#!/bin/sh\nexit 0\n' >"$W/ow-decoy/clang-linker-wrapper"
chmod 755 "$W/ow-evil'; touch $W/ow-pwned; '/llvm21/bin/clang-linker-wrapper" "$W/ow-decoy/clang-linker-wrapper"
sh -c '. "$1"; offload_wrapper "$2" 21 "$3" "$4"' sh "$W/ow.sh" "$W/ow-clang/bin/clang++" "$W/ow-evil'; touch $W/ow-pwned; '" "$W/ow-out-evil" 2>/dev/null; owevil=$?
[ -x "$W/ow-out-evil/clang-linker-wrapper" ] && "$W/ow-out-evil/clang-linker-wrapper" >/dev/null 2>&1
[ "$owevil" -ne 0 ] && [ ! -e "$W/ow-pwned" ]
expect_rc "the offload wrapper refuses a root path with a quote and runs nothing from it" $? 0
(cd "$W/ow-decoy" && sh -c '. "$1"; offload_wrapper clang++ 22 "$2" "$3"' sh "$W/ow.sh" "$W/ow-none" "$W/ow-out-rel" 2>"$W/ow-rel.err"); owrel=$?
[ "$owrel" -ne 0 ] && [ ! -e "$W/ow-out-rel/clang-linker-wrapper" ] && grep -Fq "must be absolute" "$W/ow-rel.err"
expect_rc "the offload wrapper refuses a clang given without a directory and writes nothing" $? 0
[ -x "$SDK/libexec/cuda-native/offload/clang-linker-wrapper" ]
expect_rc "the SDK installs libexec/cuda-native/offload/clang-linker-wrapper" $? 0
# f32_ops PTX: the single-precision arithmetic opcodes of the PTX, one per
# line, sorted: the multiply and the max (an operator and libdevice's
# __nv_fmaxf, which the compiler lowers), the square root and the rounded add
# (__nv_sqrtf and __nv_fadd_rz, which name their instruction as a builtin).
# Time: O(PTX size).  Space: O(opcodes).
f32_ops() {
	awk '$1 ~ /^(mul|max|sqrt|add)(\.r[nzmp])?(\.ftz)?\.f32$/ { print $1 }' "$1" | sort -u
}
# Each libdevice of the SDK, one per clang major it was built for, gives the
# same: the checks run with the clang of every major the SDK has a libdevice
# for, among the suite's clang and the base and port clangs.
# Time: O(majors x compile).  Space: O(1).
ftz_seen=
ftz_runs=0
for ftz_clang in "$CXX" /usr/bin/clang++ /usr/local/llvm21/bin/clang++ /usr/local/llvm22/bin/clang++ /usr/local/llvm23/bin/clang++; do
	[ -x "$ftz_clang" ] || continue
	ftz_major=$("$ftz_clang" --version 2>/dev/null | sed -n 's/.*clang version \([0-9][0-9]*\)\..*/\1/p' | sed -n 1p)
	[ -n "$ftz_major" ] && [ -f "$SDK/nvvm/libdevice/$ftz_major/libdevice.10.bc" ] || continue
	case " $ftz_seen " in *" $ftz_major "*) continue ;; esac
	ftz_seen="$ftz_seen $ftz_major"
	ftz_runs=$((ftz_runs + 1))
	for mode in default fast; do
		flag=
		[ $mode = fast ] && flag=--use_fast_math
		CUDA_NATIVE_CLANG=$ftz_clang "$SDK/bin/nvcc" -arch=sm_121 -O3 $flag -ptx \
		    "$K/libdevice_ftz.cu" -o "$W/ftz-$ftz_major-$mode.ptx" >"$W/ftz-$ftz_major-$mode.log" 2>&1
		rc=$?
		[ $rc -eq 0 ] && [ -s "$W/ftz-$ftz_major-$mode.ptx" ]
		expect_rc "clang $ftz_major: nvcc ${flag:-without --use_fast_math} links libdevice into the FTZ test kernel" $? 0
		[ $rc -eq 0 ] || sed -n 1,4p "$W/ftz-$ftz_major-$mode.log"
	done
	[ "$(f32_ops "$W/ftz-$ftz_major-default.ptx" | tr '\n' ' ')" = "add.rz.f32 max.f32 mul.f32 sqrt.rn.f32 " ]
	expect_rc "clang $ftz_major: by default the kernel and libdevice keep subnormals (add.rz, max, mul, sqrt.rn without .ftz)" $? 0
	[ "$(f32_ops "$W/ftz-$ftz_major-fast.ptx" | tr '\n' ' ')" = "add.rz.ftz.f32 max.ftz.f32 mul.ftz.f32 sqrt.rn.ftz.f32 " ]
	expect_rc "clang $ftz_major: under --use_fast_math the kernel and libdevice flush subnormals (add.rz, max, mul, sqrt.rn all .ftz)" $? 0
	echo "clang $ftz_major f32 opcodes: default: $(f32_ops "$W/ftz-$ftz_major-default.ptx" | tr '\n' ' ')fast: $(f32_ops "$W/ftz-$ftz_major-fast.ptx" | tr '\n' ' ')"
done
[ "$ftz_runs" -ge 1 ]
expect_rc "the FTZ checks ran with at least one libdevice of the SDK (majors:$ftz_seen)" $? 0

# Time: O(arches x kernels x PTX size).  Space: O(1) beyond the PTX files.
for arch in sm_120 sm_121 sm_120a sm_121a; do
	for kern in vector_add builtins; do
		out=$W/$kern-$arch.ptx
		devptx "$SDK" "$arch" "$K/$kern.cu" "$out" -O2 -Werror
		rc=$?
		expect_rc "$kern: device PTX for $arch with -O2 -Werror" $rc 0
		[ $rc -eq 0 ] || { sed -n 1,10p "$out.log"; continue; }
		grep -qx ".target $arch" "$out"
		expect_rc "$kern $arch: .target $arch" $? 0
		grep -q '^\.version 9\.' "$out"
		expect_rc "$kern $arch: PTX ISA 9.x" $? 0
	done
	grep -q '^\.visible \.entry _Z4vaddPKfS0_Pfi' "$W/vector_add-$arch.ptx"
	expect_rc "vector_add $arch: .entry for vadd" $? 0
	b=$W/builtins-$arch.ptx
	grep -q '^\.visible \.entry _Z15builtins_kernel' "$b" &&
	    grep -q 'bar\.sync' "$b" &&
	    grep -Eq '(atom|red)\..*add\.(u32|s32)' "$b" &&
	    grep -Eq '(atom|red)\..*add\.f32' "$b" &&
	    grep -q 'shfl\.sync\.down\.b32' "$b"
	expect_rc "builtins $arch: entry, bar.sync, integer and float atomic add, shfl.sync.down" $? 0
done
# The man page states the scope of atomicAdd; this goes red when it changes.
grep -Eq 'atom\.(relaxed\.)?gpu\.([a-z]+\.)?add\.f32' "$W/builtins-sm_120.ptx"
expect_rc "atomicAdd is a device-scope atomic (as the man page says)" $? 0

"$CXX" -O2 -Werror -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    --cuda-host-only -c -o "$W/host.o" "$K/vector_add.cu" >"$W/host.log" 2>&1
expect_rc "vector_add: host-only object" $? 0
"$LLVM/bin/llvm-nm" "$W/host.o" >"$W/host.nm" 2>&1
grep -Eq '^ +U cudaLaunchKernel$' "$W/host.nm" &&
    grep -Eq '^ +U __cudaPushCallConfiguration$' "$W/host.nm" &&
    grep -Eq '^ +U __cudaPopCallConfiguration$' "$W/host.nm"
expect_rc "host object leaves cudaLaunchKernel and the push/pop call configuration to libcudart" $? 0

# ---- mutants (each on a copy of the built tree) ----------------------------
# mutant NAME: copy the tree to $W/m-NAME and print its path.
mutant() {
	rm -rf "$W/m-$1"
	cp -R "$SDK" "$W/m-$1" && printf '%s\n' "$W/m-$1"
}

# The wrapper of clang stops with this #error when cuda.h has no CUDA_VERSION.
M=$(mutant noversion) || finish
sed -i '' '/^#define CUDA_VERSION /d' "$M/include/cuda.h"
devptx "$M" sm_120 "$K/vector_add.cu" "$W/m-noversion.ptx"
rc=$?
[ $rc -ne 0 ] && grep -q 'cuda.h did not define CUDA_VERSION' "$W/m-noversion.ptx.log"
expect_rc "mutant: cuda.h without CUDA_VERSION stops the compile with the wrapper's error" $? 0

# clang 23 takes the SDK version from CUDA_VERSION in include/cuda.h (it
# does not read version.json, which is cuda-native's own identity file).
M=$(mutant otherversion) || finish
sed -i '' 's/^#define CUDA_VERSION 13000$/#define CUDA_VERSION 12080/' "$M/include/cuda.h"
devptx "$M" sm_120 "$K/vector_add.cu" "$W/m-otherversion.ptx" -v
grep -q "Found CUDA installation: $M, version 12.8" "$W/m-otherversion.ptx.log"
expect_rc "mutant: clang takes the SDK version from our cuda.h" $? 0

# clang needs bin/ to accept the tree as an installation.
M=$(mutant nobin) || finish
rm -rf "$M/bin"
devptx "$M" sm_120 "$K/vector_add.cu" "$W/m-nobin.ptx"
rc=$?
[ $rc -ne 0 ] && grep -q 'cannot find CUDA installation' "$W/m-nobin.ptx.log"
expect_rc "mutant: a tree without bin/ is not a CUDA installation" $? 0

# An empty __global__ makes the kernel an ordinary function.  entry_only.cu
# uses plain C++ only, so it still compiles: the only change is the entry.
devptx "$SDK" sm_120 "$K/entry_only.cu" "$W/entry_only.ptx"
rc=$?
[ $rc -eq 0 ] && grep -q '\.entry _Z10entry_onlyPi' "$W/entry_only.ptx"
expect_rc "entry_only: the unmutated tree emits the kernel entry" $? 0
M=$(mutant noglobal) || finish
sed -i '' 's/^#define __global__ .*/#define __global__/' "$M/include/host_defines.h"
devptx "$M" sm_120 "$K/entry_only.cu" "$W/m-noglobal.ptx"
rc=$?
[ $rc -eq 0 ] && ! grep -q '\.entry _Z10entry_onlyPi' "$W/m-noglobal.ptx"
expect_rc "mutant: an empty __global__ compiles but loses the kernel entry" $? 0

# A source tree without libdevice.cu must not build.
cp -R "$CN" "$W/cn-nolibdevice"
rm -f "$W/cn-nolibdevice/libdevice/libdevice.cu"
sh "$W/cn-nolibdevice/mksdk.sh" "$W/sdk-nolibdevice" >/dev/null 2>"$W/nolibdevice.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/sdk-nolibdevice" ] &&
    grep -q 'libdevice.cu is missing; the source tree is incomplete' "$W/nolibdevice.err"
expect_rc "mutant: mksdk.sh refuses a source tree without libdevice.cu" $? 0
cp -R "$CN" "$W/cn-nocudah"
rm -f "$W/cn-nocudah/sdk/include/cuda.h"
sh "$W/cn-nocudah/mksdk.sh" "$W/sdk-nocudah" >/dev/null 2>"$W/nocudah.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/sdk-nocudah" ] &&
    grep -q 'cuda.h is missing; the source tree is incomplete' "$W/nocudah.err"
expect_rc "mutant: mksdk.sh refuses a source tree without cuda.h" $? 0

# __noinline__ must stay the clang keyword: a macro breaks the
# __attribute__((__noinline__)) spelling, which builtins.cu uses.
M=$(mutant noinline) || finish
sed -i '' 's|^#define __forceinline__ |#define __noinline__ __attribute__((noinline))\
#define __forceinline__ |' "$M/include/host_defines.h"
devptx "$M" sm_120 "$K/builtins.cu" "$W/m-noinline.ptx"
rc=$?
[ $rc -ne 0 ] && grep -q 'noinline' "$W/m-noinline.ptx.log"
expect_rc "mutant: a __noinline__ macro breaks __attribute__((__noinline__))" $? 0

# The vector types: sizes, alignments and constructors (host and device).
# The device side stops at PTX (-S) to inspect its text without a fatbinary.
for side in --cuda-host-only --cuda-device-only; do
	"$CXX" -O2 -Werror -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
	    "$side" -S -o "$W/vt$side.s" "$K/vector_types_check.cu" >"$W/vt$side.log" 2>&1
	rc=$?
	expect_rc "vector types: sizes, alignments and make_* compile ($side)" $rc 0
	[ $rc -eq 0 ] || sed -n 1,10p "$W/vt$side.log"
done
M=$(mutant badalign) || finish
sed -i '' 's/^struct __align__(16) float4 {$/struct __align__(8) float4 {/' "$M/include/vector_types.h"
"$CXX" -x cuda --cuda-path="$M" --cuda-gpu-arch=sm_120 --cuda-host-only -c \
    -o "$W/m-badalign.o" "$K/vector_types_check.cu" >"$W/m-badalign.log" 2>&1
rc=$?
[ $rc -ne 0 ] && grep -q 'static assertion failed' "$W/m-badalign.log"
expect_rc "mutant: a wrong float4 alignment fails the vector type check" $? 0

# A dead stub (a header clang never includes) must fail the include check,
# run by the same function on the mutated tree.
M=$(mutant deadstub) || finish
cp "$M/include/host_config.h" "$M/include/never_included.h"
includes_exactly "$M" deadstub
expect_rc "mutant: an extra header that clang never includes is noticed" $? 1

# ---- the SDK and clang 21 ----------------------------
# The two gaps of clang 21's CUDA wrapper are absorbed by the SDK: INT_MAX
# needs <limits.h>, and the wrapper includes texture_fetch_functions.h
# unconditionally.  mksdk.sh probes the clang that builds the tree and applies
# only the fixes it needs.  A clang whose resource directory holds the
# unpatched clang 21 wrapper stands in for clang 21: the tree built with it
# carries both fixes, the probes compile against it, and mutants of the tree
# must fail them, so the probes can fail.  The tree of the real clang is
# checked for the opposite by tests/cuda_native_fixes_test.sh: a clang that
# needs nothing gets nothing.
RD21=${CUDA_NATIVE_TEST_CLANG21_RD:-}
if [ -z "$RD21" ]; then
	if [ "$("$CXX" --version | sed -n 's/.*clang version \([0-9][0-9]*\)\..*/\1/p' | sed -n 1p)" = 21 ]; then
		RD21=$("$CXX" -print-resource-dir)
	else
		RD21=/usr/lib/clang/21
	fi
fi
RDWRAP=$RD21/include/__clang_cuda_runtime_wrapper.h
SDK21=$W/sdk21
if [ -f "$RDWRAP" ] && ! grep -q '#include <climits>' "$RDWRAP" &&
    grep -q '^#include "texture_fetch_functions.h"$' "$RDWRAP"; then
	mkdir -p "$W/fx"
	printf '#!/bin/sh\nexec "%s" -resource-dir="%s" "$@"\n' "$CXX" "$RD21" >"$W/fx/clang21"
	chmod +x "$W/fx/clang21"
	CUDA_NATIVE_CLANG=$W/fx/clang21 sh "$CN/mksdk.sh" "$SDK21" >"$W/sdk21.log" 2>&1
	rc=$?
	expect_rc "mksdk.sh builds a tree with the unpatched clang 21 wrapper" $rc 0
	[ $rc -eq 0 ] || { sed -n 1,10p "$W/sdk21.log"; finish; }
	python3 -I - "$SDK21/version.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    fixes = {x["name"]: x["needed"] for x in json.load(f)["compiler"]["fixes"]}
assert fixes["limits_header"] and fixes["texture_fetch_header"], fixes
PY
	expect_rc "the unpatched clang 21 wrapper is probed as needing both header fixes" $? 0
	# probe TREE FILE OUT: one device-only compile with the unpatched wrapper.
	# Time: O(compile).  Space: O(PTX).
	probe() {
		"$CXX" -resource-dir="$RD21" -x cuda --cuda-path="$1" --cuda-gpu-arch=sm_120 \
		    --cuda-device-only -S -o "$3" "$K/$2" >"$3.log" 2>&1
	}
	probe "$SDK21" probe_limits.cu "$W/probe_limits.ptx"
	rc=$?
	expect_rc "probe_limits.cu (INT_MAX and INT_MIN in device code) compiles with the unpatched clang 21 wrapper" $rc 0
	[ $rc -eq 0 ] || sed -n 1,8p "$W/probe_limits.ptx.log"
	probe "$SDK21" probe_texture.cu "$W/probe_texture.ptx"
	rc=$?
	expect_rc "probe_texture.cu (tex1Dfetch on a texture object) compiles with the unpatched clang 21 wrapper" $rc 0
	[ $rc -eq 0 ] || sed -n 1,8p "$W/probe_texture.ptx.log"
	grep -q 'tex\.1d\.v4\.f32\.s32' "$W/probe_texture.ptx"
	expect_rc "the texture fetch becomes a tex.1d instruction" $? 0
	rm -rf "$W/m-nolimits"
	cp -R "$SDK21" "$W/m-nolimits"
	sed -i '' 's/^#define CUDA_NATIVE_FIX_LIMITS_HEADER 1$/#define CUDA_NATIVE_FIX_LIMITS_HEADER 0/' "$W/m-nolimits/include/cuda_native_config.h"
	probe "$W/m-nolimits" probe_limits.cu "$W/m-nolimits.ptx"
	rc=$?
	[ $rc -ne 0 ] && grep -q "undeclared identifier 'INT_MAX'" "$W/m-nolimits.ptx.log"
	expect_rc "mutant: a config header without the <limits.h> fix fails the INT_MAX probe (the red)" $? 0
	rm -rf "$W/m-notexfetch"
	cp -R "$SDK21" "$W/m-notexfetch"
	rm -f "$W/m-notexfetch/include/texture_fetch_functions.h"
	probe "$W/m-notexfetch" probe_texture.cu "$W/m-notexfetch.ptx"
	rc=$?
	[ $rc -ne 0 ] && grep -q "'texture_fetch_functions.h' file not found" "$W/m-notexfetch.ptx.log"
	expect_rc "mutant: a tree without texture_fetch_functions.h stops the wrapper (the red)" $? 0
	"$CXX" -resource-dir="$RD21" -x cuda --cuda-path="$SDK21" --cuda-gpu-arch=sm_120 \
	    --cuda-device-only -M "$K/probe_texture.cu" >"$W/dep-rd21.txt" 2>&1
	grep -q "$SDK21/include/texture_fetch_functions.h" "$W/dep-rd21.txt"
	expect_rc "the unpatched clang 21 wrapper includes the SDK's texture_fetch_functions.h" $? 0
else
	skip_check "the clang 21 header probes: no unpatched clang 21 resource directory at $RD21 (set CUDA_NATIVE_TEST_CLANG21_RD)"
fi
# The legacy texture-reference API is gone in CUDA 13: asking for it is an
# error that says so, not a silent miss.  This runs on every clang: a tree
# that does not need the header does not install it, so the check puts our
# header into a copy of the tree.
printf '#include <cuda_runtime.h>\n#define __CUDA_LEGACY_TEXTURE__ 1\n#include <texture_fetch_functions.h>\n' >"$W/legacy_tex.cu"
rm -rf "$W/m-legacy"
cp -R "$SDK" "$W/m-legacy" && cp "$CN/sdk/include/texture_fetch_functions.h" "$W/m-legacy/include/"
"$CXX" -x cuda --cuda-path="$W/m-legacy" --cuda-gpu-arch=sm_120 --cuda-device-only -S \
    -o "$W/legacy_tex.ptx" "$W/legacy_tex.cu" >"$W/legacy_tex.log" 2>&1
rc=$?
[ $rc -ne 0 ] && grep -q 'legacy texture-reference API was removed in CUDA 13' "$W/legacy_tex.log"
expect_rc "the legacy texture-reference API is refused with the CUDA 13 sentence" $? 0
sed -i '' 's/^#if defined(__CUDA_LEGACY_TEXTURE__)$/#if 0/' "$W/m-legacy/include/texture_fetch_functions.h"
"$CXX" -x cuda --cuda-path="$W/m-legacy" --cuda-gpu-arch=sm_120 --cuda-device-only -S \
    -o "$W/legacy_tex2.ptx" "$W/legacy_tex.cu" >"$W/legacy_tex2.log" 2>&1
expect_rc "mutant: a texture_fetch_functions.h that does not check the legacy macro accepts the legacy API (the red)" $? 0
grep -qx '#define CUDART_VERSION 13000' "$CN/sdk/include/cuda_runtime_api.h" &&
    grep -qx '#define CUDA_VERSION 13000' "$CN/sdk/include/cuda.h"
expect_rc "CUDART_VERSION is 13000, the same API level as CUDA_VERSION" $? 0
grep -qx '#define CUDA_NATIVE_LEGACY_TEXTURE_REFERENCES 0' "$CN/sdk/include/texture_fetch_functions.h"
expect_rc "texture_fetch_functions.h states that texture references do not exist" $? 0

# A clang that rejects sm_121 (such as an older base clang
# without sm_121 support) lists sm_120 and sm_120a only; nothing is silently renamed.
CUDA_NATIVE_CLANG=$W/fx/noarch121 sh "$CN/mksdk.sh" "$W/sdk-noarch121b" >"$W/noarch121.log" 2>&1
rc=$?
expect_rc "mksdk.sh builds with a clang that rejects sm_121" $rc 0
python3 -I - "$W/sdk-noarch121b/version.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
assert doc["compiler"]["archs"] == ["sm_120", "sm_120a"], doc["compiler"]["archs"]
PY
expect_rc "version.json lists sm_120 and sm_120a only when the clang rejects sm_121" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$CN/schema/cuda-native-version-3.schema.json" "$W/sdk-noarch121b/version.json" >"$W/noarch121.schema" 2>&1
expect_rc "that version.json validates against cuda-native-version-3" $? 0

# The PTX compiler helper: ptxas runs it for every device compile of this suite.
# This fixture answers with the golden answer of the compiler of our Mesa fork
# (the fake provider runs no code, and a full build with the real helper is the
# business of the test boot); the helper is what libcuda and ptxas share.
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

# ptxas is a C program over the PTX compiler helper: it needs no clang, so a
# missing, old or foreign CUDA_NATIVE_CLANG does not touch it.
CUDA_NATIVE_CLANG=$CXX "$SDK/bin/ptxas" --gpu-name sm_120 --output-file "$W/layout-ok.cubin" "$W/v.ptx" >"$W/layout-ok.out" 2>&1
expect_rc "ptxas runs with the clang that built the tree" $? 0
[ ! -s "$W/layout-ok.out" ]
expect_rc "ptxas writes no diagnostic on a valid run" $? 0
# Time: O(fixtures).  Space: O(1).
for fx in missing nonvptx old19 short21 badlayout; do
	CUDA_NATIVE_CLANG=$W/fx/$fx "$SDK/bin/ptxas" --gpu-name sm_120 --output-file "$W/ov-$fx.cubin" "$W/v.ptx" >"$W/ov-$fx.out" 2>&1
	rc=$?
	[ $rc -eq 0 ] && [ -s "$W/ov-$fx.cubin" ] && [ ! -s "$W/ov-$fx.out" ]
	expect_rc "ptxas does not depend on CUDA_NATIVE_CLANG: the fixture $fx changes nothing" $? 0
done

# cuda-native-clang: the C helper agrees with the shell helper.
CNC=$SDK/bin/cuda-native-clang
"$CNC" -h >"$W/cnc-help.out" 2>"$W/cnc-help.err"
rc=$?
[ $rc -eq 0 ] && grep -q '^usage: cuda-native-clang ' "$W/cnc-help.out" && [ ! -s "$W/cnc-help.err" ]
expect_rc "cuda-native-clang -h prints usage on stdout" $? 0
"$CNC" --bogus >"$W/cnc-bogus.out" 2>"$W/cnc-bogus.err"
rc=$?
[ $rc -eq 2 ] && [ ! -s "$W/cnc-bogus.out" ] && grep -q '^usage: ' "$W/cnc-bogus.err"
expect_rc "cuda-native-clang refuses an unknown option with usage on stderr" $? 0
"$CNC" >"$W/cnc.out" 2>"$W/cnc.err"
rc=$?
sh_choice=$(sh -c '. "$1"; cuda_native_clang "$2" && printf "%s" "$CN_CLANG"' sh "$CN/tools/cuda-native-clang.sh" "$SDK")
[ $rc -eq 0 ] && [ "$(cat "$W/cnc.out")" = "$sh_choice" ] && [ -n "$sh_choice" ]
expect_rc "the C helper and the shell helper choose the same clang by default ($sh_choice)" $? 0
CUDA_NATIVE_CLANG=$CXX "$CNC" --json >"$W/cnc.json" 2>"$W/cnc-json.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/cnc-json.err" ]
expect_rc "cuda-native-clang --json exits 0 without diagnostics" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$SDK/share/cuda-native/schema/cuda-native-clang-1.schema.json" "$W/cnc.json" >"$W/cnc-json.schema" 2>&1
expect_rc "cuda-native-clang --json validates against cuda-native-clang-1" $? 0
python3 -I - "$W/cnc.json" "$CXX" "$check_version" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
major, minor, patch = (int(p) for p in sys.argv[3].split("."))
assert doc["path"] == sys.argv[2] and doc["version"] == sys.argv[3]
assert (doc["major"], doc["minor"], doc["patch"]) == (major, minor, patch)
PY
expect_rc "cuda-native-clang --json names the path and the version as numbers" $? 0
# Time: O(fixtures).  Space: O(1).
for fx in old19 nonvptx nover missing short21 stale; do
	CUDA_NATIVE_CLANG=$W/fx/$fx "$CNC" >"$W/cnc-$fx.out" 2>"$W/cnc-$fx.err"
	rc_c=$?
	CUDA_NATIVE_CLANG=$W/fx/$fx sh -c '. "$1"; cuda_native_clang "$2"' sh "$CN/tools/cuda-native-clang.sh" "$SDK" >/dev/null 2>"$W/sh-$fx.err"
	rc_sh=$?
	[ $rc_c -eq 2 ] && [ $rc_sh -eq 2 ] && [ ! -s "$W/cnc-$fx.out" ] &&
	    grep -Fq "pkg install llvm$clang_pkg" "$W/cnc-$fx.err" &&
	    grep -Fq "pkg install llvm$clang_pkg" "$W/sh-$fx.err" &&
	    grep -Fq 'set CUDA_NATIVE_CLANG' "$W/cnc-$fx.err"
	expect_rc "the C helper and the shell helper both refuse the fixture $fx with the remedy" $? 0
done
[ "$(wc -l <"$W/cnc-stale.err")" -eq 1 ] && [ "$(wc -l <"$W/sh-stale.err")" -eq 1 ] &&
    grep -q "SDK CUDA version" "$W/cnc-stale.err" && grep -q "SDK CUDA version" "$W/sh-stale.err"
expect_rc "both finders explain an incompatible CUDA version in one line" $? 0
CUDA_NATIVE_CLANG=$W/fx/noarch121 "$CNC" >"$W/cnc-fx.out" 2>&1
rc=$?
[ $rc -eq 0 ] && [ "$(cat "$W/cnc-fx.out")" = "$W/fx/noarch121" ]
expect_rc "CUDA_NATIVE_CLANG wins over the search in the C helper" $? 0
for fx in old19 nonvptx; do
	CUDA_NATIVE_CLANG=$W/fx/$fx "$CNC" --json >"$W/cnc-$fx.json" 2>"$W/cnc-$fx.jerr"
	rc=$?
	[ $rc -eq 2 ] && [ ! -s "$W/cnc-$fx.json" ]
	expect_rc "cuda-native-clang --json writes no JSON when it refuses ($fx)" $? 0
done
mandoc -T lint -W warning "$CN/man/cuda-native-clang.1" >"$W/mandoc-cnc.out" 2>&1
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/mandoc-cnc.out" ]
expect_rc "cuda-native-clang.1 is mandoc -T lint -W warning clean" $? 0

# ---- Full compile, link and launch stubs ---------------------
SCHEMAS=$SDK/share/cuda-native/schema
native_rel=$(sed -n 's/^#define CUDA_NATIVE_VERSION \([0-9][0-9]*\)$/\1/p' "$CN/sdk/include/cuda.h")
native_version=$(printf '%d.%d.%d' \
    $((native_rel / 10000)) $((native_rel % 10000 / 100)) $((native_rel % 100)))
# The sources are POSIX sh even though the installed names have no suffix.
# Only the shared library has version placeholders; the tools are copied as-is.
# Time: O(number of tools).  Space: O(1).
# nvptxas, nvfatbin and cuda-objdump are C programs.
# Time: O(number of tools).  Space: O(1).
[ -x "$SDK/bin/nvptxas" ] && [ -x "$SDK/bin/ptxas" ]
expect_rc "mksdk.sh installs executable nvptxas and ptxas" $? 0
cmp -s "$SDK/bin/nvptxas" "$SDK/bin/ptxas"
expect_rc "nvptxas and ptxas are the same program" $? 0
# Time: O(number of C tools).  Space: O(1).
for tool in nvfatbin fatbinary cuda-objdump; do
	[ -x "$SDK/bin/$tool" ]
	expect_rc "mksdk.sh installs executable $tool" $? 0
done
cmp -s "$SDK/bin/nvfatbin" "$SDK/bin/fatbinary"
expect_rc "nvfatbin and fatbinary are the same program" $? 0
! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/nvfatbin" &&
    ! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/cuda-objdump"
expect_rc "the C tools carry no version placeholder" $? 0
# Time: O(number of installed tool names).  Space: O(1).
for tool in nvptxas ptxas nvfatbin fatbinary; do
	"$SDK/bin/$tool" -h >"$W/$tool-help.out" 2>"$W/$tool-help.err"
	rc=$?
	[ $rc -eq 0 ] && grep -q '^usage: ' "$W/$tool-help.out" && [ ! -s "$W/$tool-help.err" ]
	expect_rc "$tool -h prints usage on stdout" $? 0
done
python3 -I - "$CN/man" "$W/nvfatbin-help.out" "$SDK" "$W" <<'PY'
import re
import subprocess
import sys
from pathlib import Path

# nvfatbin; ptxas has its own suite (cuda_native_ptxas_test.sh), which checks
# its manual, its usage and every option it accepts.
accepted = {
    "nvfatbin": ["-h", "--help", "-64", "-g", "--create", "--image3",
                 "--image", "--version", "--json"],
}
usage_forms = {
    "nvfatbin": ["[-64]", "[-g]", "--create FILE",
                 "--image3=kind=elf|ptx,sm=NNN,file=INPUT",
                 "--image=profile=sm_NNN|compute_NNN,file=INPUT",
                 "--version [--json]", "-h|--help"],
}
for tool, options in accepted.items():
    text = (Path(sys.argv[1]) / (tool + ".1")).read_text(encoding="utf-8")
    usage = Path(sys.argv[2]).read_text(encoding="utf-8")
    lines = usage.splitlines()
    assert lines and all(len(line) <= 80 for line in lines), (tool, "width", lines)
    joined = " ".join(line.strip() for line in lines)
    for option in options:
        macro = r"(?m)^\.Fl " + re.escape(option[1:]) + r"(?:\s*[,.])?$"
        assert re.search(macro, text), (tool, option, "manual")
    for form in usage_forms[tool]:
        assert form in joined, (tool, form, "usage")

# Drive real runs from the same accepted-option table.  Help and version
# forms have their own checks; --json is valid only after --version.
work = Path(sys.argv[4]) / "accepted-options"
work.mkdir()
ptx = work / "input.ptx"
ptx.write_text(".version 8.7\n.target sm_120\n.visible .entry accepted() { ret; }\n", encoding="ascii")
elf = work / "input.o"
elf.write_bytes(b"CUDA-NATIVE-STUB-CUBIN 1\narch=sm_120\n---\n")
for tool, options in accepted.items():
    for index, option in enumerate(options):
        if option in ("-h", "--help", "--version", "--json"):
            continue
        output = work / ("%s-%d.out" % (tool, index))
        image = "--image3=kind=elf,sm=120,file=" + str(elf)
        extra = {
            "--create": ["--create", str(output)],
            "--image3": ["--image3=kind=ptx,sm=120,file=" + str(ptx)],
            "--image": ["--image=profile=compute_120,file=" + str(ptx)],
        }.get(option, [option])
        command = [str(Path(sys.argv[3]) / "bin" / tool)] + extra + [
            "--create", str(output), image]
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        assert result.returncode == 0, (tool, option, result.stderr.decode("utf-8", "replace"))
        assert output.read_bytes().startswith(b"\x10\xff\x10\xad"), (tool, option, "output")
PY
expect_rc "the nvfatbin manual, exact usage grammar, width and real accepted-option runs agree" $? 0
python3 -I - "$W/nvptxas-help.out" "$W/ptxas-help.out" \
    "$W/nvfatbin-help.out" "$W/fatbinary-help.out" <<'PY'
import sys
from pathlib import Path
# The C tools name themselves the way they were invoked.
names = {"nvptxas-help.out": "nvptxas", "ptxas-help.out": "ptxas",
         "nvfatbin-help.out": "nvfatbin", "fatbinary-help.out": "fatbinary"}
for path in sys.argv[1:]:
    first = Path(path).read_text(encoding="utf-8").splitlines()[0]
    assert first.startswith("usage: " + names[Path(path).name] + " "), (path, first)
fatbin = Path(sys.argv[3]).read_text(encoding="utf-8")
assert "--image3=kind=elf|ptx,sm=NNN,file=INPUT" in fatbin
PY
expect_rc "usage names the program the way it was invoked" $? 0
"$SDK/bin/fatbinary" -64 --create "$W/alias-name.fatbin" \
    >"$W/alias-name.out" 2>"$W/alias-name.err"
rc=$?
[ $rc -eq 2 ] && grep -q '^fatbinary: ' "$W/alias-name.err"
expect_rc "the fatbinary alias names itself in its diagnostics" $? 0

# Text and JSON versions have one source and one strict schema.
# Time: O(number of canonical tools).  Space: O(version JSON).
for tool in nvptxas nvfatbin; do
	"$SDK/bin/$tool" --version >"$W/$tool-version.out" 2>"$W/$tool-version.err"
	rc=$?
	if [ "$tool" = nvptxas ]; then
		[ $rc -eq 0 ] && grep -Fqx "BSD Native CUDA PTX assembler $native_version" "$W/$tool-version.out" &&
		    grep -Fqx "Build cuda-native_$native_version" "$W/$tool-version.out" &&
		    [ ! -s "$W/$tool-version.err" ]
	else
		[ $rc -eq 0 ] && grep -Fqx "$tool (cuda-native) $native_version stub" "$W/$tool-version.out" &&
		    [ ! -s "$W/$tool-version.err" ]
	fi
	expect_rc "$tool --version prints the cuda.h version" $? 0
	"$SDK/bin/$tool" --version --json >"$W/$tool-version.json" 2>"$W/$tool-version-json.err"
	rc=$?
	[ $rc -eq 0 ] && [ ! -s "$W/$tool-version-json.err" ]
	expect_rc "$tool --version --json exits 0 without diagnostics" $? 0
	if [ "$tool" = nvptxas ]; then
		_schema=nvptxas-version-1
	else
		_schema=cuda-native-tool-1
	fi
	python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
	    "$SCHEMAS/$_schema.schema.json" "$W/$tool-version.json" \
	    >"$W/$tool-version.schema" 2>&1
	expect_rc "$tool --version --json validates against $_schema" $? 0
	python3 -I - "$W/$tool-version.json" "$tool" "$native_version" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
major, minor, patch = (int(part) for part in sys.argv[3].split("."))
assert doc["tool"] == sys.argv[2] and doc["version"] == sys.argv[3]
assert [doc["version_major"], doc["version_minor"], doc["version_patch"]] == [major, minor, patch]
if sys.argv[2] == "nvfatbin":
    assert doc["stub"] is True and doc["track"] == "2427"
else:
    assert "stub" not in doc and "track" not in doc
PY
	expect_rc "$tool JSON names its tool and its version parts" $? 0
done

# The C tools carry their version data in their own sources; the installed
# copies hold no placeholder.
[ "$(grep -c 's/@CUDA_NATIVE_VERSION@/$rel_version/g' "$CN/mksdk.sh")" -eq 1 ] &&
    ! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/nvptxas" &&
    grep -Fq '@CUDA_NATIVE_VERSION@' "$CN/ptxas/ptxas.h"
expect_rc "one mksdk substitution serves every source file with placeholders" $? 0
grep -Fq '@CUDA_NATIVE_VERSION@' "$CN/fatbin/nvfatbin.c" &&
    grep -Fq '@CUDA_NATIVE_VERSION_MAJOR@' "$CN/fatbin/nvfatbin.c" &&
    grep -Fq '@CUDA_NATIVE_VERSION@' "$CN/fatbin/cuda-objdump.c" &&
    ! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/nvfatbin" &&
    ! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/cuda-objdump"
expect_rc "the C tools carry the substituted version data" $? 0
grep -Fq '2427' "$CN/fatbin/nvfatbin.c" &&
    ! grep -Fq '2427' "$CN/fatbin/cuda-objdump.c" &&
    ! grep -Fq '2427' "$CN/ptxas/ptxas.h"
expect_rc "the 2427 literal lives in the version data of nvfatbin, not in an option message" $? 0
grep -Fq 'CUDA_NATIVE_VERSION_TEXT' "$CN/fatbin/nvfatbin.c" &&
    grep -Fq 'show_version' "$CN/fatbin/nvfatbin.c"
expect_rc "the C tool carries its own version data" $? 0
cp -R "$SDK" "$W/sdk-relocated"
"$W/sdk-relocated/bin/ptxas" --version >"$W/relocated-ptxas.out" 2>"$W/relocated-ptxas.err"
rc=$?
[ $rc -eq 0 ] && grep -Fqx "BSD Native CUDA PTX assembler $native_version" "$W/relocated-ptxas.out" &&
    [ ! -s "$W/relocated-ptxas.err" ]
expect_rc "a relocated ptxas needs nothing beside it" $? 0
mkdir -p "$W/symlink-bin"
# Time: O(number of canonical tools).  Space: O(one version line).
for tool in nvptxas nvfatbin; do
	ln -s "$SDK/bin/$tool" "$W/symlink-bin/$tool"
	"$W/symlink-bin/$tool" --version >"$W/symlink-$tool.out" 2>"$W/symlink-$tool.err"
	rc=$?
	[ $rc -eq 0 ] && [ -s "$W/symlink-$tool.out" ] && [ ! -s "$W/symlink-$tool.err" ]
	expect_rc "$tool answers when invoked through a symlink" $? 0
done

# Dropping the first major-version sed expression used to affect only the
# placeholder-free tools.  It must now damage the shared library and be seen.
# Dropping the major-version substitution must be caught: the C tools carry
# the same placeholders, so the build itself fails without it.
cp -R "$CN" "$W/cn-substitution"
awk '!done && /s\/@CUDA_NATIVE_VERSION_MAJOR@/ { done=1; next } { print }' \
    "$W/cn-substitution/mksdk.sh" >"$W/cn-substitution/mksdk.sh.new" &&
    mv "$W/cn-substitution/mksdk.sh.new" "$W/cn-substitution/mksdk.sh"
sh "$W/cn-substitution/mksdk.sh" "$W/sdk-substitution" >"$W/substitution-mutant.log" 2>&1
rc=$?
[ $rc -ne 0 ] && grep -q 'CUDA_NATIVE_VERSION_MAJOR' "$W/substitution-mutant.log"
expect_rc "mutant: dropping the major-version substitution is caught" $? 0

[ -f "$SDK/lib64/libcudart.so.13" ] && [ -L "$SDK/lib64/libcudart.so" ] &&
    [ "$(readlink "$SDK/lib64/libcudart.so")" = libcudart.so.13 ]
expect_rc "mksdk.sh builds libcudart.so.13 and its relative linker symlink" $? 0
grep -Fq -- '-fuse-ld=lld' "$CN/mksdk.sh"
expect_rc "mksdk.sh explicitly selects the LLD linker for libcudart" $? 0
"$LLVM/bin/llvm-readelf" -p .comment "$SDK/lib64/libcudart.so.13" >"$W/cudart.comment" 2>&1
rc=$?
[ $rc -eq 0 ] && grep -q 'LLD' "$W/cudart.comment"
expect_rc "libcudart's .comment identifies the LLD linker" $? 0
diff -r "$CN/schema" "$SCHEMAS" >"$W/schemas.diff" 2>&1
expect_rc "the complete schema directory is installed unchanged" $? 0

# A newly added schema must be checked and installed without editing a second
# list.  Recursive comparison notices both a missing and an extra installed file.
cp -R "$CN" "$W/cn-extra-schema"
cat >"$W/cn-extra-schema/schema/extra-1.schema.json" <<'JSON'
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "urn:cloudbsd:cuda-native:schema:extra/1",
  "type": "object"
}
JSON
sh "$W/cn-extra-schema/mksdk.sh" "$W/sdk-extra-schema" >"$W/extra-schema.log" 2>&1
build_rc=$?
diff -r "$W/cn-extra-schema/schema" "$W/sdk-extra-schema/share/cuda-native/schema" \
    >"$W/extra-schema.diff" 2>&1
rc=$?
[ "$build_rc" -eq 0 ] && [ "$rc" -eq 0 ]
expect_rc "mutant: an extra source schema is installed and recursively compared" $? 0
python3 -I - "$SDK/version.json" "$CN/sdk/include/cuda.h" <<'PY'
import json, re, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
with open(sys.argv[2], encoding="utf-8") as f:
    text = f.read()
def macro(name):
    return int(re.search(r"^#define %s ([0-9]+)$" % name, text, re.M).group(1))
api = macro("CUDA_VERSION")
rel = macro("CUDA_NATIVE_VERSION")
api_version = "%d.%d.%d" % (api // 1000, api % 1000 // 10, 0)
rel_version = "%d.%d.%d" % (rel // 10000, rel % 10000 // 100, rel % 100)
assert doc["cuda"] == {"name": "cuda-native", "version": api_version,
                       "major": api // 1000, "minor": api % 1000 // 10, "patch": 0}
assert doc["cuda_native"] == {"version": rel_version, "major": rel // 10000,
                              "minor": rel % 10000 // 100, "patch": rel % 100,
                              "track": "2380"}
PY
expect_rc "version.json agrees with CUDA_VERSION and CUDA_NATIVE_VERSION" $? 0

# full_obj TAG [clang CUDA options...]: compile launch_main.cu completely and
# capture both tools' JSONL records in TAG.trace.
full_obj()
{
	_full_tag=$1
	shift
	: >"$W/$_full_tag.trace"
	PATH="$SDK/bin:$PATH" CUDA_NATIVE_TRACE="$W/$_full_tag.trace" \
	    "$CXX" -O2 -Werror -x cuda --cuda-path="$SDK" "$@" \
	    -c "$K/launch_main.cu" -o "$W/$_full_tag.o" \
	    >"$W/$_full_tag.log" 2>&1
}

full_obj full120 --cuda-gpu-arch=sm_120
expect_rc "launch_main: full compile for sm_120" $? 0
full_obj fullg -g --cuda-gpu-arch=sm_120
expect_rc "launch_main: full -g compile for sm_120" $? 0
container_magic=$(printf '\020\377\020\255')
[ -f "$W/full120.o" ] && grep -q -a -F "$container_magic" "$W/full120.o" &&
    ! grep -q -a -F 'NVFATBIN-STUB-1' "$W/full120.o"
expect_rc "the full object embeds the cuda-native fatbin container, not the old NV-prefixed magic" $? 0
full_obj full121 --cuda-gpu-arch=sm_121
expect_rc "launch_main: full compile for sm_121" $? 0
full_obj fulltwo --cuda-gpu-arch=sm_120 --cuda-gpu-arch=sm_121
expect_rc "launch_main: one full compile for sm_120 and sm_121" $? 0
full_obj fulllegacy --no-offload-new-driver --cuda-gpu-arch=sm_120
expect_rc "launch_main: full compile with the old driver keeps ELF and PTX" $? 0

# check_trace TAG PT_COUNT ARCHES MEMBERS KINDS: split mixed JSONL by tool,
# prove the observed call/member/architecture sequence, then validate each
# record with the repository's deliberately small JSON Schema validator.
check_trace()
{
	_ct_tag=$1
	python3 -I - "$W/$_ct_tag.trace" "$W/$_ct_tag.ptxas" "$W/$_ct_tag.fatbin" \
	    "$2" "$3" "$4" "$5" <<'PY'
import json, sys
trace, pt_name, fb_name = sys.argv[1:4]
pt_count = int(sys.argv[4])
arches = sys.argv[5].split(",")
members = int(sys.argv[6])
kinds = sys.argv[7].split(",")
with open(trace, encoding="utf-8") as f:
    records = [json.loads(line) for line in f if line.strip()]
pt = [r for r in records if r.get("tool") == "nvptxas"]
fb = [r for r in records if r.get("tool") == "nvfatbin"]
assert len(records) == len(pt) + len(fb)
assert all(r.get("schema") == (2 if r["tool"] == "nvptxas" else 1) and "version" not in r for r in records)
assert len(pt) == pt_count and len(fb) == 1
assert [r["arch"] for r in pt] == arches
assert len(fb[0]["images"]) == members
assert [i["sm"] for i in fb[0]["images"]] == [int(a[3:]) for a in arches for _ in kinds]
assert [i["kind"] for i in fb[0]["images"]] == kinds * len(arches)
assert [i["arch"] for i in fb[0]["images"]] == [a for a in arches for _ in kinds]
assert all(set(i) == {"kind", "sm", "arch", "file"} for i in fb[0]["images"])
for name, selected in ((pt_name, pt), (fb_name, fb)):
    with open(name, "w", encoding="utf-8") as f:
        for record in selected:
            f.write(json.dumps(record, separators=(",", ":")) + "\n")
PY
	rc=$?
	expect_rc "$_ct_tag trace has the expected tools, architectures and image members" $rc 0
	if [ $rc -eq 0 ]; then
		python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
		    "$SCHEMAS/nvptxas-trace-2.schema.json" "$W/$_ct_tag.ptxas" >"$W/$_ct_tag.ptxas.schema" 2>&1
		expect_rc "$_ct_tag ptxas records validate against their schema" $? 0
		python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
		    "$SCHEMAS/nvfatbin-trace-1.schema.json" "$W/$_ct_tag.fatbin" >"$W/$_ct_tag.fatbin.schema" 2>&1
		expect_rc "$_ct_tag fatbinary records validate against their schema" $? 0
	else
		bad "$_ct_tag trace schemas not run after a malformed trace"
		bad "$_ct_tag trace semantic failure also denies schema passes"
	fi
}
check_trace full120 1 sm_120 1 elf
check_trace full121 1 sm_121 1 elf
check_trace fulltwo 2 sm_120,sm_121 2 elf
check_trace fulllegacy 1 sm_120 2 elf,ptx

# Direct tool checks pin the placeholder headers, unchanged payload after the
# separator, both image payloads, exact member metadata and diagnostics.
printf '.version 8.7\n.target sm_120\n// PTX payload\n.visible .entry ptx_marker() { ret; }\n' >"$W/direct.ptx"
CUDA_NATIVE_TRACE="$W/direct-ptxas.trace" "$SDK/bin/ptxas" -m64 -O3 \
    --gpu-name sm_120 --output-file "$W/direct.o" "$W/direct.ptx" >"$W/direct-ptxas.out" 2>&1
rc=$?
direct_sha=$(/sbin/sha256 -q "$W/direct.ptx")
golden_sha=$(/sbin/sha256 -q "$GOLDEN_IMG")
"$SDK/bin/cuda-objdump" --extract-ptx "$W/direct.payload" "$W/direct.o" >/dev/null 2>&1
"$SDK/bin/cuda-objdump" --extract-code "$W/direct.code" "$W/direct.o" >/dev/null 2>&1
head -c 20 "$W/direct.o" >"$W/direct.magic"
printf 'CUDA-NATIVE-CUBIN 2\n' >"$W/direct.expected-magic"
[ $rc -eq 0 ] && cmp -s "$W/direct.expected-magic" "$W/direct.magic" &&
    cmp -s "$W/direct.ptx" "$W/direct.payload" && cmp -s "$GOLDEN_IMG" "$W/direct.code" &&
    grep -aqx "ptx-sha256=$direct_sha" "$W/direct.o" &&
    grep -aqx "code-sha256=$golden_sha" "$W/direct.o" && ! cmp -s "$W/direct.ptx" "$W/direct.o"
expect_rc "ptxas writes a cubin of version 2 with the code of the helper and the PTX unchanged" $? 0
sed 's/^\.target sm_120$/.target sm_120, debug/' "$W/direct.ptx" >"$W/debug-target.ptx"
"$SDK/bin/ptxas" -m64 -g --dont-merge-basicblocks --return-at-end \
    --gpu-name sm_120 --output-file "$W/debug-target.o" "$W/debug-target.ptx" \
    >"$W/debug-target.out" 2>"$W/debug-target.err"
rc=$?
[ $rc -eq 0 ] && grep -aqx 'arch=sm_120' "$W/debug-target.o" && grep -aqx 'debug=1' "$W/debug-target.o"
expect_rc "ptxas accepts clang's debug options and a .target debug suffix" $? 0
{
	printf '.target sm_120, debug\n'
	printf '.target sm_120\n'
} >"$W/two-targets.ptx"
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 --output-file "$W/two-targets.o" \
    "$W/two-targets.ptx" >"$W/two-targets.out" 2>"$W/two-targets.err"
rc=$?
[ $rc -eq 1 ] && grep -q 'multiple .target lines' "$W/two-targets.err" &&
    [ ! -e "$W/two-targets.o" ]
expect_rc "ptxas counts a suffixed .target when refusing multiple targets" $? 0
sed 's/^\.target sm_120$/.target sm_121/' "$W/direct.ptx" >"$W/mismatch.ptx"
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 --output-file "$W/mismatch.o" "$W/mismatch.ptx" \
    >"$W/mismatch.out" 2>"$W/mismatch.err"
rc=$?
[ $rc -eq 1 ] && grep -q 'sm_120' "$W/mismatch.err" && grep -q 'sm_121' "$W/mismatch.err" &&
    [ ! -e "$W/mismatch.o" ]
expect_rc "ptxas refuses a .target that differs from --gpu-name and names both" $? 0
# A cubin member must be one of our own cubins: a foreign binary is refused
# and never bundled.
printf 'ELF_PAYLOAD\n' >"$W/direct.elf"
"$SDK/bin/fatbinary" -64 --create "$W/foreign.fatbin" \
    --image3=kind=elf,sm=120,file="$W/direct.elf" \
    >"$W/foreign.out" 2>"$W/foreign.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/foreign.fatbin" ] &&
    grep -q 'not a cuda-native cubin' "$W/foreign.err"
expect_rc "fatbinary refuses a foreign binary instead of bundling it" $? 0
CUDA_NATIVE_TRACE="$W/direct-fatbin.trace" "$SDK/bin/fatbinary" -64 \
    --create "$W/direct.fatbin" --image3=kind=elf,sm=120,file="$W/direct.o" \
    --image3=kind=ptx,sm=120,file="$W/direct.ptx" >"$W/direct-fatbin.out" 2>&1
rc=$?
[ $rc -eq 0 ] && [ -s "$W/direct.fatbin" ]
expect_rc "fatbinary writes a container for the cubin and the PTX" $? 0
"$SDK/bin/cuda-objdump" --json "$W/direct.fatbin" >"$W/direct.json" 2>&1
rc=$?
[ $rc -eq 0 ]
expect_rc "cuda-objdump reads the container fatbinary wrote" $rc 0
python3 -I - "$W/direct.json" "$W/direct.o" "$W/direct.ptx" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
members = doc["members"]
assert len(members) == 2, members
assert [m["kind"] for m in members] == ["cubin", "ptx"], members
assert [m["arch"] for m in members] == ["sm_120", "sm_120"], members
assert [m["format"] for m in members] == ["nvcubin/1", "ptx"], members
sizes = [len(open(path, "rb").read()) for path in sys.argv[2:]]
assert [m["size"] for m in members] == sizes, (members, sizes)
assert all(len(m["sha256"]) == 64 for m in members), members
PY
expect_rc "the container keeps both members with their sizes and hashes" $? 0
# A trace that cannot be written is a failure after the container is in
# place: the container stays, and the run ends with a diagnostic.
CUDA_NATIVE_TRACE="$W/no-such-directory/trace" "$SDK/bin/nvfatbin" -64 \
    --create "$W/trace-failed.fatbin" \
    --image3=kind=ptx,sm=120,file="$W/direct.ptx" \
    >"$W/trace-failed.out" 2>"$W/trace-failed.err"
rc=$?
[ $rc -eq 1 ] && [ -s "$W/trace-failed.fatbin" ] &&
    grep -q 'cannot append trace' "$W/trace-failed.err"
expect_rc "a trace that cannot be written leaves the container in place" $? 0
"$SDK/bin/cuda-objdump" --extract 0 "$W/direct-extracted.o" "$W/direct.fatbin" \
    >"$W/direct-extract.out" 2>&1
rc=$?
[ $rc -eq 0 ] && cmp -s "$W/direct.o" "$W/direct-extracted.o"
expect_rc "the container gives the cubin member back byte for byte" $? 0
cat "$CN"/fatbin/cnfatbin*.c >"$W/cnfatbin-all.c"
python3 -I - "$CN/fatbin/nvfatbin.c" "$W/cnfatbin-all.c" <<'PY'
import sys
nvfatbin = open(sys.argv[1], encoding="utf-8").read()
cnfatbin = open(sys.argv[2], encoding="utf-8").read()
# One read per image, and the hash is taken over the bytes that are stored.
assert nvfatbin.count("read_file(images[i].file") == 1, nvfatbin.count("read_file(images[i].file")
assert "cnfatbin_sha256_hex(inputs[i].data, inputs[i].size" in cnfatbin
assert "memcpy(out + members[i].image_offset, inputs[i].data" in cnfatbin
PY
expect_rc "fatbinary reads each image once and hashes the bytes it stores" $? 0
"$SDK/bin/ptxas" --version --json >"$W/ptxas-alias-version.json"
"$SDK/bin/fatbinary" --version --json >"$W/fatbinary-alias-version.json"
python3 -I - "$W/direct-ptxas.trace" "$W/direct-fatbin.trace" \
    "$W/ptxas-alias-version.json" "$W/fatbinary-alias-version.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    pt = [json.loads(line) for line in f if line.strip()]
with open(sys.argv[2], encoding="utf-8") as f:
    fb = [json.loads(line) for line in f if line.strip()]
with open(sys.argv[3], encoding="utf-8") as f:
    pt_version = json.load(f)
with open(sys.argv[4], encoding="utf-8") as f:
    fb_version = json.load(f)
assert len(pt) == 1 and len(fb) == 1
assert pt[0]["tool"] == pt_version["tool"] == "nvptxas"
assert fb[0]["tool"] == fb_version["tool"] == "nvfatbin"
assert pt[0]["schema"] == 2 and fb[0]["schema"] == 1
assert "version" not in pt[0] and "version" not in fb[0]
PY
expect_rc "each alias's trace tool matches its version JSON and uses schema 1" $? 0

mkdir "$W/ptxas-output-dir"
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 --output-file "$W/ptxas-output-dir" \
    "$W/direct.ptx" >"$W/ptxas-output-dir.out" 2>"$W/ptxas-output-dir.err"
rc=$?
[ $rc -eq 1 ] && [ -d "$W/ptxas-output-dir" ] &&
    [ -z "$(ls -A "$W/ptxas-output-dir")" ] &&
    grep -q 'output is a directory' "$W/ptxas-output-dir.err"
expect_rc "ptxas refuses an existing-directory output before creating anything" $? 0
mkdir "$W/fatbin-output-dir"
"$SDK/bin/fatbinary" -64 --create "$W/fatbin-output-dir" \
    --image3=kind=elf,sm=120,file="$W/direct.elf" \
    >"$W/fatbin-output-dir.out" 2>"$W/fatbin-output-dir.err"
rc=$?
[ $rc -eq 1 ] && [ -d "$W/fatbin-output-dir" ] &&
    [ -z "$(ls -A "$W/fatbin-output-dir")" ] &&
    grep -q 'output is a directory' "$W/fatbin-output-dir.err"
expect_rc "fatbinary refuses an existing-directory output before creating anything" $? 0

cr_ptx=$W/$(printf 'input\r.ptx')
cp "$W/direct.ptx" "$cr_ptx"
: >"$W/control-ptxas.trace"
CUDA_NATIVE_TRACE="$W/control-ptxas.trace" "$SDK/bin/ptxas" -m64 \
    --gpu-name sm_120 --output-file "$W/control-ptxas.o" "$cr_ptx" \
    >"$W/control-ptxas.out" 2>"$W/control-ptxas.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/control-ptxas.o" ] &&
    [ ! -s "$W/control-ptxas.trace" ] && grep -q 'control characters' "$W/control-ptxas.err"
expect_rc "ptxas refuses a CR in an input path without tracing it" $? 0
cr_elf=$W/$(printf 'image\r.o')
cp "$W/direct.elf" "$cr_elf"
: >"$W/control-fatbin.trace"
CUDA_NATIVE_TRACE="$W/control-fatbin.trace" "$SDK/bin/fatbinary" -64 \
    --create "$W/control.fatbin" --image3=kind=elf,sm=120,file="$cr_elf" \
    >"$W/control-fatbin.out" 2>"$W/control-fatbin.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/control.fatbin" ] &&
    [ ! -s "$W/control-fatbin.trace" ] && grep -q 'control characters' "$W/control-fatbin.err"
expect_rc "fatbinary refuses a CR in an image path without tracing it" $? 0

utf8_ptx=$W/rené.ptx
utf8_ptx_output=$W/cubin-é.o
cp "$W/direct.ptx" "$utf8_ptx"
CUDA_NATIVE_TRACE="$W/utf8-ptxas.trace" "$SDK/bin/ptxas" -m64 \
    --gpu-name sm_120 --output-file "$utf8_ptx_output" "$utf8_ptx" \
    >"$W/utf8-ptxas.out" 2>"$W/utf8-ptxas.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$utf8_ptx_output" ]
expect_rc "ptxas accepts valid UTF-8 input and output paths" $? 0
utf8_elf=$W/imagé.o
utf8_fatbin=$W/fatbin-é.fatbin
cp "$W/direct.o" "$utf8_elf"
CUDA_NATIVE_TRACE="$W/utf8-fatbin.trace" "$SDK/bin/fatbinary" -64 \
    --create "$utf8_fatbin" --image3=kind=elf,sm=120,file="$utf8_elf" \
    >"$W/utf8-fatbin.out" 2>"$W/utf8-fatbin.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$utf8_fatbin" ] && [ ! -s "$W/utf8-fatbin.err" ]
expect_rc "fatbinary accepts valid UTF-8 image and output paths" $? 0
python3 -I - "$W/utf8-ptxas.trace" "$W/utf8-fatbin.trace" \
    "$utf8_ptx" "$utf8_ptx_output" "$utf8_elf" "$utf8_fatbin" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    pt = json.loads(f.read())
with open(sys.argv[2], encoding="utf-8") as f:
    fb = json.loads(f.read())
assert pt["input"] == sys.argv[3] and pt["output"] == sys.argv[4]
assert fb["images"][0]["file"] == sys.argv[5] and fb["output"] == sys.argv[6]
PY
expect_rc "JSON parsers recover the exact UTF-8 input and output paths" $? 0

invalid_ptx=$W/$(printf 'input\351.ptx')
cp "$W/direct.ptx" "$invalid_ptx"
: >"$W/invalid-ptxas.trace"
CUDA_NATIVE_TRACE="$W/invalid-ptxas.trace" "$SDK/bin/ptxas" -m64 \
    --gpu-name sm_120 --output-file "$W/invalid-ptxas.o" "$invalid_ptx" \
    >"$W/invalid-ptxas.out" 2>"$W/invalid-ptxas.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/invalid-ptxas.o" ] &&
    [ ! -s "$W/invalid-ptxas.trace" ] && grep -q 'invalid UTF-8' "$W/invalid-ptxas.err"
expect_rc "ptxas refuses malformed UTF-8 without emitting output or a trace" $? 0
invalid_elf=$W/$(printf 'image\351.o')
cp "$W/direct.elf" "$invalid_elf"
: >"$W/invalid-fatbin.trace"
CUDA_NATIVE_TRACE="$W/invalid-fatbin.trace" "$SDK/bin/fatbinary" -64 \
    --create "$W/invalid.fatbin" --image3=kind=elf,sm=120,file="$invalid_elf" \
    >"$W/invalid-fatbin.out" 2>"$W/invalid-fatbin.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/invalid.fatbin" ] &&
    [ ! -s "$W/invalid-fatbin.trace" ] && grep -q 'invalid UTF-8' "$W/invalid-fatbin.err"
expect_rc "fatbinary refuses malformed UTF-8 without emitting output or a trace" $? 0

printf 'CUDA-NATIVE-STUB-CUBIN 1\narch=sm_120\n---\n' >"$W/-sabc"
(cd "$W" && "$SDK/bin/fatbinary" -64 --create dash.fatbin \
    --image3=kind=elf,sm=120,file=-sabc) >"$W/dash-image.out" 2>"$W/dash-image.err"
rc=$?
dash_sha=$(cd "$W" && /sbin/sha256 -q -- ./-sabc)
dash_recorded=$("$SDK/bin/cuda-objdump" --json "$W/dash.fatbin" 2>/dev/null |
    python3 -I -c 'import json, sys; print(json.load(sys.stdin)["members"][0]["sha256"])')
[ $rc -eq 0 ] && [ "$dash_recorded" = "$dash_sha" ]
expect_rc "fatbinary hashes a dash-prefixed image as a file, not a sha256 option" $? 0

mkdir "$W/dash-ptx"
# Time: O(number of dash-prefixed fixtures).  Space: O(fixture count).
for dash_input in -sabc -g -O9 --verison --unsupported; do
	cp "$W/direct.ptx" "$W/dash-ptx/$dash_input"
done
dash_index=0
# Time: O(number of accepted dash-prefixed inputs).  Space: O(one output).
for dash_input in -sabc -g -O9; do
	(cd "$W/dash-ptx" && timeout 5 "$SDK/bin/ptxas" -m64 --gpu-name sm_120 \
	    --output-file "dash-$dash_index.o" -- "$dash_input") \
	    >"$W/dash-ptxas-$dash_index.out" 2>"$W/dash-ptxas-$dash_index.err"
	rc=$?
	dash_ptx_sha=$(/sbin/sha256 -q -- "$W/dash-ptx/$dash_input")
	dash_ptx_recorded=$(sed -n 's/^ptx-sha256=//p' \
	    "$W/dash-ptx/dash-$dash_index.o" 2>/dev/null)
	# Compare bytes too, so an option-looking input cannot pass by name alone.
	"$SDK/bin/cuda-objdump" --extract-ptx "$W/dash-ptx/dash-$dash_index.payload" \
	    "$W/dash-ptx/dash-$dash_index.o" >/dev/null 2>&1
	[ $rc -eq 0 ] && [ "$dash_ptx_recorded" = "$dash_ptx_sha" ] &&
	    cmp -s "$W/direct.ptx" "$W/dash-ptx/dash-$dash_index.payload"
	expect_rc "ptxas -- $dash_input hashes and preserves the intended PTX" $? 0
	dash_index=$((dash_index + 1))
done
# Existing files must never turn unrecognised options into operands.
# Time: O(number of unsupported spellings).  Space: O(1).
for dash_input in -sabc -O9 --verison --unsupported; do
	(cd "$W/dash-ptx" && "$SDK/bin/ptxas" -m64 --gpu-name sm_120 \
	    --output-file refused.o "$dash_input") \
	    >"$W/dash-refused.out" 2>"$W/dash-refused.err"
	rc=$?
	[ $rc -eq 2 ] && [ ! -e "$W/dash-ptx/refused.o" ] &&
	    grep -Fq -- "unsupported option $dash_input" "$W/dash-refused.err"
	expect_rc "an existing $dash_input file does not legitimise an unsupported option" $? 0
done
(cd "$W/dash-ptx" && "$SDK/bin/ptxas" -m64 --gpu-name sm_120 \
    --output-file two-after-delimiter.o -- -g -sabc) \
    >"$W/two-after-delimiter.out" 2>"$W/two-after-delimiter.err"
rc=$?
[ $rc -eq 2 ] && grep -Fq 'only one PTX input is accepted' "$W/two-after-delimiter.err" &&
    [ ! -e "$W/dash-ptx/two-after-delimiter.o" ]
expect_rc "after -- every argument is positional and a second input is refused" $? 0

# An option added only to the validator must not leave a second parser spinning.
cp -R "$CN" "$W/cn-parse-once"
sed -i '' 's/strcmp(arg, "-64") == 0 || strcmp(arg, "-g") == 0/strcmp(arg, "-64") == 0 || strcmp(arg, "-g") == 0 || strcmp(arg, "-v") == 0/' \
    "$W/cn-parse-once/fatbin/nvfatbin.c"
sh "$W/cn-parse-once/mksdk.sh" "$W/sdk-parse-once" >"$W/parse-once-mksdk.log" 2>&1
build_rc=$?
timeout 5 "$W/sdk-parse-once/bin/fatbinary" -64 -v --create "$W/parse-once.fatbin" \
    --image3=kind=elf,sm=120,file="$W/direct.o" \
    >"$W/parse-once.out" 2>"$W/parse-once.err"
rc=$?
[ $build_rc -eq 0 ] && [ $rc -eq 0 ] && [ -s "$W/parse-once.fatbin" ]
expect_rc "fatbinary parses an accepted option once (mutant guarded by timeout 5)" $? 0

"$SDK/bin/ptxas" --unsupported >"$W/ptxas-refuse.out" 2>"$W/ptxas-refuse.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx 'ptxas: unsupported option --unsupported; not supported by ptxas; see nvptxas(1); use -h for usage' "$W/ptxas-refuse.err"
expect_rc "ptxas rejects an unsupported option with rc 2 and its diagnostic" $? 0
"$SDK/bin/fatbinary" --unsupported >"$W/fatbin-refuse.out" 2>"$W/fatbin-refuse.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx 'fatbinary: unsupported option --unsupported; not supported by the cuda-native stub; see nvfatbin(1); use -h for usage' "$W/fatbin-refuse.err"
expect_rc "fatbinary rejects an unsupported option with rc 2 and its diagnostic" $? 0
"$SDK/bin/nvfatbin" --unsupported >"$W/nvfatbin-refuse.out" 2>"$W/nvfatbin-refuse.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx 'nvfatbin: unsupported option --unsupported; not supported by the cuda-native stub; see nvfatbin(1); use -h for usage' "$W/nvfatbin-refuse.err"
expect_rc "nvfatbin names itself in its diagnostics" $? 0
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 --output-file "$W/two-inputs.o" \
    "$W/direct.ptx" "$W/direct.ptx" >"$W/two-inputs.out" 2>"$W/two-inputs.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx "ptxas: unexpected argument $W/direct.ptx; only one PTX input is accepted" \
    "$W/two-inputs.err" && [ ! -e "$W/two-inputs.o" ]
expect_rc "ptxas reports a second input as an unexpected argument" $? 0
"$SDK/bin/fatbinary" -64 --create "$W/stray.fatbin" stray.o \
    --image3=kind=elf,sm=120,file="$W/direct.elf" >"$W/stray.out" 2>"$W/stray.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx 'fatbinary: unexpected argument stray.o; images are given with --image3= or --image=' \
    "$W/stray.err" && [ ! -e "$W/stray.fatbin" ]
expect_rc "fatbinary reports a stray operand as an unexpected argument" $? 0
! grep -Eqi 'real assembler is not provided|not an assembler|placeholder' "$CN/man/nvptxas.1"
expect_rc "nvptxas(1) does not call the tool a placeholder writer any more" $? 0
"$SDK/bin/ptxas" -m64 "$W/direct.ptx" >/dev/null 2>&1
expect_rc "ptxas requires --gpu-name" $? 2
"$SDK/bin/fatbinary" -64 --create "$W/refused.fatbin" >/dev/null 2>&1
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/refused.fatbin" ]
expect_rc "fatbinary requires at least one image and leaves no output" $? 0
"$SDK/bin/fatbinary" -64 --create "$W/missing.fatbin" \
    --image3=kind=elf,sm=120,file="$W/does-not-exist" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/missing.fatbin" ]
expect_rc "fatbinary fails a missing image read without leaving output" $? 0

# Link through the unversioned symlink, run the host program, and inspect the
# runtime's exports.  The program runs the vector add through the real
# runtime on the fake provider and fails unless both launches succeed.
: >"$W/link.trace"
PATH="$SDK/bin:$PATH" CUDA_NATIVE_TRACE="$W/link.trace" \
    "$CXX" -O2 -Werror -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    --cuda-include-ptx=sm_120 \
    "$K/launch_main.cu" -L"$SDK/lib64" -Wl,-rpath,"$SDK/lib64" -lcudart \
    -fuse-ld=lld -o "$W/launch_main" >"$W/link.log" 2>&1
expect_rc "launch_main: full CUDA compile and link against libcudart" $? 0
CUDA_NATIVE_BACKEND=fake "$W/launch_main" >"$W/launch.out" 2>"$W/launch.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=0' "$W/launch.out" && grep -qx 'chevron=0' "$W/launch.out" &&
    grep -qx 'roundtrip=1' "$W/launch.out" && [ ! -s "$W/launch.err" ]
expect_rc "the linked program runs the vector add through the real runtime and every launch reports success (0)" $? 0
# The same options as the manual's full-link SYNOPSIS, with its placeholders
# replaced by this test's SDK, source and output.
"$CXX" -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    --cuda-include-ptx=sm_120 \
    "$K/launch_main.cu" -L"$SDK/lib64" -lcudart -Wl,-rpath,"$SDK/lib64" \
    -o "$W/synopsis-main" >"$W/synopsis-link.log" 2>&1 &&
    CUDA_NATIVE_BACKEND=fake "$W/synopsis-main" >"$W/synopsis-run.out" 2>"$W/synopsis-run.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=0' "$W/synopsis-run.out" && [ ! -s "$W/synopsis-run.err" ]
expect_rc "a binary linked with the SYNOPSIS options starts and returns launch=0" $? 0
python3 -I - "$CN/man/cuda-native-toolchain.7" "$SRC/README.md" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    toolchain = f.read()
with open(sys.argv[2], encoding="utf-8") as f:
    readme = f.read()
assert '.Fl Wl,-rpath, Ns Qq $PWD/ Ns Ar outdir/lib64' in toolchain
assert '.Fl Wl,-rpath, Ns Ar outdir/lib64' not in toolchain
assert '-Wl,-rpath,obj/' not in readme
PY
expect_rc "every documented RUNPATH is absolute" $? 0
python3 -I - "$SRC/README.md" <<'PY'
import sys
from pathlib import Path
rows = [line for line in Path(sys.argv[1]).read_text(encoding="utf-8").splitlines()
        if line.startswith("| CUDA, native |")]
assert len(rows) == 1, rows
row = rows[0]
assert "not started" not in row, row
for text in ("in progress", "libcudart_static.a", "libcudadevrt.a",
             "runs no device code"):
    assert text in row, (text, row)
for text in ("stub", "801", "link-only"):
    assert text not in row, (text, row)
assert "in progress (" not in row, row
assert "Track" not in row, row
PY
expect_rc "README native CUDA status says in progress without a milestone code" $? 0
mkdir -p "$W/manual-example/obj" "$W/manual-example/elsewhere"
cp -R "$SDK" "$W/manual-example/obj/cuda-native"
(
    cd "$W/manual-example" && "$CXX" -x cuda --cuda-path=obj/cuda-native \
        --cuda-gpu-arch=sm_120 "$K/launch_main.cu" -Lobj/cuda-native/lib64 \
        -Wl,-rpath,"$PWD/obj/cuda-native/lib64" -lcudart --cuda-include-ptx=sm_120 \
        -o manual-main
) >"$W/manual-example-link.log" 2>&1 &&
    (cd "$W/manual-example/elsewhere" && CUDA_NATIVE_BACKEND=fake "$W/manual-example/manual-main") \
    >"$W/manual-example-run.out" 2>"$W/manual-example-run.err"
rc=$?
"$LLVM/bin/llvm-readelf" -d "$W/manual-example/manual-main" >"$W/manual-example.dynamic" 2>&1
python3 -I - "$W/manual-example.dynamic" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    lines = [line for line in f if "(RUNPATH)" in line or "(RPATH)" in line]
assert lines
for line in lines:
    path = line.rsplit("[", 1)[1].split("]", 1)[0]
    assert path.startswith("/") or path.startswith("$ORIGIN"), path
PY
check_rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=0' "$W/manual-example-run.out" &&
    [ ! -s "$W/manual-example-run.err" ] && [ $check_rc -eq 0 ]
expect_rc "the absolute-RUNPATH example links and runs from another directory" $? 0
CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_STUB_TRACE=1 "$W/launch_main" >"$W/launch-trace.out" 2>"$W/launch-trace.jsonl"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=0' "$W/launch-trace.out" && [ -s "$W/launch-trace.jsonl" ]
expect_rc "CUDA_NATIVE_STUB_TRACE=1 keeps the launch result and writes runtime JSONL" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$SCHEMAS/cuda-native-stub-trace-1.schema.json" "$W/launch-trace.jsonl" \
    >"$W/launch-trace.schema" 2>&1
expect_rc "every runtime trace line validates against cuda-native-stub-trace-1" $? 0
CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_STUB_TRACE="$W/runtime-path.jsonl" "$W/launch_main" \
    >"$W/runtime-path.out" 2>"$W/runtime-path.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=0' "$W/runtime-path.out" &&
    [ ! -s "$W/runtime-path.err" ] && [ -s "$W/runtime-path.jsonl" ]
expect_rc "CUDA_NATIVE_STUB_TRACE accepts a path and leaves stderr clean" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$SCHEMAS/cuda-native-stub-trace-1.schema.json" "$W/runtime-path.jsonl" \
    >"$W/runtime-path.schema" 2>&1
expect_rc "runtime JSONL written to a path validates against the trace schema" $? 0
CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_STUB_TRACE="$W/no-such-trace-dir/trace.jsonl" "$W/launch_main" \
    >"$W/unwritable-trace.out" 2>"$W/unwritable-trace.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=0' "$W/unwritable-trace.out" &&
    [ "$(wc -l <"$W/unwritable-trace.err")" -eq 1 ] &&
    grep -Fq 'libcudart: cannot open trace file ' "$W/unwritable-trace.err" &&
    grep -Fq 'tracing is disabled' "$W/unwritable-trace.err" &&
    grep -Fq 'CUDA_NATIVE_STUB_TRACE' "$W/unwritable-trace.err" &&
    grep -Fq 'writable path or unset it' "$W/unwritable-trace.err" &&
    [ ! -e "$W/no-such-trace-dir/trace.jsonl" ]
expect_rc "an unwritable trace states its consequence, variable and recovery once" $? 0

# Interpose issetugid at compile time; no set-id executable or root is needed.
cat >"$W/trace_setid.c" <<'EOF'
/* Copyright (c) 2026 REVYTECH, Inc. */
/* SPDX-License-Identifier: BSD-2-Clause */
#include <unistd.h>
static int
fake_issetugid(void)
{
	return 1;
}
#define issetugid fake_issetugid
#include "cudart_trace.c"
int
main(int argc, char **argv)
{
	FILE *stream;

	if (argc != 2 || fake_issetugid() != 1)
		return 2;
	if (setenv("CUDA_NATIVE_STUB_TRACE", argv[1], 1) != 0)
		return 2;
	stream = trace_open();
	if (stream != NULL) {
		if (stream != stderr)
			fclose(stream);
		return 1;
	}
	return access(argv[1], F_OK) == -1 ? 0 : 1;
}
EOF
"$LLVM/bin/clang" -std=gnu11 -Wall -Wextra -Werror -I"$SRC/lib/libcudart" \
    -I"$CN/sdk/include" "$W/trace_setid.c" \
    -o "$W/trace_setid" >"$W/trace-setid-build.log" 2>&1 &&
    "$W/trace_setid" "$W/setid-must-not-exist.jsonl" \
    >"$W/trace-setid.out" 2>"$W/trace-setid.err"
rc=$?
[ $rc -eq 0 ] && [ ! -e "$W/setid-must-not-exist.jsonl" ] &&
    [ ! -s "$W/trace-setid.out" ] && [ ! -s "$W/trace-setid.err" ]
expect_rc "an issetugid test hook suppresses CUDA_NATIVE_STUB_TRACE and creates no file" $? 0

# Force only the registration calloc to fail; no resource exhaustion is needed.
# The registration of the runtime is compiled into the program with its own
# calloc; every other object of the runtime is the real one.
cat >"$W/register_oom.c" <<'EOF'
/* Copyright (c) 2026 REVYTECH, Inc. */
/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>
static void *
fake_calloc(size_t count, size_t size)
{
	(void)count;
	(void)size;
	return NULL;
}
#define calloc fake_calloc
#include "cudart_register.c"
int
main(void)
{
	static const char ptx[] = ".target sm_120\n";
	struct cnfatbin_input input;
	struct cudart_fatbin_wrapper wrapper = {
		CUDART_FATBIN_WRAPPER_MAGIC, 1, NULL, NULL
	};
	uint8_t *buffer = NULL;
	size_t size = 0;

	memset(&input, 0, sizeof(input));
	input.kind = CNFATBIN_KIND_PTX;
	input.sm = 120;
	input.data = (const uint8_t *)ptx;
	input.size = sizeof(ptx) - 1;
	if (cnfatbin_write(&input, 1, &buffer, &size) != CNFATBIN_OK)
		return 1;
	wrapper.data = buffer;
	if (cnfatbin_register_mapping(buffer, size) != 0)
		return 1;
	return __cudaRegisterFatBinary(&wrapper) == NULL ? 0 : 1;
}
EOF
OOM_SRCS=
for _f in $(sh "$CN/sources.sh" runtime "$SRC"); do
	case $_f in
	*/cudart_register.c) ;;
	*) OOM_SRCS="$OOM_SRCS $SRC/$_f" ;;
	esac
done
"$LLVM/bin/clang" -std=gnu11 -Wall -Wextra -Werror -I"$SRC/lib/libcudart" \
    -I"$CN/sdk/include" -I"$CN/fatbin" "$W/register_oom.c" \
    $OOM_SRCS "$CN"/fatbin/cnfatbin*.c "$CN"/fatbin/cncubin.c "$CN"/fatbin/cncubin_write.c -lthr \
    -o "$W/register_oom" >"$W/register-oom-build.log" 2>&1 &&
    "$W/register_oom" >"$W/register-oom.out" 2>"$W/register-oom.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/register-oom.out" ] &&
    grep -Fqx 'libcudart: host memory is exhausted; the fat binary was not registered' \
    "$W/register-oom.err" &&
    ! grep -Eq 'freeing|raising|rerunning|rebuild|--cuda-path' "$W/register-oom.err"
expect_rc "a registration allocation failure states only host-memory exhaustion" $? 0
python3 -I - "$W/launch-trace.jsonl" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    records = [json.loads(line) for line in f if line.strip()]
def events(name):
    return [r for r in records if r.get("event") == name]
registered = events("register_fatbin")
functions = events("register_function")
launches = events("launch")
# launch_main is built with --cuda-include-ptx: the fat binary holds the
# image of the architecture and its PTX.
assert len(registered) == 1 and registered[0]["members"] == 2
assert len(functions) == 1 and "vadd" in functions[0]["name"]
assert len(launches) == 2 and all(r["status"] == 0 for r in launches)
assert len(events("register_fatbin_end")) == 1
unregistered = events("unregister_function")
assert len(unregistered) == 1 and "vadd" in unregistered[0]["name"]
assert len(events("unregister_fatbin")) == 1
assert len(records) == 7
PY
expect_rc "runtime trace records one two-member fatbin, vadd, end/unregister and two successful launches" $? 0
"$LLVM/bin/llvm-readelf" -d "$W/launch_main" >"$W/launch.dynamic" 2>&1
grep -q 'NEEDED.*libcudart.so.13' "$W/launch.dynamic"
expect_rc "the executable needs libcudart.so.13" $? 0
"$LLVM/bin/llvm-nm" -D --defined-only "$SDK/lib64/libcudart.so.13" >"$W/cudart.nm" 2>&1
rc=$?
# Time: O(number of required runtime symbols x nm output).  Space: O(nm output).
for sym in cudaLaunchKernel __cudaPushCallConfiguration __cudaPopCallConfiguration \
    __cudaRegisterFatBinary __cudaRegisterFatBinaryEnd __cudaUnregisterFatBinary \
    __cudaRegisterFunction __cudaRegisterVar __cudaRegisterManagedVar \
    __cudaRegisterSurface __cudaRegisterTexture; do
	grep -Eq "[[:space:]]$sym(@@.*)?$" "$W/cudart.nm" || rc=1
done
expect_rc "libcudart exports every launch and registration symbol clang emits" $rc 0

# clang's device image for an -emit-llvm compile is an LLVM IR file, and
# only our own cubins are bundled, so the compile fails.  The real
# fatbinary runs here: a stub would hide the limitation the manual
# documents.
"$CXX" -O0 -g0 -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    -S -emit-llvm "$K/vector_add.cu" -o "$W/registered.ll" \
    >"$W/registered.log" 2>&1
rc=$?
[ $rc -ne 0 ] && [ ! -e "$W/registered.ll" ] &&
    grep -q 'not a cuda-native cubin' "$W/registered.log" &&
    grep -q 'fatbinary command failed' "$W/registered.log"
expect_rc "the -emit-llvm compile is refused with the named message" $? 0
sed -n 1,3p "$W/registered.log"

# Pin the call graph behind the manual: main calls push then the generated
# device stub; that stub pops the configuration before calling the runtime.
"$CXX" -O0 -g0 -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    --cuda-host-only -S -emit-llvm "$K/launch_main.cu" -o "$W/launch-order.ll" \
    >"$W/launch-order.log" 2>&1
rc=$?
[ $rc -eq 0 ] && python3 -I - "$W/launch-order.ll" <<'PY'
import re, sys
with open(sys.argv[1], encoding="utf-8") as f:
    ir = f.read()
def body(name):
    match = re.search(r"^define [^\n]*@" + re.escape(name) + r"\([^\n]*\).*?^}", ir, re.M | re.S)
    assert match is not None, name
    return match.group(0)
def calls(text):
    return [name for line in text.splitlines() if " call " in line or line.lstrip().startswith("call ")
            for name in re.findall(r"@([A-Za-z0-9_]+)\(", line)]
main = [name for name in calls(body("main"))
        if name in ("__cudaPushCallConfiguration", "__cudaPopCallConfiguration",
                    "cudaLaunchKernel") or "__device_stub__vadd" in name]
stub_name = next(name for name in main if "__device_stub__vadd" in name)
stub = [name for name in calls(body(stub_name))
        if name in ("__cudaPopCallConfiguration", "cudaLaunchKernel")]
assert main[:2] == ["__cudaPushCallConfiguration", stub_name], main
assert stub == ["__cudaPopCallConfiguration", "cudaLaunchKernel"], stub
PY
expect_rc "IR pins push, generated device stub, pop, then cudaLaunchKernel" $? 0

# A tiny host C program drives both rejected wrapper cases independently, so
# each run must produce exactly one diagnostic and a NULL registration handle.
# bad_fatbin_build LIBDIR OUT: the fixture, built with the sources of the
# runtime and of the container of the tree LIBDIR (the lib/ of a checkout or a
# mutant).  The program holds the runtime itself: the registration of a
# mapping must reach the copy of the container reader the runtime uses.
# Time: O(compile).  Space: O(1).
bad_fatbin_build() {
	_bf_srcs=
	for _f in $(sh "$CN/sources.sh" runtime "$SRC"); do
		_bf_srcs="$_bf_srcs $1/libcudart/${_f##*/}"
	done
	"$LLVM/bin/clang" -std=gnu11 -Wall -Wextra -Werror -I"$1/cuda-native/fatbin" \
	    -I"$1/libcudart" -I"$1/cuda-native/sdk/include" "$W/bad_fatbin.c" \
	    $_bf_srcs "$1"/cuda-native/fatbin/cnfatbin*.c "$1"/cuda-native/fatbin/cncubin.c "$1"/cuda-native/fatbin/cncubin_write.c \
	    -lthr -o "$2"
}
cat >"$W/bad_fatbin.c" <<'EOF'
/* Copyright (c) 2026 REVYTECH, Inc. */
/* SPDX-License-Identifier: BSD-2-Clause */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "cnfatbin.h"
struct wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};
extern void **__cudaRegisterFatBinary(void *);
extern int __cudaRegisterFunction(void **, const void *, const char *, const char *, int, void *, void *, void *, void *, void *);
extern void __cudaRegisterFatBinaryEnd(void **);
extern void __cudaUnregisterFatBinary(void **);
static void
put_le16(uint8_t *p, uint16_t value)
{
	int i;

	for (i = 0; i < 2; i++)
		p[i] = (uint8_t)((value >> (8 * i)) & 0xff);
}
static void
put_le32(uint8_t *p, uint32_t value)
{
	int i;

	for (i = 0; i < 4; i++)
		p[i] = (uint8_t)((value >> (8 * i)) & 0xff);
}
static void
put_le64(uint8_t *p, uint64_t value)
{
	int i;

	for (i = 0; i < 8; i++)
		p[i] = (uint8_t)((value >> (8 * i)) & 0xff);
}
/* One container with one PTX member, written by the writer the runtime uses. */
static uint8_t *
good_container(size_t *size)
{
	static const char ptx[] = ".target sm_120\n";
	struct cnfatbin_input input;
	uint8_t *buffer = NULL;

	memset(&input, 0, sizeof(input));
	input.kind = CNFATBIN_KIND_PTX;
	input.sm = 120;
	input.data = (const uint8_t *)ptx;
	input.size = sizeof(ptx) - 1;
	if (cnfatbin_write(&input, 1, &buffer, size) != CNFATBIN_OK)
		return NULL;
	return buffer;
}
/* The size of a page, or zero when the host will not say. */
static size_t
page_size(void)
{
	long value = sysconf(_SC_PAGESIZE);

	return value > 0 ? (size_t)value : 0;
}
/*
 * Two pages, the second one protected, so that a read past the first page
 * faults.  A container of "size" bytes goes at the end of the first page:
 * it ends exactly at the boundary between the pages.
 */
static char *
guarded_mapping(size_t page, size_t size, const void **data)
{
	char *mapping = mmap(NULL, page * 2, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	if (mapping == MAP_FAILED)
		return NULL;
	if (mprotect(mapping + page, page, PROT_NONE) != 0) {
		munmap(mapping, page * 2);
		return NULL;
	}
	*data = mapping + page - size;
	return mapping;
}
/*
 * Tell the reader where the mapping ends, so that it can bound the reads it
 * makes there.  A container in a mapping of a program's own is in no loaded
 * object, so without this the reader cannot know how far it may read.
 */
static int
register_mapping(void *base, size_t length)
{
#if defined(CNFATBIN_HAVE_MAPPING_HOOK)
	return cnfatbin_register_mapping(base, length);
#else
	(void)base;
	(void)length;
	return 0;
#endif
}
/* A complete container that ends at a protected page boundary. */
static const char *
guard_page_fatbin(void)
{
	size_t size = 0;
	uint8_t *container = good_container(&size);
	size_t page = page_size();
	const void *data;
	char *mapping;

	if (container == NULL || page == 0)
		return NULL;
	if (size > page)
		return NULL;
	mapping = guarded_mapping(page, size, &data);
	if (mapping == NULL)
		return NULL;
	memcpy((void *)data, container, size);
	free(container);
	if (register_mapping(mapping, page) != 0)
		return NULL;
	return data;
}
/*
 * A container header that lies about its length: it claims a megabyte over
 * a hundred bytes that end at a protected page.  A reader that trusts the
 * header reads the string table past the page; a reader that bounds its
 * reads refuses the container.
 */
static const char *
lying_header_fatbin(size_t page)
{
	uint8_t header[100];
	uint8_t *entry;
	const void *data;
	char *mapping;

	mapping = guarded_mapping(page, sizeof(header), &data);
	if (mapping == NULL)
		return NULL;
	memset(header, 0, sizeof(header));
	header[0] = 0x10;
	header[1] = 0xff;
	header[2] = 0x10;
	header[3] = 0xad;
	put_le32(header + 4, 2);		/* the version */
	put_le64(header + 8, 1024 * 1024);	/* the length it claims */
	put_le64(header + 16, 32);		/* the entries table */
	put_le64(header + 24, 1);		/* one entry */
	entry = header + 32;
	put_le16(entry, 5);			/* a PTX image */
	put_le16(entry + 2, 2);		/* a CUDA member */
	put_le64(entry + 8, 1024 * 1024 - 24);	/* the string table */
	put_le64(entry + 16, 1);		/* one string */
	put_le64(entry + 24, 0);		/* no image */
	put_le64(entry + 32, 0);
	memcpy((void *)data, header, sizeof(header));
	if (register_mapping(mapping, page) != 0)
		return NULL;
	return data;
}
/*
 * A header that ends at a protected page and claims sixteen megabytes with
 * one entry: the entry table is the first byte of the protected page.
 */
static const char *
page_header_fatbin(size_t page)
{
	uint8_t header[32];
	const void *data;
	char *mapping;

	mapping = guarded_mapping(page, sizeof(header), &data);
	if (mapping == NULL)
		return NULL;
	memset(header, 0, sizeof(header));
	header[0] = 0x10;
	header[1] = 0xff;
	header[2] = 0x10;
	header[3] = 0xad;
	put_le32(header + 4, 2);
	put_le64(header + 8, 16 * 1024 * 1024);
	put_le64(header + 16, 32);
	put_le64(header + 24, 1);
	memcpy((void *)data, header, sizeof(header));
	if (register_mapping(mapping, page) != 0)
		return NULL;
	return data;
}
/*
 * A container in a mapping of the program's own that the program never
 * registered: the pointer is in no loaded object, so the reader has no
 * bound for it and must refuse it rather than read it.
 */
static const char *
unregistered_fatbin(void)
{
	size_t size = 0;
	uint8_t *container = good_container(&size);
	size_t page = page_size();
	char *mapping;

	if (container == NULL || page == 0 || size > page) {
		free(container);
		return NULL;
	}
	mapping = mmap(NULL, page, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (mapping == MAP_FAILED) {
		free(container);
		return NULL;
	}
	memcpy(mapping, container, size);
	free(container);
	return mapping;
}
/*
 * Eight bytes before a protected page: not even a whole header fits there,
 * and the length in the header is not there to be read either.
 */
static const char *
short_mapping_fatbin(size_t page)
{
	uint8_t header[8];
	const void *data;
	char *mapping;

	mapping = guarded_mapping(page, sizeof(header), &data);
	if (mapping == NULL)
		return NULL;
	memset(header, 0, sizeof(header));
	header[0] = 0x10;
	header[1] = 0xff;
	header[2] = 0x10;
	header[3] = 0xad;
	memcpy((void *)data, header, sizeof(header));
	if (register_mapping(mapping, page) != 0)
		return NULL;
	return data;
}
int
main(int argc, char **argv)
{
	struct wrapper wrapper = { 0x466243b1, 1, NULL, NULL };
	uint8_t *container = NULL;
	size_t size = 0;
	void **handle;

	if (argc != 2)
		return 2;
	if (strcmp(argv[1], "null-data") == 0)
		wrapper.data = NULL;
	else if (strcmp(argv[1], "guard-page") == 0)
		wrapper.data = guard_page_fatbin();
	else if (strcmp(argv[1], "lying-header") == 0)
		wrapper.data = lying_header_fatbin(page_size());
	else if (strcmp(argv[1], "page-header") == 0)
		wrapper.data = page_header_fatbin(page_size());
	else if (strcmp(argv[1], "short-mapping") == 0)
		wrapper.data = short_mapping_fatbin(page_size());
	else if (strcmp(argv[1], "unregistered") == 0)
		wrapper.data = unregistered_fatbin();
	else if (strcmp(argv[1], "bad-magic") == 0 ||
	    strcmp(argv[1], "bad-data") == 0 ||
	    strcmp(argv[1], "bad-header") == 0 ||
	    strcmp(argv[1], "bad-member") == 0 ||
	    strcmp(argv[1], "too-many-members") == 0 ||
	    strcmp(argv[1], "oversized-header") == 0 ||
	    strcmp(argv[1], "short-size") == 0) {
		container = good_container(&size);
		if (container == NULL)
			return 2;
		if (strcmp(argv[1], "bad-magic") == 0)
			wrapper.magic = 0;
		else if (strcmp(argv[1], "bad-data") == 0)
			container[1] ^= 0xff;
		else if (strcmp(argv[1], "bad-header") == 0)
			put_le32(container + 4, 3);
		else if (strcmp(argv[1], "bad-member") == 0)
			container[32] = 1;
		else if (strcmp(argv[1], "too-many-members") == 0)
			put_le64(container + 24, 5000);
		else if (strcmp(argv[1], "oversized-header") == 0)
			put_le64(container + 8, UINT64_C(1) << 40);
		else
			put_le64(container + 8, 0);
		wrapper.data = container;
		if (register_mapping(container, size) != 0)
			return 2;
	} else
		return 2;
	if (wrapper.data == NULL && strcmp(argv[1], "null-data") != 0)
		return 2;
	handle = __cudaRegisterFatBinary(&wrapper);
	if (strcmp(argv[1], "guard-page") == 0) {
		if (handle == NULL)
			return 1;
		__cudaUnregisterFatBinary(handle);
		return 0;
	}
	if (handle == NULL && getenv("CUDA_NATIVE_STUB_TRACE") != NULL) {
		int refused = __cudaRegisterFunction(NULL, NULL, NULL, "orphan", 0,
		    NULL, NULL, NULL, NULL, NULL);
		__cudaRegisterFatBinaryEnd(NULL);
		__cudaUnregisterFatBinary(NULL);
		free(container);
		return refused != 0 ? 0 : 1;
	}
	free(container);
	return handle == NULL ? 0 : 1;
}
EOF
bad_fatbin_build "$SRC/lib" "$W/bad_fatbin" >"$W/bad-fatbin-build.out" 2>&1
expect_rc "the bad-fatbin refusal fixture builds with the sources of the runtime" $? 0
[ $? -eq 0 ] || sed -n 1,10p "$W/bad-fatbin-build.out"
# Time: O(number of bad wrapper cases).  Space: O(one diagnostic).
for case_name in bad-magic bad-data bad-header bad-member null-data too-many-members oversized-header short-size lying-header page-header short-mapping unregistered; do
	expected_reason=
	case $case_name in
	bad-magic) expected_reason='the fat binary wrapper is not one of ours' ;;
	null-data) expected_reason='the fat binary carries no data' ;;
	bad-data) expected_reason='the fat binary data is not a container of this SDK' ;;
	bad-header) expected_reason='unknown container version' ;;
	bad-member) expected_reason='a member has an image kind other than PTX, cubin or none' ;;
	too-many-members) expected_reason='too many entries in the container' ;;
	oversized-header) expected_reason='claims more bytes than its object holds' ;;
	short-size) expected_reason='input is shorter than the container header' ;;
	lying-header) expected_reason='claims more bytes than its object holds' ;;
	page-header) expected_reason='claims more bytes than its object holds' ;;
	short-mapping) expected_reason='the fat binary data is not a container of this SDK' ;;
	unregistered) expected_reason='not in a loaded object' ;;
	esac
	(ulimit -c 0; "$W/bad_fatbin" "$case_name") >"$W/$case_name.out" 2>"$W/$case_name.err"
	rc=$?
	[ $rc -eq 0 ] && [ ! -s "$W/$case_name.out" ] &&
	    [ "$(wc -l <"$W/$case_name.err")" -eq 1 ] &&
	    grep -q '^libcudart: ' "$W/$case_name.err" &&
	    grep -q '; the fat binary was not registered$' "$W/$case_name.err"
	check_rc=$?
	if [ -n "$expected_reason" ] && ! grep -Fq "$expected_reason" "$W/$case_name.err"; then
		check_rc=1
	fi
	expect_rc "__cudaRegisterFatBinary refuses $case_name with NULL and one stderr line" $check_rc 0
done

# A complete fatbin ends at a protected page boundary.  No scan may look for a
# terminator in the NUL-free payload or beyond the final payload byte.
(ulimit -c 0; "$W/bad_fatbin" guard-page) \
    >"$W/guard-page.out" 2>"$W/guard-page.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/guard-page.out" ] && [ ! -s "$W/guard-page.err" ]
expect_rc "a valid fatbin ending at a guard page registers without an overread" $? 0

# The bound is what keeps the runtime from reading past the bytes the pointer
# names.  A runtime that takes the length in the header for a bound reads the
# string table of the lying header out of the protected page and dies on the
# signal; the runtime with the bound refuses it and lives.  Without this the
# guard-page case above would pass on a runtime that reads out of bounds.
cp -R "$SRC/lib" "$W/lib-unbounded"
sed -i '' 's/bound = cnfatbin_bound(data);/bound = CNFATBIN_MAX_SIZE;/' \
    "$W/lib-unbounded/libcudart/cudart_container.c"
bad_fatbin_build "$W/lib-unbounded" "$W/bad_fatbin-unbounded" >"$W/unbounded-build.log" 2>&1
unbounded_build=$?
unbounded_rc=99
if [ $unbounded_build -eq 0 ]; then
	(ulimit -c 0; "$W/bad_fatbin-unbounded" lying-header) \
	    >"$W/unbounded.out" 2>"$W/unbounded.err"
	unbounded_rc=$?
fi
# The unbounded runtime reads past the mapping and dies on the signal; it
# never reaches the refusal.  A bound that is only advisory is not a bound.
[ $unbounded_build -eq 0 ] && [ $unbounded_rc -ge 128 ]
expect_rc "mutant: a runtime that trusts the header length reads out of bounds and dies" $? 0

# The runtime must find the bound in the loaded object that holds the
# pointer, not in the container's own header.  A runtime that reads the bound
# out of the header accepts the lying header; the real one refuses it.
grep -q 'bound = cnfatbin_bound(data);' "$SRC/lib/libcudart/cudart_container.c" &&
    ! grep -q 'bound = cnfatbin_bound(data);' \
        "$W/lib-unbounded/libcudart/cudart_container.c"
expect_rc "the runtime takes its bound from the object, not from the header" $? 0

# A reader that accepts a container it must refuse must be caught.  Change the
# reader's own limit check without changing its call site: the old default
# branch accepts it, while the reader refuses it.
cp -R "$SRC/lib" "$W/lib-extra-header-error"
awk '
/if \(entries_count > CNFATBIN_MAX_ENTRIES\)/ {
	print
	getline
	sub(/return .*;/, "return CNFATBIN_OK;")
	print
	next
}
{ print }
' "$W/lib-extra-header-error/cuda-native/fatbin/cnfatbin_reader.c" \
    >"$W/lib-extra-header-error/cnfatbin_reader.c.new" &&
    mv "$W/lib-extra-header-error/cnfatbin_reader.c.new" \
    "$W/lib-extra-header-error/cuda-native/fatbin/cnfatbin_reader.c"
bad_fatbin_build "$W/lib-extra-header-error" "$W/bad_fatbin-extra-error" \
    >"$W/extra-header-error-build.log" 2>&1
build_rc=$?
if [ $build_rc -eq 0 ]; then
	"$W/bad_fatbin-extra-error" too-many-members \
	    >"$W/extra-header-error.out" 2>"$W/extra-header-error.err"
	rc=$?
else
	rc=99
fi
# The mutant has no limit on the entries: the runtime still refuses the
# container (its later checks stand), but no longer for the limit, which the
# reason of the unmutated runtime names.
[ $build_rc -eq 0 ] && grep -q '^libcudart: ' "$W/extra-header-error.err" &&
    ! grep -Fq 'too many entries in the container' "$W/extra-header-error.err"
expect_rc "mutant: a reader that accepts too many entries is caught" $? 0
# The two limits have distinct reasons in the machine-readable refusal too.
# Time: O(two traces).  Space: O(one trace).
for case_name in too-many-members oversized-header; do
	case $case_name in
	too-many-members) expected_reason='too many entries in the container' ;;
	oversized-header) expected_reason='claims more bytes than its object holds' ;;
	esac
	CUDA_NATIVE_STUB_TRACE=1 "$W/bad_fatbin" "$case_name" \
	    >"$W/$case_name-trace.out" 2>"$W/$case_name-trace.err"
	rc=$?
	[ $rc -eq 0 ] && grep '^{' "$W/$case_name-trace.err" | grep -F '"reason":' | grep -Fq "$expected_reason"
	expect_rc "$case_name refusal trace names its specific limit" $? 0
done
CUDA_NATIVE_STUB_TRACE=1 "$W/bad_fatbin" bad-data >"$W/refused-trace.out" 2>"$W/refused-trace.err"
rc=$?
grep '^{' "$W/refused-trace.err" >"$W/refused-trace.jsonl"
[ $rc -eq 0 ] && grep -q '^libcudart: ' "$W/refused-trace.err" &&
    python3 -I - "$W/refused-trace.jsonl" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    records = [json.loads(line) for line in f if line.strip()]
assert len(records) == 4
assert records[0]["event"] == "register_fatbin"
assert records[0]["refused"] is True and records[0]["reason"]
assert "members" not in records[0]
assert records[1]["event"] == "register_function" and records[1]["handle"] is None
assert records[1]["name"] == "orphan"
assert records[2] == {"event": "register_fatbin_end", "handle": None}
assert records[3] == {"event": "unregister_fatbin", "handle": None}
PY
expect_rc "a refused fatbin and its later NULL-handle calls have distinct trace records" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$SCHEMAS/cuda-native-stub-trace-1.schema.json" "$W/refused-trace.jsonl" \
    >"$W/refused-trace.schema" 2>&1
expect_rc "refused and NULL-handle runtime records validate against the trace schema" $? 0

# Reordering the handle away from offset zero must break the build of the
# runtime.
cp -R "$SRC/lib" "$W/lib-handle-order"
sed -i '' '/^[[:space:]]*void \*handle;$/d' "$W/lib-handle-order/libcudart/cudart_register_internal.h"
sed -i '' '/^[[:space:]]*unsigned members;$/a\
	void *handle;
' "$W/lib-handle-order/libcudart/cudart_register_internal.h"
sh "$W/lib-handle-order/cuda-native/mklibs.sh" "$W/libs-handle-order" >"$W/handle-order.log" 2>&1
rc=$?
[ $rc -ne 0 ] && grep -q 'handle must be first' "$W/handle-order.log"
expect_rc "mutant: moving the fatbin handle away from offset zero fails the build" $? 0

# Registration storage must be observable or needed to release other storage;
# fields that are only assigned give callers and tests a false impression.
python3 -I - "$SRC/lib/libcudart/cudart_register_internal.h" "$SRC/lib/libcudart/cudart_register.c" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    header = f.read()
with open(sys.argv[2], encoding="utf-8") as f:
    source = f.read()
record = header.split("struct cudart_fatbin {", 1)[1].split("};", 1)[0]
import re
for dead in ("wrapper_version", "variables", "managed_variables", "surfaces",
             "textures", "ended", "last_error"):
    assert not re.search(r"\b" + dead + r"\s*(\[|;)", record), dead
    assert "->" + dead not in source, dead
PY
expect_rc "the runtime retains no write-only registration or last-error state" $? 0
! grep -Eq 'retained as the last error|per-fatbin counts|wrapper version|marks the record complete' \
    "$SRC/lib/libcudart/man/libcudart.3"
expect_rc "the runtime manual does not promise write-only state" $? 0

# Required mutants: a tool that silently produces no output must stop clang;
# a runtime that claims a successful launch must make launch_main fail.
M=$(mutant nooutput) || finish
printf '#!/bin/sh\nexit 0\n' >"$M/bin/ptxas"
chmod +x "$M/bin/ptxas"
PATH="$M/bin:$PATH" "$CXX" -x cuda --cuda-path="$M" --cuda-gpu-arch=sm_120 \
    -c "$K/vector_add.cu" -o "$W/m-nooutput.o" >"$W/m-nooutput.log" 2>&1
rc=$?
[ $rc -ne 0 ] && [ ! -e "$W/m-nooutput.o" ]
expect_rc "mutant: ptxas exiting 0 without output cannot produce a host object" $? 0

# A runtime whose launch reports a failure it did not have must make
# launch_main fail: the mutant answers every launch with a launch failure.
cp -R "$SRC/lib" "$W/lib-launch0"
python3 -I - "$W/lib-launch0/libcudart/cudart_launch.c" <<'PY'
import sys
path = sys.argv[1]
text = open(path, encoding="utf-8").read()
old = "\tcudart_trace_launch((int)status);\n\treturn (status);"
assert old in text
open(path, "w", encoding="utf-8").write(
    text.replace(old, "\tcudart_trace_launch((int)status);\n\treturn (cudaErrorLaunchFailure);", 1))
PY
launch0_run=99
if sh "$W/lib-launch0/cuda-native/mklibs.sh" "$W/libs-launch0" >"$W/launch0-mklibs.log" 2>&1; then
	if PATH="$SDK/bin:$PATH" "$CXX" -x cuda --cuda-path="$SDK" \
	    --cuda-gpu-arch=sm_120 --cuda-include-ptx=sm_120 "$K/launch_main.cu" \
	    -L"$W/libs-launch0" -Wl,-rpath,"$W/libs-launch0" -lcudart -fuse-ld=lld \
	    -o "$W/launch0" >"$W/launch0.log" 2>&1; then
		CUDA_NATIVE_BACKEND=fake "$W/launch0" >"$W/launch0.out" 2>&1
		launch0_run=$?
	fi
fi
[ $launch0_run -eq 1 ] && grep -qx 'launch=719' "$W/launch0.out"
expect_rc "mutant: a launch that reports failure is caught by the run test" $? 0

# All three new manual pages, including the runtime ABI caveats, stay clean.
# Time: O(number of new man pages).  Space: O(lint output).
for man in nvptxas.1 nvfatbin.1 nvfatbin.5 cuda-objdump.1; do
	mandoc -T lint -W warning "$CN/man/$man" >"$W/$man.mandoc" 2>&1
	rc=$?
	[ $rc -eq 0 ] && [ ! -s "$W/$man.mandoc" ]
	expect_rc "$man is mandoc -T lint -W warning clean" $? 0
done
! grep -Eqi 'cudart-stub|cudart_stub|link-only|non-executing' "$CN"/man/* \
    "$SRC/lib/libcudart/man/libcudart.3" "$SRC/README.md"
expect_rc "no manual or README names the retired libcudart-stub, a link-only runtime or a non-executing SDK" $? 0
[ ! -e "$CN/libcudart-stub" ] && [ ! -e "$CN/man/libcudart-stub.3" ] &&
    ! grep -q 'libcudart-stub' "$CN/mksdk.sh"
expect_rc "the libcudart-stub sources and manual are gone and mksdk.sh builds none" $? 0

finish
