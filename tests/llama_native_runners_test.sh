#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# llama_native_runners_test.sh - the two native llama.cpp runners and the
# bench-report backends that call them (Track #2433, step 2).  Nothing here is
# real: the "build" is a copy of /usr/bin/env beside the system's own shared
# object under the backend's name, the Linux program is a copy of /bin/echo
# whose interpreter is renamed, the static programs come from /rescue, and no
# GPU, kernel module, llama.cpp or Linuxulator is touched.
#
# Run: sh tests/llama_native_runners_test.sh
# Env: TMPDIR (scratch; default <repo>/tmp).

# No -e: a check that fails has to be counted and reported, not abort the run.
set -u

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
# The runners append the caller's library path to theirs; the checks below read
# the recorded path exactly, so it starts empty.
unset LD_LIBRARY_PATH

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REAL_REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
CUDA=$REAL_REPO/scripts/run-cuda-native-llama.sh
VK=$REAL_REPO/scripts/run-vulkan-native-llama.sh
BENCH=$REAL_REPO/scripts/bench-report.sh
SCRATCH=${TMPDIR:-$REAL_REPO/tmp}
mkdir -p "$SCRATCH"
W=$(mktemp -d "$SCRATCH/llama-native-runners-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
CWD=$(pwd)

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
finish() {
	printf '%d passed, %d failed\n' "$PASS" "$FAIL"
	# The status is the number of failed checks, however many there are.
	exit "$FAIL"
}

# ---- the fixtures ---------------------------------------------------------
# A backend library has to be a shared object, so the builds below carry a copy of the
# system's own one under the backend's name.
SO=/lib/libc.so.7
LL=$W/build/bin		# a native build: a program and both backend libraries
mkdir -p "$LL"
cp /usr/bin/env "$LL/env"
cp "$SO" "$LL/libggml-cuda.so"
cp "$SO" "$LL/libggml-vulkan.so"
LLN=$W/nocuda/bin	# the same program, no CUDA backend
mkdir -p "$LLN"
cp /usr/bin/env "$LLN/env"
LLV=$W/novulkan/bin	# the same program, no Vulkan backend
mkdir -p "$LLV"
cp /usr/bin/env "$LLV/env"
LLS=$W/static/bin	# a static FreeBSD program
mkdir -p "$LLS"
cp /rescue/echo "$LLS/echo"
cp "$SO" "$LLS/libggml-cuda.so"
LLSX=$W/staticlinux/bin # the same, branded Linux
mkdir -p "$LLSX"
cp /rescue/echo "$LLSX/echo"
chmod u+w "$LLSX/echo"	# /rescue/echo is read-only and brandelf has to write the copy
brandelf -t Linux "$LLSX/echo"
cp "$SO" "$LLSX/libggml-cuda.so"
LLD=$W/dirbackend/bin	# a build whose CUDA backend is a directory of that name
mkdir -p "$LLD/libggml-cuda.so"
cp /usr/bin/env "$LLD/env"
LLE=$W/emptybackend/bin	# a build whose CUDA backend is an empty file
mkdir -p "$LLE"
cp /usr/bin/env "$LLE/env"
: > "$LLE/libggml-cuda.so"
LLP=$W/progbackend/bin	# a build whose CUDA backend is a program
mkdir -p "$LLP"
cp /usr/bin/env "$LLP/env"
cp /usr/bin/env "$LLP/libggml-cuda.so"
LLW=$W/wrongarch/bin	# a build whose program is for the other machine
mkdir -p "$LLW"
cp /usr/bin/env "$LLW/env"
chmod u+w "$LLW/env"	# /usr/bin/env is read-only and dd has to write the copy
cp "$SO" "$LLW/libggml-cuda.so"
cp "$SO" "$LLW/libggml-vulkan.so"
# e_machine is the halfword at offset 18 of the ELF header: give it the other architecture's value
case $(uname -m) in
amd64) printf '\267\000' | dd of="$LLW/env" bs=1 seek=18 conv=notrunc 2> /dev/null ;;	# EM_AARCH64
arm64) printf '\076\000' | dd of="$LLW/env" bs=1 seek=18 conv=notrunc 2> /dev/null ;;	# EM_X86_64
esac
LLF=$W/foreigncuda/bin	# a build that ships its own libcuda.so.1
mkdir -p "$LLF"
cp /usr/bin/env "$LLF/env"
cp "$SO" "$LLF/libggml-cuda.so"
: > "$LLF/libcuda.so.1"
LLG=$W/foreignvulkan/bin	# a build that ships its own libvulkan.so.1
mkdir -p "$LLG"
cp /usr/bin/env "$LLG/env"
cp "$SO" "$LLG/libggml-vulkan.so"
: > "$LLG/libvulkan.so.1"
INH=$W/inherited		# a directory the caller left on LD_LIBRARY_PATH, holding another libcuda
mkdir -p "$INH"
: > "$INH/libcuda.so.1"
INHV=$W/inherited-vk	# the same, holding another Vulkan loader
mkdir -p "$INHV"
: > "$INHV/libvulkan.so.1"
UNTRUSTED=$W/untrusted	# a tool path anyone can write to
mkdir -p "$UNTRUSTED"
chmod 777 "$UNTRUSTED"
# a program with a Linux interpreter: /bin/echo's bytes with the loader's name changed
# (both names are 20 characters, so nothing moves)
sed 's|/libexec/ld-elf.so.1|/lib64/ld-linux.so.1|' /bin/echo > "$LL/linux-prog"
chmod +x "$LL/linux-prog"
printf 'this is not an ELF file\n' > "$LL/text-prog"
chmod +x "$LL/text-prog"
LIB=$W/lib		# our two CUDA libraries
mkdir -p "$LIB"
: > "$LIB/libcuda.so.1"
: > "$LIB/libcudart-native.so.13"
mkdir -p "$W/lib-nocuda" "$W/lib-nort" "$W/empty"
: > "$W/lib-nocuda/libcudart-native.so.13"
: > "$W/lib-nort/libcuda.so.1"
REC=$W/record
# the recording program: it writes what it was given, then exits with the status it was told
SCRIPT='{ printf "pwd=%s\n" "$PWD"; printf "args=%s\n" "$*"; printf "ld=%s\n" "${LD_LIBRARY_PATH:-}"; printf "nvrm=%s\n" "${CUDA_NATIVE_NVRM_LIBRARY:-}"; printf "ptx=%s\n" "${CUDA_NATIVE_PTX_COMPILER:-}"; printf "vk=%s\n" "${GGML_VK_VISIBLE_DEVICES:-}"; } > "$REC"; exit "${STUB_RC:-0}"'

# The fixtures have to be what they claim, or a refusal below proves nothing.
if [ "$(readelf -l "$LL/linux-prog" 2> /dev/null | sed -n 's/.*\[Requesting program interpreter: \(.*\)\]$/\1/p')" = /lib64/ld-linux.so.1 ]; then
	ok "the fixture's program really has a Linux interpreter"
else
	bad "the fixture's program really has a Linux interpreter"
fi
if readelf -l "$LLS/echo" > "$W/static.hdr" 2> /dev/null && [ "$(grep -c INTERP "$W/static.hdr")" = 0 ]; then
	ok "the fixture's static program really has no interpreter"
else
	bad "the fixture's static program really has no interpreter"
fi
if [ "$(brandelf -v "$LLSX/echo" 2> /dev/null | sed -n "s/.*brand '\([A-Za-z]*\)'.*/\1/p")" = Linux ]; then
	ok "the fixture's static program really is branded Linux"
else
	bad "the fixture's static program really is branded Linux"
fi
_elf_machine() { readelf -h "$1" 2> /dev/null | sed -n 's/^[[:space:]]*Machine:[[:space:]]*//p' | head -1; }
if [ -n "$(_elf_machine "$LLW/env")" ] && [ "$(_elf_machine "$LLW/env")" != "$(_elf_machine /usr/bin/env)" ]; then
	ok "the fixture's program really is for the other machine ($(_elf_machine "$LLW/env"))"
else
	bad "the fixture's program really is for the other machine ($(_elf_machine "$LLW/env"))"
fi
if readelf -h "$LL/libggml-cuda.so" 2> /dev/null | grep -F -q -- 'DYN (Shared object file)'; then
	ok "the fixture's backend library really is a shared object"
else
	bad "the fixture's backend library really is a shared object"
fi

LAST_RC=0
# Every run starts from an empty record, so a refusal can be told from a run
# that left the previous run's record behind.
rc_of() { rm -f "$REC"; "$@" > "$W/out" 2> "$W/err"; LAST_RC=$?; }
stub() { # stub RUNNER LLDIR [ENV=VALUE...]: the recording program through the runner
	_r=$1
	_ll=$2
	shift 2
	rc_of env "$@" REC="$REC" LL="$_ll" sh "$_r" env sh -c "$SCRIPT" sh -m model.gguf -ngl 99
}
prog() { # prog RUNNER LLDIR PROG [ENV=VALUE...]: another program of the build
	_r=$1
	_ll=$2
	_p=$3
	shift 3
	rc_of env "$@" LL="$_ll" sh "$_r" "$_p" -m model.gguf -ngl 99
}
refused() { # refused NAME [TEXT]: status 1, nothing ran, and stderr says TEXT
	_name=$1
	_text=${2:-}
	if [ "$LAST_RC" -ne 1 ]; then
		bad "$_name (rc=$LAST_RC, want 1)"
	elif [ -e "$REC" ] || [ -s "$W/out" ]; then
		bad "$_name (the program ran)"
	elif [ -n "$_text" ] && ! grep -F -q -- "$_text" "$W/err"; then
		bad "$_name (stderr does not say: $_text)"
	else
		ok "$_name"
	fi
}
usage_refused() { # usage_refused NAME: status 2 and a usage line
	if [ "$LAST_RC" -eq 2 ] && grep -F -q -- "usage:" "$W/err"; then ok "$1"; else bad "$1 (rc=$LAST_RC)"; fi
}
rec() { grep -F -q -- "$1" "$REC" 2> /dev/null; }
recfield() { sed -n "s/^$1=//p" "$REC" 2> /dev/null; }

# ---- the runners exist, parse and are executable --------------------------
for f in "$CUDA" "$VK"; do
	n=$(basename "$f")
	if [ -f "$f" ]; then ok "$n exists"; else bad "$n exists"; fi
	if [ -x "$f" ]; then ok "$n is executable (bench-report calls it directly)"; else bad "$n is executable (bench-report calls it directly)"; fi
	rc=0
	sh -n "$f" 2> "$W/parse.err" || rc=$?
	expect_rc "$n parses" "$rc" 0
	if [ -f "$f" ] && ! grep -v '^[[:space:]]*#' "$f" | grep -q -e 'ldd'; then
		ok "$n never asks ldd to run a binary"
	else
		bad "$n never asks ldd to run a binary"
	fi
done

# ---- the rules both runners share live in one helper ----------------------
HELPER=$REAL_REPO/scripts/lib/native-runner.sh
if [ -f "$HELPER" ]; then ok "the shared helper native-runner.sh exists"; else bad "the shared helper native-runner.sh exists"; fi
rc=0
sh -n "$HELPER" 2> "$W/parse.err" || rc=$?
expect_rc "native-runner.sh parses" "$rc" 0
for f in "$CUDA" "$VK"; do
	n=$(basename "$f")
	if grep -q -e '^\. "\$nr_here/lib/native-runner\.sh"$' "$f"; then
		ok "$n sources the shared helper"
	else
		bad "$n sources the shared helper"
	fi
	if ! grep -v '^[[:space:]]*#' "$f" | grep -q -e 'ld-elf\.so\.1'; then
		ok "$n takes the interpreter rule from the helper, not from a copy of its own"
	else
		bad "$n takes the interpreter rule from the helper, not from a copy of its own"
	fi
done
mkdir -p "$W/nohelper"
cp "$CUDA" "$W/nohelper/run-cuda-native-llama.sh"
rc_of sh "$W/nohelper/run-cuda-native-llama.sh" env
refused "a runner whose helper is not beside it refuses to run anything" "native-runner.sh"

rc_of sh "$CUDA"
usage_refused "the CUDA runner without a program prints a usage line and exits 2"
rc_of sh "$VK"
usage_refused "the Vulkan runner without a program prints a usage line and exits 2"
rc_of sh "$CUDA" /usr/bin/env
usage_refused "the CUDA runner refuses a program name that is a path"
rc_of sh "$VK" ./env
usage_refused "the Vulkan runner refuses a program name that is a path"

# ---- the CUDA runner refuses everything that is not ours ------------------
stub "$CUDA" "$W/no-such-build"
refused "a build directory that does not exist is refused" "$W/no-such-build"
prog "$CUDA" "$LL" no-such-program
refused "a program that is not in the build is refused" "no-such-program"
prog "$CUDA" "$LL" text-prog
refused "a program that is not an ELF file is refused" "not an ELF file"
prog "$CUDA" "$LL" linux-prog
refused "a program with a Linux interpreter is refused" "not a native FreeBSD binary"
if grep -F -q -- "/lib64/ld-linux.so.1" "$W/err"; then
	ok "the refusal names the interpreter it found"
else
	bad "the refusal names the interpreter it found"
fi
prog "$CUDA" "$LLSX" echo
refused "a static program that is not branded FreeBSD is refused" "not FreeBSD"
stub "$CUDA" "$LLN"
refused "a build without a CUDA backend is refused" "libggml-cuda"
stub "$CUDA" "$LL" CUDA_NATIVE_LIBDIR="$W/lib-nocuda"
refused "a library directory without libcuda.so.1 is refused" "libcuda.so.1"
stub "$CUDA" "$LL" CUDA_NATIVE_LIBDIR="$W/lib-nort"
refused "a library directory without libcudart-native.so.13 is refused" "libcudart-native.so.13"
stub "$CUDA" "$LL" CUDA_NATIVE_LIBDIR="$LIB" RUNNER_PATH="$W/empty"
refused "the runner refuses when it cannot read the program headers" "readelf"

# ---- the runners refuse what is not for this machine, or is not ours -------
rc_of sh "$CUDA" --help
if [ "$LAST_RC" -eq 0 ] && grep -F -q -- "PROG" "$W/out" && grep -F -q -- "CUDA_NATIVE_LIBDIR" "$W/out"; then
	ok "the CUDA runner's --help prints its usage and exits 0"
else
	bad "the CUDA runner's --help prints its usage and exits 0 (rc=$LAST_RC)"
fi
rc_of sh "$VK" -h
if [ "$LAST_RC" -eq 0 ] && grep -F -q -- "PROG" "$W/out" && grep -F -q -- "GGML_VK_VISIBLE_DEVICES" "$W/out"; then
	ok "the Vulkan runner's -h prints its usage and exits 0"
else
	bad "the Vulkan runner's -h prints its usage and exits 0 (rc=$LAST_RC)"
fi
rc_of sh "$CUDA" /usr/bin/env
if [ "$LAST_RC" -eq 2 ] && grep -F -q -- "not a path" "$W/err"; then
	ok "the CUDA runner says that a program name is not a path"
else
	bad "the CUDA runner says that a program name is not a path (rc=$LAST_RC)"
fi
prog "$CUDA" "$LLW" env
refused "a program built for the other machine is refused" "this machine is"
prog "$VK" "$LLW" env
refused "the Vulkan runner refuses a program built for the other machine" "this machine is"
stub "$CUDA" "$LLD"
refused "a backend library that is a directory is refused" "libggml-cuda"
stub "$CUDA" "$LLE"
refused "a backend library that is an empty file is refused" "libggml-cuda"
stub "$CUDA" "$LLP"
refused "a backend library that is a program is refused" "libggml-cuda"
stub "$CUDA" "$LLF" CUDA_NATIVE_LIBDIR="$LIB"
refused "a build that ships its own libcuda.so.1 is refused" "$LLF"
stub "$CUDA" "$LL" CUDA_NATIVE_LIBDIR="$LIB" LD_LIBRARY_PATH="$INH"
refused "an inherited path holding another libcuda.so.1 is refused" "$INH"
stub "$CUDA" "$LL" CUDA_NATIVE_LIBDIR="$LIB" RUNNER_PATH="$UNTRUSTED"
refused "a tool path anyone can write is refused" "RUNNER_PATH"
stub "$VK" "$LLG"
refused "a build that ships its own libvulkan.so.1 is refused" "libvulkan.so.1"
stub "$VK" "$LL" LD_LIBRARY_PATH="$INHV"
refused "an inherited path holding another libvulkan.so.1 is refused" "$INHV"
stub "$VK" "$LL" RUNNER_PATH="$UNTRUSTED"
refused "the Vulkan runner refuses a tool path anyone can write" "RUNNER_PATH"

# ---- the CUDA runner runs a native program of a CUDA build ----------------
stub "$CUDA" "$LL" CUDA_NATIVE_LIBDIR="$LIB" \
    CUDA_NATIVE_NVRM_LIBRARY=/w/libnvrm.so.1 CUDA_NATIVE_PTX_COMPILER=/w/nvptx-compile
if [ "$LAST_RC" -eq 0 ] && [ -s "$REC" ]; then
	ok "a native program of a CUDA build runs"
else
	bad "a native program of a CUDA build runs (rc=$LAST_RC)"
fi
rec 'args=-m model.gguf -ngl 99'
expect_rc "the program's own arguments reach it" $? 0
if [ "$(recfield ld)" = "$LIB:$LL" ]; then
	ok "our library directory comes first on LD_LIBRARY_PATH, then the build directory"
else
	bad "our library directory comes first on LD_LIBRARY_PATH, then the build directory ($(recfield ld))"
fi
if [ "$(recfield pwd)" = "$CWD" ]; then
	ok "the runner leaves the working directory alone"
else
	bad "the runner leaves the working directory alone ($(recfield pwd))"
fi
rec 'nvrm=/w/libnvrm.so.1'
expect_rc "libcuda's own NVRM variable is passed through" $? 0
rec 'ptx=/w/nvptx-compile'
expect_rc "libcuda's own PTX compiler variable is passed through" $? 0

stub "$CUDA" "$LL" CUDA_NATIVE_LIBDIR="$LIB" STUB_RC=7
expect_rc "the program's exit status is the runner's" "$LAST_RC" 7

stub "$CUDA" "$LL"
if [ "$LAST_RC" -eq 0 ] && [ "$(recfield ld)" = "$LL" ]; then
	ok "without CUDA_NATIVE_LIBDIR the runner adds only the build and needs no library file"
else
	bad "without CUDA_NATIVE_LIBDIR the runner adds only the build and needs no library file (rc=$LAST_RC, $(recfield ld))"
fi

prog "$CUDA" "$LLS" echo
if [ "$LAST_RC" -eq 0 ] && grep -F -q -- "-m model.gguf -ngl 99" "$W/out"; then
	ok "a static FreeBSD program of a CUDA build runs"
else
	bad "a static FreeBSD program of a CUDA build runs (rc=$LAST_RC)"
fi

rc_of env GB10_WORK="$W/work" sh "$CUDA" llama-bench
refused "the CUDA runner's default build directory is the native CUDA build" \
    "$W/work/llm/build-native-cuda/bin"

# ---- the Vulkan runner ----------------------------------------------------
stub "$VK" "$LLV"
refused "a build without a Vulkan backend is refused" "libggml-vulkan"
prog "$VK" "$LL" linux-prog
refused "the Vulkan runner refuses a program with a Linux interpreter" "not a native FreeBSD binary"
prog "$VK" "$LL" text-prog
refused "the Vulkan runner refuses a program that is not an ELF file" "not an ELF file"
stub "$VK" "$LL" GGML_VK_VISIBLE_DEVICES=1
if [ "$LAST_RC" -eq 0 ] && rec 'vk=1' && [ "$(recfield ld)" = "$LL" ]; then
	ok "a native program of a Vulkan build runs, with its device list and only the build on the library path"
else
	bad "a native program of a Vulkan build runs, with its device list and only the build on the library path (rc=$LAST_RC)"
fi
rc_of env GB10_WORK="$W/work" sh "$VK" llama-bench
refused "the Vulkan runner's default build directory is the native Vulkan build" \
    "$W/work/llm/build-native-vulkan/bin"

# ---- bench-report's native backends ---------------------------------------
BR=$W/bench/scripts
BW=$W/benchwork
mkdir -p "$BR" "$BW/llm"
cp "$BENCH" "$BR/bench-report.sh"
make_stub() { # make_stub PATH NAME
	cat > "$1" <<STUB
#!/bin/sh
printf '%s %s\n' "$2" "\$*" >> "\$STUB_LOG"
[ -n "\${STUB_FAIL:-}" ] && exit 3
printf '{"stub":"%s"}\n' "$2"
STUB
	chmod +x "$1"
}
make_stub "$BR/run-cuda-native-llama.sh" cuda-native
make_stub "$BR/run-vulkan-native-llama.sh" vulkan-native
make_stub "$BR/run-cuda-llama.sh" cuda
make_stub "$BW/llm/run-nv-vulkan.sh" vulkan
STUB_LOG=$W/stub.log
export STUB_LOG
bench() { # bench BACKEND OUTDIR [ENV=VALUE...]
	_b=$1
	_o=$2
	shift 2
	rc_of env "$@" STUB_LOG="$STUB_LOG" GB10_WORK="$BW" MODELS="$W/models" \
	    sh "$BR/bench-report.sh" "$_b" "$_o"
}

: > "$STUB_LOG"
bench cuda-native "$W/o1" ONLY=3b
expect_rc "bench-report runs the cuda-native backend" "$LAST_RC" 0
if [ "$(grep -c '^cuda-native ' "$STUB_LOG")" = 1 ]; then
	ok "ONLY=3b runs the 3B model alone, through run-cuda-native-llama.sh"
else
	bad "ONLY=3b runs the 3B model alone, through run-cuda-native-llama.sh"
fi
if grep -F -q -- "-m $W/models/Llama-3.2-3B-Instruct-Q4_K_M.gguf -ngl 99 -fa 1 -t 8 -r 3 -p 512 -n 128 -o json" "$STUB_LOG"; then
	ok "the run passes the model and the benchmark flags"
else
	bad "the run passes the model and the benchmark flags"
fi
if [ -f "$W/o1/cuda-native-Llama-3.2-3B-Instruct-Q4_K_M.json" ] &&
    [ -f "$W/o1/cuda-native-Llama-3.2-3B-Instruct-Q4_K_M.err" ] && [ -f "$W/o1/run.log" ]; then
	ok "it leaves <backend>-<model>.json, .err and run.log"
else
	bad "it leaves <backend>-<model>.json, .err and run.log"
fi
if grep -F -q -- '{"stub":"cuda-native"}' "$W/o1/cuda-native-Llama-3.2-3B-Instruct-Q4_K_M.json" 2> /dev/null; then
	ok "the JSON file holds what the runner printed"
else
	bad "the JSON file holds what the runner printed"
fi
if grep -F -q -- "cuda-native Llama-3.2-3B-Instruct-Q4_K_M fa=1" "$W/o1/run.log" 2> /dev/null &&
    grep -F -q -- "rc=0" "$W/o1/run.log" 2> /dev/null; then
	ok "run.log names the backend, the model, its flash-attention setting and the status"
else
	bad "run.log names the backend, the model, its flash-attention setting and the status"
fi

: > "$STUB_LOG"
bench vulkan-native "$W/o2" ONLY=3b
expect_rc "bench-report runs the vulkan-native backend" "$LAST_RC" 0
if [ "$(grep -c '^vulkan-native ' "$STUB_LOG")" = 1 ]; then
	ok "ONLY=3b runs it through run-vulkan-native-llama.sh"
else
	bad "ONLY=3b runs it through run-vulkan-native-llama.sh"
fi
if grep -F -q -- '{"stub":"vulkan-native"}' "$W/o2/vulkan-native-Llama-3.2-3B-Instruct-Q4_K_M.json" 2> /dev/null; then
	ok "its JSON file is named for the backend"
else
	bad "its JSON file is named for the backend"
fi

: > "$STUB_LOG"
bench cuda "$W/o3" ONLY=3b
expect_rc "the existing cuda backend still runs" "$LAST_RC" 0
if [ "$(grep -c '^cuda ' "$STUB_LOG")" = 1 ]; then
	ok "it still goes through run-cuda-llama.sh"
else
	bad "it still goes through run-cuda-llama.sh"
fi

: > "$STUB_LOG"
bench vulkan "$W/o4" ONLY=3b
expect_rc "the existing vulkan backend still runs" "$LAST_RC" 0
if [ "$(grep -c '^vulkan ' "$STUB_LOG")" = 1 ]; then
	ok "it still goes through \$W/llm/run-nv-vulkan.sh"
else
	bad "it still goes through \$W/llm/run-nv-vulkan.sh"
fi

: > "$STUB_LOG"
bench cuda-native "$W/o5" ONLY='3b 7b'
expect_rc "two models run when ONLY names two" "$LAST_RC" 0
if [ "$(grep -c '^cuda-native ' "$STUB_LOG")" = 2 ] && grep -F -q -- "-fa 0,1" "$STUB_LOG"; then
	ok "the 7B row carries its own flash-attention setting"
else
	bad "the 7B row carries its own flash-attention setting"
fi

: > "$STUB_LOG"
bench cuda-native "$W/o6" ONLY=3b STUB_FAIL=1
expect_rc "a run that fails gives exit status 1" "$LAST_RC" 1
if grep -F -q -- "rc=3" "$W/o6/run.log" 2> /dev/null; then
	ok "run.log records the runner's own status"
else
	bad "run.log records the runner's own status"
fi

: > "$STUB_LOG"
rc_of env STUB_LOG="$STUB_LOG" MODELS="$W/models" ONLY=3b sh "$BR/bench-report.sh" cuda-native "$W/o8"
if [ "$LAST_RC" -eq 0 ] && [ "$(grep -c '^cuda-native ' "$STUB_LOG")" = 1 ]; then
	ok "the native backend needs no work root"
else
	bad "the native backend needs no work root (rc=$LAST_RC)"
fi

sh "$BENCH" --help > "$W/help" 2>&1
rc=$?
if [ "$rc" -eq 0 ] && grep -F -q -- "cuda-native" "$W/help" && grep -F -q -- "vulkan-native" "$W/help"; then
	ok "the help names both native backends"
else
	bad "the help names both native backends (rc=$rc)"
fi
rc_of sh "$BENCH" bogus "$W/o7"
if [ "$LAST_RC" -eq 2 ] && grep -F -q -- "cuda-native" "$W/err" && grep -F -q -- "vulkan-native" "$W/err" &&
    grep -F -q -- "cuda" "$W/err" && grep -F -q -- "vulkan" "$W/err"; then
	ok "an unknown backend is refused and the usage names every backend"
else
	bad "an unknown backend is refused and the usage names every backend (rc=$LAST_RC)"
fi
rc_of sh "$BENCH" cuda-native
usage_refused "a missing output directory is a usage error"

finish
