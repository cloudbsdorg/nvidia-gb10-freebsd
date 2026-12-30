#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# build_guard_test.sh - device/build-guard.sh refuses a run built from a tree that is not committed, and records the full commit and a
# hash of each program.  A scratch repository (hermetic: it reads none of the user's git configuration) holds the device directory and
# tests/libcublas with one source each; the guard is run on it:
#   clean            passes and records the full commit (40 hex digits) and the SHA-256 of each device program, the manifest and the
#                    libraries of the payload, the first line "commit";
#   modified         a tracked source with a change that is not committed: refused (status 1), the file named, nothing written;
#   untracked        a new file under device/ that is not tracked: refused, named, nothing written;
#   untracked-lib    the same under tests/libcublas;
#   outside          an untracked file outside the two directories does not matter: passes;
#   no repository    a directory with no repository: status 2, nothing written;
#   no program       a payload with no device program: refused, nothing written;
#   hashes           the recorded hash is the one of the file, and changes when the program changes.
# usage: sh build_guard_test.sh   (TMPDIR names a scratch directory)
# Exit 0: every check held; 1: one failed; 2: cannot run.
set -u

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
guard=${BUILD_GUARD:-$here/device/build-guard.sh}
: "${TMPDIR:?set TMPDIR to the scratch directory}"
work=$(mktemp -d "$TMPDIR/build-guard.XXXXXXXX") || exit 2
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
passed=0
failed=0
ok() { passed=$((passed + 1)); printf 'ok   %s\n' "$1"; }
bad() { failed=$((failed + 1)); printf 'FAIL %s\n' "$1"; }

[ -f "$guard" ] || { echo "FAIL there is no $guard"; exit 1; }

# no configuration of the user: no hooks, no templates
GIT_CONFIG_GLOBAL=/dev/null
GIT_CONFIG_SYSTEM=/dev/null
GIT_CONFIG_NOSYSTEM=1
export GIT_CONFIG_GLOBAL GIT_CONFIG_SYSTEM GIT_CONFIG_NOSYSTEM
vcs() { git -C "$repo" -c user.name=t -c user.email=t@example.org "$@"; }

repo=$work/repo
mkdir -p "$repo/tests/native-tools-testboot/device" "$repo/tests/libcublas" "$repo/lib/libcublas/device" "$repo/lib/cuda-native/sdk/include" "$work/payload"
vcs init -q --template= . > /dev/null 2>&1 || { echo "FAIL cannot make the scratch repository"; exit 2; }
echo one > "$repo/tests/native-tools-testboot/device/device_math.c"
echo two > "$repo/tests/libcublas/gemm_test.c"
echo lib > "$repo/lib/libcublas/device/cublas_x.cu"
echo header > "$repo/lib/cuda-native/sdk/include/cuda.h"
echo other > "$repo/README"
vcs add -A > /dev/null && vcs commit -q -m first || { echo "FAIL cannot make the first commit of the scratch repository"; exit 2; }
full=$(vcs rev-parse HEAD)
printf 'row device_math\n' > "$work/payload/device-cuda-rows.txt"
printf '\177ELF one\n' > "$work/payload/device_math"
printf 'library\n' > "$work/payload/libcuda.so.1"
out=$work/device-build.tsv

# clean
if sh "$guard" check "$repo" > /dev/null 2>&1; then ok "a clean tree passes the check"; else bad "a clean tree is refused"; fi
rm -f "$out"
if sh "$guard" record "$repo" "$work/payload" "$out" > /dev/null 2>&1 && [ "$(sed -n 1p "$out")" = "commit	$full" ]; then
	ok "the record starts with the full commit (40 digits)"
else
	bad "the record does not start with the full commit"
fi
want=$(sha256 -q "$work/payload/device_math" 2> /dev/null || sha256sum "$work/payload/device_math" | cut -d' ' -f1)
if grep -q "^$want	device_math\$" "$out" && grep -q '	device-cuda-rows.txt$' "$out" && grep -q '	libcuda.so.1$' "$out"; then
	ok "the record has the hash of each program, of the manifest and of the library"
else
	bad "the record lacks a hash: $(cat "$out")"
fi
printf '\177ELF two\n' > "$work/payload/device_math"
sh "$guard" record "$repo" "$work/payload" "$out" > /dev/null 2>&1
want2=$(sha256 -q "$work/payload/device_math" 2> /dev/null || sha256sum "$work/payload/device_math" | cut -d' ' -f1)
if [ "$want" != "$want2" ] && grep -q "^$want2	device_math\$" "$out" && ! grep -q "^$want	" "$out"; then
	ok "the hash follows the program when it changes"
else
	bad "the hash does not follow the program"
fi

# a change that is not committed
rm -f "$out"
echo changed >> "$repo/tests/native-tools-testboot/device/device_math.c"
sh "$guard" record "$repo" "$work/payload" "$out" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && [ ! -e "$out" ] && grep -q 'device_math.c' "$work/msg"; then
	ok "a source with a change that is not committed is refused, named, and nothing is written"
else
	bad "a modified source: status $rc, record $( [ -e "$out" ] && echo written || echo absent ): $(head -1 "$work/msg")"
fi
vcs checkout -q -- tests/native-tools-testboot/device/device_math.c

# an untracked file under device/ and under tests/libcublas
echo new > "$repo/tests/native-tools-testboot/device/extra_exercise.c"
sh "$guard" check "$repo" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && grep -q 'extra_exercise.c' "$work/msg"; then ok "a file under device/ that is not tracked is refused and named"; else bad "an untracked file under device/: status $rc"; fi
rm -f "$repo/tests/native-tools-testboot/device/extra_exercise.c"
echo new > "$repo/tests/libcublas/extra_test.c"
sh "$guard" check "$repo" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && grep -q 'extra_test.c' "$work/msg"; then ok "a file under tests/libcublas that is not tracked is refused and named"; else bad "an untracked file under tests/libcublas: status $rc"; fi
rm -f "$repo/tests/libcublas/extra_test.c"

# outside the two directories
echo scratch > "$repo/NOTES"
if sh "$guard" check "$repo" > /dev/null 2>&1; then ok "an untracked file outside the device sources does not matter"; else bad "an untracked file outside the device sources is refused"; fi
rm -f "$repo/NOTES"

# a watched path that holds a space (BUILD_GUARD_PATHS: one path to a line): a file in it that is not tracked is refused and named
mkdir -p "$repo/tests/dir with space"
echo kept > "$repo/tests/dir with space/kept.c"
vcs add -A > /dev/null && vcs commit -q -m space
spaced=$(printf 'tests/dir with space\ntests/libcublas')
if BUILD_GUARD_PATHS=$spaced sh "$guard" check "$repo" > /dev/null 2>&1; then ok "a watched path with a space passes when committed"; else bad "a committed watched path with a space is refused"; fi
echo new > "$repo/tests/dir with space/extra.c"
BUILD_GUARD_PATHS=$spaced sh "$guard" check "$repo" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && grep -q 'extra.c' "$work/msg"; then ok "a file that is not tracked under a watched path with a space is refused and named"; else bad "a watched path with a space: status $rc, $(head -1 "$work/msg")"; fi
rm -f "$repo/tests/dir with space/extra.c"
echo change >> "$repo/tests/libcublas/gemm_test.c"
BUILD_GUARD_PATHS=$spaced sh "$guard" check "$repo" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && grep -q 'gemm_test.c' "$work/msg"; then ok "with two watched paths a change in the second is still refused"; else bad "the second watched path: status $rc"; fi
vcs checkout -q -- tests/libcublas/gemm_test.c

# the headers of the SDK and the sources of the library that the programs include are watched too: a change in them is a change in the programs
for watched in lib/cuda-native/sdk/include/cuda.h lib/libcublas/device/cublas_x.cu; do
	echo changed >> "$repo/$watched"
	sh "$guard" check "$repo" > "$work/msg" 2>&1
	rc=$?
	if [ "$rc" -eq 1 ] && grep -q "${watched##*/}" "$work/msg"; then ok "a change in $watched is refused and named"; else bad "a change in $watched: status $rc"; fi
	vcs checkout -q -- "$watched"
done
echo new > "$repo/lib/cuda-native/sdk/include/extra.h"
sh "$guard" check "$repo" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && grep -q 'extra.h' "$work/msg"; then ok "a header that is not tracked under sdk/include is refused and named"; else bad "an untracked header: status $rc"; fi
rm -f "$repo/lib/cuda-native/sdk/include/extra.h"

# export: the committed files of the watched paths, and the full commit; a dirty tree exports nothing
full=$(vcs rev-parse HEAD)
rm -rf "$work/exported"
got=$(sh "$guard" export "$repo" "$work/exported" 2> /dev/null)
if [ "$got" = "$full" ] && [ "$(cat "$work/exported/tests/native-tools-testboot/device/device_math.c")" = one ] &&
    [ -f "$work/exported/lib/cuda-native/sdk/include/cuda.h" ] && [ -f "$work/exported/lib/libcublas/device/cublas_x.cu" ] && [ ! -e "$work/exported/README" ]; then
	ok "export writes the committed files of the watched paths and prints the full commit"
else
	bad "export: printed '$got'"
fi
echo changed >> "$repo/tests/native-tools-testboot/device/device_math.c"
rm -rf "$work/exported2"
sh "$guard" export "$repo" "$work/exported2" > /dev/null 2>&1
rc=$?
if [ "$rc" -eq 1 ] && [ ! -e "$work/exported2" ]; then ok "export refuses a tree with a change that is not committed and writes nothing"; else bad "export of a dirty tree: status $rc"; fi
vcs checkout -q -- tests/native-tools-testboot/device/device_math.c
# the file that changes after the export is not in what was built: the exported copy keeps the committed text
echo later >> "$repo/tests/native-tools-testboot/device/device_math.c"
if [ "$(cat "$work/exported/tests/native-tools-testboot/device/device_math.c")" = one ]; then ok "the exported copy keeps the committed text when the working tree changes afterwards"; else bad "the exported copy follows the working tree"; fi
vcs checkout -q -- tests/native-tools-testboot/device/device_math.c

# record with the commit the build started from: HEAD that moved in the meantime is refused
rm -f "$out"
if sh "$guard" record "$repo" "$work/payload" "$out" "$full" > /dev/null 2>&1 && [ "$(sed -n 1p "$out")" = "commit	$full" ]; then ok "a record with the commit the build started from is written"; else bad "a record with the commit the build started from is refused"; fi
rm -f "$out"
echo more > "$repo/tests/native-tools-testboot/device/device_other.c"
vcs add -A > /dev/null && vcs commit -q -m moved
sh "$guard" record "$repo" "$work/payload" "$out" "$full" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && [ ! -e "$out" ] && grep -q 'started from' "$work/msg"; then ok "a record is refused when HEAD is no longer the commit the build started from"; else bad "HEAD moved: status $rc"; fi
full=$(vcs rev-parse HEAD)

# build.sh compiles from the exported copy of the committed files, never from the working tree, and records the commit it started from
# (a stand-in compiler records the sources it was asked for)
cp "$here/device/build.sh" "$repo/tests/native-tools-testboot/device/build.sh"
cp "$guard" "$repo/tests/native-tools-testboot/device/build-guard.sh"
cp "$here/guard.sh" "$repo/tests/native-tools-testboot/guard.sh"
printf 'row device_driver\n' > "$repo/tests/native-tools-testboot/device/device-cuda-rows.txt"
for f in device_driver.c device_runtime.c device_startup.c device_sgemm.c device_ptx.c device_math.c device_math_warp.c device_math_scalar.c device_math_coherence.c occupancy_blocks.c device_directives.c; do echo "$f" > "$repo/tests/native-tools-testboot/device/$f"; done
echo 'x' > "$repo/tests/native-tools-testboot/device/device_occupancy.cc"
vcs add -A > /dev/null && vcs commit -q -m "build files"
cat > "$work/fake-cc" <<'CC'
#!/bin/sh
out=
src=
while [ $# -gt 0 ]; do
	case $1 in -o) out=$2; shift ;; *.c | *.cc) src=$1 ;; esac
	shift
done
echo "$src" >> "$FAKE_CC_LOG"
printf 'program\n' > "$out"
CC
chmod +x "$work/fake-cc"
mkdir -p "$work/bpayload" "$work/btmp"
for lib in libcublas.so.13 libcublasLt.so.13 libcudart.so.13 libcuda.so.1; do echo lib > "$work/bpayload/$lib"; done
: > "$work/cc.log"
( cd "$repo" && PAYLOAD=$work/bpayload TMPDIR=$work/btmp DEVICE_CC=$work/fake-cc DEVICE_CXX=$work/fake-cc FAKE_CC_LOG=$work/cc.log sh tests/native-tools-testboot/device/build.sh ) > "$work/build.out" 2>&1
rc=$?
if [ "$rc" -eq 0 ] && [ -s "$work/cc.log" ] && ! grep -q "^$repo" "$work/cc.log" && [ "$(sed -n 1p "$work/bpayload/device-build.tsv")" = "commit	$(vcs rev-parse HEAD)" ]; then
	ok "build.sh compiles from the exported copy, not from the working tree, and records the commit"
else
	bad "build.sh: status $rc, sources: $(head -2 "$work/cc.log" | tr '\n' ' '), $(head -2 "$work/build.out")"
fi
[ -z "$(ls "$work/btmp")" ] && ok "build.sh removes its exported copy" || bad "build.sh leaves its exported copy in $work/btmp"

# no repository
mkdir -p "$work/plain"
rm -f "$out"
sh "$guard" record "$work/plain" "$work/payload" "$out" > /dev/null 2>&1
rc=$?
if [ "$rc" -eq 2 ] && [ ! -e "$out" ]; then ok "a directory with no repository ends with status 2 and writes nothing"; else bad "no repository: status $rc"; fi

# no program in the payload
mkdir -p "$work/empty"
sh "$guard" record "$repo" "$work/empty" "$out" > /dev/null 2>&1
rc=$?
if [ "$rc" -eq 1 ] && [ ! -e "$out" ]; then ok "a payload with no device program is refused and nothing is written"; else bad "no program: status $rc"; fi

# the compiler: a staged nvptx-compile needs the record of its build and the commit of the pin
recorder=$here/device/compiler-record.sh
pin=$work/compiler-pin.tsv
skipped=0
if [ -z "${NVPTX_PINNED:-}" ] || [ ! -x "${NVPTX_PINNED:-}" ]; then
	echo "skip NVPTX_PINNED is not set: the compiler cases need a real nvptx-compile built from a git tree with no changes (the guard asks the binary what it is)"
	skipped=1
else
# the commit the real compiler says it was built from is the pin of these cases; the compiler of another commit is the same binary against another pin
pinned=$("$NVPTX_PINNED" --version < /dev/null | awk '$1 == "commit:" { print $2 }')
other=2222222222222222222222222222222222222222
printf 'openmesa\t%s\n' "$pinned" > "$pin"
cp "$NVPTX_PINNED" "$work/payload/nvptx-compile"
rm -f "$out" "$work/payload/compiler-build.tsv"
BUILD_GUARD_PIN=$pin sh "$guard" record "$repo" "$work/payload" "$out" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && [ ! -e "$out" ] && grep -q 'no compiler-build.tsv' "$work/msg"; then
	ok "a compiler with no record of its build is refused and nothing is written"
else
	bad "a compiler with no record: status $rc"
fi
sh "$recorder" "$work/payload/nvptx-compile" "$pinned" > /dev/null 2>&1
printf 'openmesa\t%s\n' "$other" > "$work/other-pin.tsv"
BUILD_GUARD_PIN=$work/other-pin.tsv sh "$guard" record "$repo" "$work/payload" "$out" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && [ ! -e "$out" ] && grep -q "the pin is $other" "$work/msg"; then
	ok "a compiler built from another commit than the pin is refused"
else
	bad "a compiler of another commit: status $rc"
fi
printf 'changed' >> "$work/payload/nvptx-compile"
BUILD_GUARD_PIN=$pin sh "$guard" record "$repo" "$work/payload" "$out" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && [ ! -e "$out" ] && grep -q 'its hash differs' "$work/msg"; then
	ok "a compiler binary that is not the one the record names is refused"
else
	bad "a compiler with another hash: status $rc"
fi
cp "$NVPTX_PINNED" "$work/payload/nvptx-compile"
BUILD_GUARD_PIN=$work/no-such-pin sh "$guard" record "$repo" "$work/payload" "$out" > "$work/msg" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && [ ! -e "$out" ] && grep -q 'no pin of the compiler' "$work/msg"; then
	ok "a compiler is refused when there is no pin to compare with"
else
	bad "a compiler with no pin: status $rc"
fi
if sh "$recorder" "$work/payload/nvptx-compile" abc123 "$work/short.tsv" > /dev/null 2>&1; then
	bad "compiler-record.sh accepts a short commit"
else
	ok "compiler-record.sh refuses a commit that is not 40 hex digits"
fi
BUILD_GUARD_PIN=$pin sh "$guard" record "$repo" "$work/payload" "$out" > /dev/null 2>&1
rc=$?
if [ "$rc" -eq 0 ] && [ "$(sed -n 2p "$out")" = "openmesa	$pinned" ] && grep -q '	nvptx-compile$' "$out"; then
	ok "the compiler of the pin, with its record, is accepted: the record names the openmesa commit and the hash of the binary"
else
	bad "the compiler of the pin is refused: status $rc"
fi

fi

echo "build_guard_test: $passed passed, $failed failed${skipped:+, $skipped skipped}"
[ "$failed" -eq 0 ] || exit 1
[ "$skipped" -eq 0 ] || exit 3
