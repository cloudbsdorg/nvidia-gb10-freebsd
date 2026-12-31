#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# device_scalar_test.sh - the host side of the scalar device exercises
# (device/device_math_scalar.c), no card: the program builds, its references
# agree with the numbers worked out by hand from the PTX manual
# (scalar_selftest), and the PTX of every exercise of the manifest is taken by
# the ptxas of the SDK (a raw ptxas compile for sm_120: it does not go through
# nvptx-compile, and nothing here needs it).  The exercises themselves run only
# on a card, in the kit row device-cuda-rows.
#   PAYLOAD                   a directory with libcuda.so.1 (the staged libraries)
#   PTXAS                     the ptxas of the SDK
#   TMPDIR                    scratch directory
# Exit 0 all hold, 1 a check failed, 2 the setup is incomplete (never a skip).
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
die() { echo "error: $*" >&2; exit 2; }
: "${TMPDIR:?set TMPDIR}" "${PAYLOAD:?set PAYLOAD}" "${PTXAS:?set PTXAS}"
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
W=$(mktemp -d "$TMPDIR/device-scalar.XXXXXXXX") || exit 2
trap 'rm -rf "$W"' EXIT INT TERM
FAIL=0
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; }
ok() { echo "ok   $1"; }
D=$HERE/device
cc -std=gnu11 -Wall -Wextra -Werror -isystem "$REPO/lib/cuda-native/sdk/include" \
    "$D/device_math.c" "$D/device_math_warp.c" "$D/device_math_scalar.c" "$D/device_math_coherence.c" \
    -pthread "$PAYLOAD/libcuda.so.1" -lm -o "$W/device_math" || die "device_math does not build"
export LD_LIBRARY_PATH=$PAYLOAD
if "$W/device_math" scalar_selftest >"$W/selftest.out" 2>&1; then
	ok "the references agree with the manual's worked numbers"
else
	bad "scalar_selftest: $(cat "$W/selftest.out")"
fi
# every manifest row of the scalar exercises names an exercise that exists
awk '$2 == "device_math" && $3 ~ /^(scalar_|sys)/ { print $3 }' "$D/device-cuda-rows.txt" | sort -u >"$W/names"
[ -s "$W/names" ] || die "no scalar exercise in the manifest"
"$W/device_math" nothing 2>&1 >/dev/null | grep -E '^(scalar_|sys)' | sort >"$W/listed"
for name in $(cat "$W/names"); do
	grep -qx "$name" "$W/listed" || bad "$name is in the manifest and not in the program"
	"$W/device_math" "$name" --ptx >"$W/$name.ptx" || { bad "$name: no PTX"; continue; }
	if "$PTXAS" --gpu-name sm_120 -o "$W/$name.cubin" "$W/$name.ptx" >"$W/$name.log" 2>&1; then
		ok "$name: the SDK ptxas takes the program (raw ptxas, sm_120)"
	else
		bad "$name: $(tr '\n' ' ' <"$W/$name.log")"
	fi
done
# a kernel that must trap writes its word before the instruction (the proof that it ran: the verdict of a trap needs it): into host memory
# mapped for the device (the store through %sx, with membar.sys: the word that decides) and into a scratch word of device memory (with
# membar.gl: the witness that is printed), all four before the instruction; the scan is tried on a text that has the instruction first
word_before() { # word_before FILE INSTRUCTION: 0 when both stores and both membars come before the first INSTRUCTION
	awk -v ins="$2" 'index($0, ins) && !seen { seen = 1; if (!(host && sys && scratch && gl)) early = 1 }
	    index($0, "st.volatile.global.b32 [%sx]") { host = 1 } index($0, "membar.sys") { sys = 1 }
	    index($0, "st.volatile.global.b32 [%scr+32]") { scratch = 1 } index($0, "membar.gl") { gl = 1 }
	    END { exit (early || !seen) }' "$1" 2> /dev/null
}
for name in scalar_trap scalar_brkpt; do
	instruction=${name#scalar_}
	if [ -f "$W/$name.ptx" ] && tr ';' '\n' < "$W/$name.ptx" | word_before /dev/stdin "$instruction"; then
		ok "$name: the word of the kernel is stored to host memory and to device memory, with their membars, before $instruction"
	else
		bad "$name: the stores of the word (host memory with membar.sys, device memory with membar.gl) are not all before $instruction"
	fi
done
printf 'setp.eq.u32 %%p,%%t,0; @%%p trap;\nst.volatile.global.b32 [%%sx],%%n; membar.sys; st.volatile.global.b32 [%%scr+32],%%n; membar.gl;\n' > "$W/late.ptx"
if word_before "$W/late.ptx" trap; then bad "the scan accepts a trap that comes before the stores of the word (it cannot fail)"; else ok "the scan refuses a trap that comes before the stores of the word"; fi
printf 'st.volatile.global.b32 [%%scr+32],%%n; membar.gl; trap;\n' > "$W/devonly.ptx"
if word_before "$W/devonly.ptx" trap; then bad "the scan accepts a kernel that stores the word to device memory only (it cannot fail)"; else ok "the scan refuses a kernel that stores the word to device memory only"; fi
echo "device_scalar_test: $FAIL failed"
[ "$FAIL" -eq 0 ]
