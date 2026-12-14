#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_fixes_test.sh - the fixes the cuda-native SDK applies for a
# particular clang, and the probes that decide them (Track #2804), on a FRESH
# COPY of the STAGED content (checkout-index; stage new files before running
# it).  No GPU and no driver are needed.
#
# Steps:
# - fixture clangs: the real clang with a copy of its resource directory in
#   which one header is edited (the CUDA wrapper without <climits>, the wrapper
#   that includes texture_fetch_functions.h at CUDA 13), a clang that warns
#   about the CUDA version, and clangs that break one probe;
# - mksdk.sh --check-fixes answers each fix in both states (needed, not
#   needed) for each fixture, and refuses a clang whose probe cannot decide;
# - mksdk.sh builds three trees (the real clang, a clang that never warns, a
#   clang 21 stand-in that needs every fix) and checks what is installed,
#   version.json (schema cuda-native-version-3) and what nvcc passes to clang.
#
# Every check prints "ok", "FAIL" or "skip".  Exit status: the number of
# failures (at most 76), 77 when no clang with NVPTX is found, 99 when the
# setup failed.
# Run: sh tests/cuda_native_fixes_test.sh
# Env: CUDA_NATIVE_CLANG (a clang++; default: the SDK's own search), TMPDIR
# (scratch, default /tmp).

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=${CUDA_NATIVE_TEST_REPO:-$(CDPATH= cd -- "$HERE/.." && pwd)}
W=$(mktemp -d "${TMPDIR:-/tmp}/cuda-native-fixes-test.XXXXXXXX") || exit 99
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
rc=$?
[ $rc -eq 0 ] && [ -f "$SRC/lib/cuda-native/mksdk.sh" ]
expect_rc "fresh copy of the staged tree" $? 0
if [ ! -f "$SRC/lib/cuda-native/mksdk.sh" ]; then
	echo "The test runs on the staged tree: stage the files first." >&2
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	exit 99
fi
CN=$SRC/lib/cuda-native
[ -f "$CN/tools/cuda-native-fixes.sh" ] && [ -f "$CN/probe/limits.cu" ] &&
    [ -f "$CN/probe/texture.cu" ] && [ -f "$CN/probe/empty.cu" ]
expect_rc "the probe helper and the three probe sources are in the tree" $? 0

sh "$CN/mksdk.sh" --check-clang >"$W/clang.out" 2>"$W/clang.err"
rc=$?
if [ $rc -ne 0 ]; then
	echo "skip: no clang with the NVPTX target: $(sed 's/^mksdk: //' "$W/clang.err")"
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	exit 77
fi
CXX=$(sed -n 's/^clang: \(.*\) [0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*$/\1/p' "$W/clang.out")
CLANG_MAJOR=$(sed -n 's/^clang: .* \([0-9][0-9]*\)\.[0-9][0-9]*\.[0-9][0-9]*$/\1/p' "$W/clang.out")
RD=$("$CXX" -print-resource-dir)
[ -f "$RD/include/__clang_cuda_runtime_wrapper.h" ]
expect_rc "the clang ($CXX) has a CUDA wrapper header to edit" $? 0

# ---- fixture clangs --------------------------------------------------------
FX=$W/fx
mkdir -p "$FX"
# A tree is built by a clang's own name: wrap NAME ARGS BODY writes a script
# that runs BODY (a case on the command line) and then the real clang with
# ARGS in front.
wrap() {
	printf '#!/bin/sh\ncase " $* " in\n%s\n*) ;;\nesac\nexec "%s" %s "$@"\n' "$3" "$CXX" "$2" >"$FX/$1"
	chmod +x "$FX/$1"
}
# mkrd NAME: a copy of the resource directory's headers; edit_wrapper NAME
# SEDSCRIPT...: edit its CUDA wrapper.
mkrd() {
	mkdir "$FX/$1" && cp -R "$RD/include" "$FX/$1/include"
}
edit_wrapper() {
	_w=$FX/$1/include/__clang_cuda_runtime_wrapper.h
	shift
	for _e in "$@"; do
		sed -i '' "$_e" "$_w" || return 1
	done
}
# nolimits: the wrapper without <climits> (as in a clang 21); alltex: the
# wrapper includes texture_fetch_functions.h at every CUDA version.
NOLIMITS='/^#include <climits>$/d'
ALLTEX='s/^#if CUDA_VERSION < 13000$/#if 1/'
mkrd rd-nolimits && edit_wrapper rd-nolimits "$NOLIMITS"
rc=$?
mkrd rd-notex && edit_wrapper rd-notex "$ALLTEX"
rc2=$?
mkrd rd-both && edit_wrapper rd-both "$NOLIMITS" "$ALLTEX"
rc3=$?
[ $rc -eq 0 ] && [ $rc2 -eq 0 ] && [ $rc3 -eq 0 ] &&
    ! grep -q '^#include <climits>$' "$FX/rd-nolimits/include/__clang_cuda_runtime_wrapper.h" &&
    grep -q '^#if 1$' "$FX/rd-notex/include/__clang_cuda_runtime_wrapper.h"
expect_rc "the fixture resource directories are edited copies of the clang's own" $? 0

WARN_CASE='*" -x cuda "*) case " $* " in *" -Wno-unknown-cuda-version "*) ;; *) echo "clang++: warning: CUDA version is newer than the latest partially supported version 12.9 [-Wunknown-cuda-version]" >&2 ;; esac ;;'
wrap real ""  ""
wrap nolimits "-resource-dir=$FX/rd-nolimits" ""
wrap notex "-resource-dir=$FX/rd-notex" ""
wrap both "-resource-dir=$FX/rd-both" ""
wrap warn "" "$WARN_CASE"
wrap nowarn "-Wno-unknown-cuda-version" ""
# What a clang 21 is: both wrapper gaps and the version warning.
wrap fake21 "-resource-dir=$FX/rd-both" "$WARN_CASE"
# The negative fixtures.
wrap nocompile "" '*limits.cu*) echo "error: internal compiler error" >&2; exit 1 ;;'
wrap unexplained "" '*bare-limits_header*) echo "error: unrelated failure in a header" >&2; exit 1 ;;'
wrap noarch "" '*--cuda-gpu-arch=sm_1*) echo "error: unsupported CUDA gpu architecture" >&2; exit 1 ;;'

# check_fixes CLANG TAG: mksdk.sh --check-fixes with that clang; the lines in
# $W/TAG.out, the diagnostics in $W/TAG.err, the status in $?.
check_fixes() {
	CUDA_NATIVE_CLANG=$1 sh "$CN/mksdk.sh" --check-fixes >"$W/$2.out" 2>"$W/$2.err"
}
# fix_line TAG NAME: the line of one fix.
fix_line() {
	sed -n "s/^fix $2 needed=\\([a-z]*\\): .*/\\1/p" "$W/$1.out"
}

# What the real clang says about the version warning, asked directly.
mkdir -p "$W/own/bin" && cp -R "$CN/sdk/include" "$W/own/include" &&
    printf '#!/bin/sh\nexit 0\n' >"$W/own/bin/ptxas" && chmod 755 "$W/own/bin/ptxas"
: >"$W/empty.cu"
"$CXX" -x cuda --cuda-path="$W/own" --cuda-gpu-arch=sm_120 --cuda-device-only -nocudalib \
    -fsyntax-only "$W/empty.cu" >"$W/own.log" 2>&1
if grep -q -- '-Wunknown-cuda-version' "$W/own.log"; then WANT_WARN=yes; else WANT_WARN=no; fi

# ---- the probes, one fix at a time, both states -----------------------------
check_fixes "$FX/real" real
rc=$?
expect_rc "--check-fixes with the real clang exits 0" $rc 0
[ "$(sed -n 's/^fix \([a-z_]*\) .*/\1/p' "$W/real.out" | tr '\n' ' ')" = "limits_header texture_fetch_header unknown_cuda_version " ]
expect_rc "--check-fixes prints one line per fix, in the order of version.json" $? 0
sed -n 1p "$W/real.out" | grep -Eq "^clang: $FX/real [0-9]+\.[0-9]+\.[0-9]+\$"
expect_rc "--check-fixes names the clang it probed on its first line" $? 0
check_fixes "$FX/nolimits" nolimits-head
sed -n 1p "$W/nolimits-head.out" | grep -Fq "clang: $FX/nolimits "
expect_rc "the clang line names that fixture's clang, not another" $? 0
if [ "$CLANG_MAJOR" -ge 22 ]; then
	[ "$(fix_line real limits_header)" = no ]
	expect_rc "the real clang needs no limits_header fix (its wrapper includes <climits>)" $? 0
	[ "$(fix_line real texture_fetch_header)" = no ]
	expect_rc "the real clang needs no texture_fetch_header fix (its wrapper skips the file at CUDA 13)" $? 0
else
	skip_check "the real clang is clang $CLANG_MAJOR: its wrapper fixes are not known to be unneeded"
fi
[ "$(fix_line real unknown_cuda_version)" = "$WANT_WARN" ]
expect_rc "the real clang's unknown_cuda_version answer is what clang itself says ($WANT_WARN)" $? 0

check_fixes "$FX/nolimits" nolimits
expect_rc "--check-fixes with a wrapper lacking <climits> exits 0" $? 0
[ "$(fix_line nolimits limits_header)" = yes ] && [ "$(fix_line nolimits texture_fetch_header)" = no ]
expect_rc "a wrapper without <climits>: limits_header needed, texture_fetch_header not" $? 0
grep -q '^fix limits_header needed=yes: the probe fails without the fix: use of undeclared identifier INT_MAX$' "$W/nolimits.out"
expect_rc "the evidence of limits_header is the clang's own error" $? 0

check_fixes "$FX/notex" notex
expect_rc "--check-fixes with a wrapper that includes texture_fetch_functions.h exits 0" $? 0
[ "$(fix_line notex texture_fetch_header)" = yes ] && [ "$(fix_line notex limits_header)" = no ]
expect_rc "a wrapper including texture_fetch_functions.h: texture_fetch_header needed, limits_header not" $? 0
grep -q "^fix texture_fetch_header needed=yes: the probe fails without the fix: texture_fetch_functions.h file not found\$" "$W/notex.out"
expect_rc "the evidence of texture_fetch_header is the clang's own error" $? 0

check_fixes "$FX/both" both
[ "$(fix_line both limits_header)" = yes ] && [ "$(fix_line both texture_fetch_header)" = yes ]
expect_rc "a wrapper with both gaps needs both header fixes" $? 0

check_fixes "$FX/warn" warn
[ "$(fix_line warn unknown_cuda_version)" = yes ] &&
    grep -q '^fix unknown_cuda_version needed=yes: clang warns: CUDA version is newer than the latest partially supported version 12.9$' "$W/warn.out"
expect_rc "a clang that warns about the CUDA version: unknown_cuda_version needed, with the warning as evidence" $? 0
check_fixes "$FX/nowarn" nowarn
[ "$(fix_line nowarn unknown_cuda_version)" = no ] &&
    grep -q '^fix unknown_cuda_version needed=no: clang does not warn about the CUDA version$' "$W/nowarn.out"
expect_rc "a clang that never warns: unknown_cuda_version not needed" $? 0

# Nothing is created by --check-fixes.
mkdir "$W/cwd"
(cd "$W/cwd" && CUDA_NATIVE_CLANG=$FX/real sh "$CN/mksdk.sh" --check-fixes) >/dev/null 2>&1
[ -z "$(ls -A "$W/cwd")" ] && [ -z "$(find "${TMPDIR:-/tmp}" -maxdepth 1 -name 'cuda-native-fixes.*' 2>/dev/null)" ]
expect_rc "--check-fixes leaves no file behind" $? 0
sh "$CN/mksdk.sh" --check-fixes extra >/dev/null 2>&1
expect_rc "--check-fixes refuses an extra argument" $? 2

mandoc -T ascii "$CN/man/cuda-native-toolchain.7" | col -b | tr '\n' ' ' | sed 's/  */ /g' >"$W/man.txt"
grep -Fq 'when every probe decided, one line per fix' "$W/man.txt" &&
    grep -Fq 'The warning fix is needed when the clang warns, although the file compiles.' "$W/man.txt" &&
    grep -Fq 'the tree belongs to the clang that built it' "$W/man.txt"
expect_rc "the man page says when --check-fixes prints fix lines, how the warning fix is decided and that a tree belongs to its clang" $? 0
# ---- the scratch tree: setup failures and signals ---------------------------
: >"$W/tmpfile"
TMPDIR=$W/tmpfile CUDA_NATIVE_CLANG=$FX/real sh "$CN/mksdk.sh" --check-fixes >"$W/tmpfile.out" 2>"$W/tmpfile.err"
rc=$?
[ $rc -eq 1 ] && ! grep -q '^fix ' "$W/tmpfile.out" &&
    grep -q 'cannot create the probe workspace' "$W/tmpfile.err" &&
    grep -q 'set TMPDIR to a writable directory' "$W/tmpfile.err" &&
    grep -q 'run the same command again' "$W/tmpfile.err"
expect_rc "--check-fixes with a TMPDIR it cannot use exits 1 and names the remedy" $? 0
# A clang that signals the shell that runs the probes (as an interrupt would):
# the scratch tree must go.
mkdir "$W/sigtmp"
wrap killer "" '*limits.cu*) kill -TERM $PPID; exit 1 ;;'
TMPDIR=$W/sigtmp CUDA_NATIVE_CLANG=$FX/killer sh "$CN/mksdk.sh" --check-fixes >"$W/killer.out" 2>"$W/killer.err"
rc=$?
[ $rc -eq 143 ] && [ -z "$(ls -A "$W/sigtmp")" ]
expect_rc "--check-fixes ends with status 143 on SIGTERM and leaves no scratch tree" $? 0

# The probes leave the traps of the shell that calls them alone.
sh -c '. "$1/tools/cuda-native-clang.sh"; . "$1/tools/cuda-native-fixes.sh"; trap "echo kept" INT
    cn_fixes_check "$2" "$1" "sm_120" >/dev/null 2>&1; trap' sh "$CN" "$FX/real" >"$W/caller-trap.out" 2>&1
grep -q "echo kept" "$W/caller-trap.out"
expect_rc "cn_fixes_check leaves the INT trap of its caller in place" $? 0

# ---- the error paths: a probe that cannot decide is refused -----------------
check_fixes "$FX/nocompile" nocompile
rc=$?
[ $rc -eq 1 ] && ! grep -q '^fix ' "$W/nocompile.out" &&
    grep -q 'cannot compile the probe for limits_header' "$W/nocompile.err" &&
    grep -q 'internal compiler error' "$W/nocompile.err" &&
    grep -Fq 'repair that problem or set CUDA_NATIVE_CLANG to a clang++ with the NVPTX target that accepts one of sm_120 sm_120a sm_121 sm_121a, then run the same command again' "$W/nocompile.err"
expect_rc "a clang that cannot compile the probe is refused with a message, not taken as 'not needed'" $? 0
check_fixes "$FX/unexplained" unexplained
rc=$?
[ $rc -eq 1 ] && ! grep -q '^fix ' "$W/unexplained.out" &&
    grep -q 'fails the probe for limits_header without the fix, with an error the fix does not answer' "$W/unexplained.err" &&
    grep -Fq 'repair that problem or set CUDA_NATIVE_CLANG to a clang++ with the NVPTX target that accepts one of sm_120 sm_120a sm_121 sm_121a, then run the same command again' "$W/unexplained.err"
expect_rc "a failure the fix does not explain is refused, not taken as 'needed'" $? 0
check_fixes "$FX/noarch" noarch
rc=$?
[ $rc -eq 1 ] && ! grep -q '^fix ' "$W/noarch.out" && grep -q 'accepts none of the architectures' "$W/noarch.err" &&
    grep -Fq 'repair that problem or set CUDA_NATIVE_CLANG to a clang++ with the NVPTX target that accepts one of sm_120 sm_120a sm_121 sm_121a, then run the same command again' "$W/noarch.err"
expect_rc "a clang that accepts no architecture cannot be probed and is refused" $? 0
# ---- the trees ---------------------------------------------------------------
sh "$CN/mklibs.sh" "$W/libs" >"$W/mklibs.log" 2>&1
rc=$?
expect_rc "mklibs.sh builds the libraries the trees carry" $rc 0
[ $rc -eq 0 ] || { sed -n 1,10p "$W/mklibs.log"; finish; }
CUDA_NATIVE_LIBDIR=$W/libs
export CUDA_NATIVE_LIBDIR
CUDA_NATIVE_CLANG=$FX/nocompile sh "$CN/mksdk.sh" "$W/sdk-nocompile" >/dev/null 2>"$W/nocompile-build.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/sdk-nocompile" ] && grep -q 'cannot compile the probe for limits_header' "$W/nocompile-build.err"
expect_rc "mksdk.sh builds no tree with a clang whose probe cannot decide" $? 0

# build TAG CLANG: a tree at $W/TAG with that clang.
build() {
	CUDA_NATIVE_CLANG=$2 sh "$CN/mksdk.sh" "$W/$1" >"$W/$1.log" 2>&1
}
# fixes_ok TAG LIMITS TEXTURE WARNING: version.json of the tree lists the
# three fixes with these answers (true or false), each with a non-empty
# evidence line, and validates against schema 3.
fixes_ok() {
	python3 -I - "$W/$1/version.json" "$2" "$3" "$4" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
want = [("limits_header", sys.argv[2]), ("texture_fetch_header", sys.argv[3]),
        ("unknown_cuda_version", sys.argv[4])]
fixes = doc["compiler"]["fixes"]
assert [(x["name"], x["needed"]) for x in fixes] == [(n, w == "true") for n, w in want], fixes
assert all(isinstance(x["evidence"], str) and x["evidence"] for x in fixes), fixes
PY
}
schema3() {
	python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
	    "$CN/schema/cuda-native-version-3.schema.json" "$W/$1/version.json" >"$W/$1.schema" 2>&1
}
# nvcc_flags TAG CLANG: the clang command nvcc prints with -v.
nvcc_flags() {
	printf '__global__ void k(int *p) { p[0] = 1; }\n' >"$W/k.cu"
	(cd "$W" && CUDA_NATIVE_CLANG=$2 "$W/$1/bin/nvcc" -v -ptx -arch=sm_120 -o "$W/$1.ptx" "$W/k.cu") >"$W/$1.nvcc" 2>&1
}

# The tree of a clang that needs nothing but (maybe) the warning flag.
build tree-real "$FX/nowarn"
rc=$?
expect_rc "mksdk.sh builds the tree with a clang that needs no fix" $rc 0
[ $rc -eq 0 ] || { sed -n 1,10p "$W/tree-real.log"; finish; }
if [ "$CLANG_MAJOR" -ge 22 ]; then
	fixes_ok tree-real false false false
	expect_rc "version.json: every fix probed as not needed, each with evidence" $? 0
	[ ! -e "$W/tree-real/include/texture_fetch_functions.h" ]
	expect_rc "a clang that skips texture_fetch_functions.h gets a tree without it" $? 0
	grep -qx '#define CUDA_NATIVE_FIX_LIMITS_HEADER 0' "$W/tree-real/include/cuda_native_config.h"
	expect_rc "the generated config header compiles the <limits.h> include out" $? 0
else
	skip_check "the tree of a clang that needs no fix (the clang is clang $CLANG_MAJOR)"
fi
schema3 tree-real
expect_rc "version.json validates against cuda-native-version-3" $? 0
[ -f "$CN/schema/cuda-native-version-2.schema.json" ] &&
    [ -f "$W/tree-real/share/cuda-native/schema/cuda-native-version-3.schema.json" ] &&
    [ -f "$W/tree-real/share/cuda-native/schema/cuda-native-version-2.schema.json" ]
expect_rc "schema 2 is kept; the tree carries schemas 2 and 3" $? 0
nvcc_flags tree-real "$FX/nowarn"
rc=$?
[ $rc -eq 0 ] && ! grep -q -- '-Wno-unknown-cuda-version' "$W/tree-real.nvcc"
expect_rc "nvcc passes no -Wno-unknown-cuda-version when version.json says the clang does not warn" $? 0
[ -s "$W/tree-real.ptx" ]
expect_rc "that nvcc compiles a kernel to PTX" $? 0
"$FX/nowarn" -x cuda --cuda-path="$W/tree-real" --cuda-gpu-arch=sm_120 --cuda-device-only -S -o "$W/probe-limits.ptx" "$CN/probe/limits.cu" >"$W/probe-limits.log" 2>&1
expect_rc "device code that needs INT_MAX compiles against the tree without the limits fix" $? 0

# The tree of a clang 21 stand-in: every fix is needed and installed.
build tree-21 "$FX/fake21"
rc=$?
expect_rc "mksdk.sh builds the tree with the clang 21 stand-in" $rc 0
[ $rc -eq 0 ] || { sed -n 1,10p "$W/tree-21.log"; finish; }
fixes_ok tree-21 true true true
expect_rc "version.json: every fix probed as needed, each with evidence" $? 0
schema3 tree-21
expect_rc "that version.json validates against cuda-native-version-3" $? 0
[ -f "$W/tree-21/include/texture_fetch_functions.h" ] &&
    grep -qx '#define CUDA_NATIVE_FIX_LIMITS_HEADER 1' "$W/tree-21/include/cuda_native_config.h"
expect_rc "the needed fixes are installed: texture_fetch_functions.h and the <limits.h> include" $? 0
for _p in limits texture; do
	"$FX/fake21" -x cuda --cuda-path="$W/tree-21" --cuda-gpu-arch=sm_120 --cuda-device-only -nocudalib \
	    -Wno-unknown-cuda-version -S -o "$W/p-$_p.ptx" "$CN/probe/$_p.cu" >"$W/p-$_p.log" 2>&1
	expect_rc "the stand-in clang 21 compiles the $_p probe against its tree" $? 0
done
nvcc_flags tree-21 "$FX/fake21"
rc=$?
[ $rc -eq 0 ] && grep -q -- '-Wno-unknown-cuda-version' "$W/tree-21.nvcc"
expect_rc "nvcc passes -Wno-unknown-cuda-version when version.json says the clang warns" $? 0

# The real clang, whatever it is: its own tree validates and nvcc agrees with it.
build tree-own "$FX/real"
rc=$?
expect_rc "mksdk.sh builds the tree with the real clang itself" $rc 0
[ $rc -eq 0 ] || { sed -n 1,10p "$W/tree-own.log"; finish; }
schema3 tree-own
expect_rc "the real clang's version.json validates against cuda-native-version-3" $? 0
nvcc_flags tree-own "$FX/real"
rc=$?
if [ "$WANT_WARN" = yes ]; then
	[ $rc -eq 0 ] && grep -q -- '-Wno-unknown-cuda-version' "$W/tree-own.nvcc"
else
	[ $rc -eq 0 ] && ! grep -q -- '-Wno-unknown-cuda-version' "$W/tree-own.nvcc"
fi
expect_rc "nvcc passes the warning flag exactly when the real clang warns ($WANT_WARN)" $? 0
# The record is the answer a compile of the finished tree gives too (the probe
# ran before version.json was written).
"$FX/real" -x cuda --cuda-path="$W/tree-own" --cuda-gpu-arch=sm_120 --cuda-device-only -nocudalib \
    -fsyntax-only "$W/empty.cu" >"$W/tree-own.warn" 2>&1
if grep -q -- '-Wunknown-cuda-version' "$W/tree-own.warn"; then DONE_WARN=yes; else DONE_WARN=no; fi
[ "$DONE_WARN" = "$WANT_WARN" ]
expect_rc "the finished tree warns about the CUDA version exactly as the probe recorded ($WANT_WARN)" $? 0
python3 -I - "$W/tree-own/version.json" "$WANT_WARN" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    fixes = {x["name"]: x["needed"] for x in json.load(f)["compiler"]["fixes"]}
assert fixes["unknown_cuda_version"] == (sys.argv[2] == "yes"), fixes
PY
expect_rc "version.json records what the real clang says about the CUDA version" $? 0

# A tree with no record of the fixes (built before the probes) keeps the flag.
mkdir "$W/old-tree" && cp -R "$W/tree-real/." "$W/old-tree/" &&
    printf '{"cuda":{"name":"cuda-native"}}\n' >"$W/old-tree/version.json"
nvcc_flags old-tree "$FX/nowarn"
[ -f "$W/old-tree.nvcc" ] && grep -q -- '-Wno-unknown-cuda-version' "$W/old-tree.nvcc"
expect_rc "nvcc keeps -Wno-unknown-cuda-version for a tree whose version.json has no record of the fixes" $? 0

# nvcc reads the fixes list as JSON: white space, the order of the members and
# text in another member do not change the answer, and what it cannot read
# keeps the flag.
# json_variant TAG PYTHON-STATEMENTS: a copy of the nowarn tree whose
# version.json is rewritten by the statements (doc is the parsed file).
json_variant() {
	rm -rf "$W/$1" && mkdir "$W/$1" && cp -R "$W/tree-real/." "$W/$1/" || return 1
	python3 -I - "$W/$1/version.json" "$2" <<'PY'
import json, sys
path, code = sys.argv[1], sys.argv[2]
with open(path, encoding="utf-8") as f:
    doc = json.load(f)
fixes = doc["compiler"]["fixes"]
exec(code)
with open(path, "w", encoding="utf-8") as f:
    f.write(text if "text" in dir() else json.dumps(doc, indent=2))
PY
}
# flag_in TAG: whether nvcc of the tree passes the warning flag.
flag_in() {
	nvcc_flags "$1" "$FX/nowarn"
	grep -q -- '-Wno-unknown-cuda-version' "$W/$1.nvcc"
}
json_variant json-pretty 'pass'
flag_in json-pretty
[ $? -eq 1 ] && [ -f "$W/json-pretty.ptx" ]
expect_rc "nvcc: a pretty-printed version.json that says the warning fix is not needed omits the flag" $? 0
json_variant json-reorder 'for x in fixes: x["evidence"], x["needed"], x["name"] = x.pop("evidence"), x.pop("needed"), x.pop("name")
text = json.dumps(doc)'
flag_in json-reorder
[ $? -eq 1 ]
expect_rc "nvcc: the members of a fix in another order give the same answer" $? 0
json_variant json-evidence 'fixes[2]["needed"] = True
fixes[0]["evidence"] = "\"name\":\"unknown_cuda_version\",\"needed\":false"
text = json.dumps(doc, separators=(",", ":"))'
flag_in json-evidence
expect_rc "nvcc: text in the evidence of another fix does not change the answer for the warning fix" $? 0
json_variant json-big 'fixes[0]["evidence"] = "x" * 70000
text = json.dumps(doc, separators=(",", ":"))'
flag_in json-big
expect_rc "nvcc: a version.json larger than it reads keeps the flag" $? 0
json_variant json-noevidence 'del fixes[2]["evidence"]
fixes[2]["needed"] = False
text = json.dumps(doc, separators=(",", ":"))'
flag_in json-noevidence
expect_rc "nvcc: a fix object without evidence keeps the flag" $? 0
json_variant json-dup 'fixes.append(dict(fixes[2]))
fixes[2]["needed"] = False
text = json.dumps(doc, separators=(",", ":"))'
flag_in json-dup
expect_rc "nvcc: a fix named twice keeps the flag" $? 0
json_variant json-truncated 'fixes[2]["needed"] = False
text = json.dumps(doc, separators=(",", ":"))
text = text[:text.rindex("]")]'
flag_in json-truncated
expect_rc "nvcc: a list cut before its closing bracket keeps the flag" $? 0
json_variant json-nocomma 'fixes[2]["needed"] = False
text = json.dumps(doc, separators=(",", ":")).replace("},{", "}{")'
flag_in json-nocomma
expect_rc "nvcc: objects with no comma between them keep the flag" $? 0
json_variant json-escape 'text = json.dumps(doc, separators=(",", ":")).replace("unknown_cuda_version", "unknown_cuda_\\u0076ersion")'
flag_in json-escape
[ $? -eq 1 ]
expect_rc "nvcc: a name written with a JSON escape is the same name" $? 0
json_variant json-trailing 'text = json.dumps(doc, separators=(",", ":")) + " " * 70000'
flag_in json-trailing
expect_rc "nvcc: a version.json larger than it reads keeps the flag wherever the list is" $? 0
json_variant json-badescape 'fixes[2]["needed"] = False
text = json.dumps(doc, separators=(",", ":")).replace(fixes[2]["evidence"], "x\\q")'
flag_in json-badescape
expect_rc "nvcc: an escape JSON does not define (\q) keeps the flag" $? 0
json_variant json-badhex 'fixes[2]["needed"] = False
text = json.dumps(doc, separators=(",", ":")).replace(fixes[2]["evidence"], "\\uZZZZ")'
flag_in json-badhex
expect_rc "nvcc: a \u escape without four hex digits keeps the flag" $? 0
json_variant json-signhex 'text = json.dumps(doc, separators=(",", ":")).replace("unknown_cuda_version", "unknown_cuda_\\u+076ersion")'
flag_in json-signhex
expect_rc "nvcc: a \u escape with a sign instead of hex digits is not the name it spells" $? 0
json_variant json-manyescapes 'fixes[0]["evidence"] = "\\u0041" * 8000
text = json.dumps(doc, separators=(",", ":")).replace("\\\\u0041", "\\u0041")'
flag_in json-manyescapes
[ $? -eq 1 ]
expect_rc "nvcc: thousands of valid escapes are read and the record still says the flag is not needed" $? 0
json_variant json-control 'fixes[2]["needed"] = False
text = json.dumps(doc, separators=(",", ":")).replace(fixes[2]["evidence"], "x" + chr(1) + "y")'
flag_in json-control
expect_rc "nvcc: a raw control character in a string keeps the flag" $? 0
json_variant json-broken 'text = "{\"compiler\":{\"fixes\":[{\"name\":\"unknown_cuda_version\",\"needed\":false,}"'
flag_in json-broken
expect_rc "nvcc: a malformed fixes list keeps the flag" $? 0

# The schema allows one object per fix and no other list.
schema_rejects() {
	python3 -I - "$W/tree-real/version.json" "$W/schema-bad.json" "$2" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
fixes = doc["compiler"]["fixes"]
exec(sys.argv[3])
with open(sys.argv[2], "w", encoding="utf-8") as f:
    json.dump(doc, f)
PY
	python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
	    "$CN/schema/cuda-native-version-3.schema.json" "$W/schema-bad.json" >"$W/schema-bad.out" 2>&1
	[ $? -eq 1 ]
}
schema_rejects dup 'fixes[2]["name"] = "limits_header"'
expect_rc "schema 3 refuses a fixes list that names one fix twice and lacks another" $? 0
schema_rejects missing 'del fixes[2]'
expect_rc "schema 3 refuses a fixes list with a fix missing" $? 0
schema_rejects extra 'fixes.append(dict(fixes[0]))'
expect_rc "schema 3 refuses a fixes list with an extra object" $? 0
schema_rejects unknown 'fixes[1]["name"] = "other"'
expect_rc "schema 3 refuses a fix it does not name" $? 0
schema_rejects order 'fixes[0], fixes[1] = fixes[1], fixes[0]'
expect_rc "schema 3 refuses the fixes in another order" $? 0
schema_rejects noevidence 'del fixes[0]["evidence"]'
expect_rc "schema 3 refuses a fix without evidence" $? 0

finish
