#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
usage()
{
    printf 'usage: %s [host|fake|device]\n' "$0"
    printf '%s\n' \
        '  host    Check arithmetic with host memory.' \
        '  fake    Check native launches and stream refusals without arithmetic.' \
        '  device  Check arithmetic on a native GPU.' \
        'Set TMPDIR to an existing writable directory for test artifacts.' \
        'For fake or device mode, set CUDA_NATIVE_SDK to the built native SDK directory.'
}

mode=${1:-host}
case $mode in
help|--help) usage; exit 0 ;;
host) sdk= ;;
fake|device)
    sdk=${CUDA_NATIVE_SDK:-}
    if [ -z "$sdk" ] || [ ! -x "$sdk/bin/cuda-native-clang" ] ||
        [ ! -r "$sdk/lib64/libcudart.so.13" ]; then
        printf 'set CUDA_NATIVE_SDK to the built native SDK for fake or device checks (native compiler and runtime library required)\n' >&2
        exit 2
    fi
    ;;
*) usage >&2; exit 2 ;;
esac
if [ -z "${TMPDIR:-}" ] || [ ! -d "$TMPDIR" ] || [ ! -w "$TMPDIR" ]; then
    printf 'set TMPDIR to the assigned scratch directory (an existing writable directory)\n' >&2
    exit 2
fi
work=$(mktemp -d "$TMPDIR/cublas-vector-swap.XXXXXXXX")
keep_work=false
trap '[ "$keep_work" = true ] || rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
blas="$root/lib/libcublas"
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$sdk"
export LD_LIBRARY_PATH="$work/blas:$work/lt"
set -- "$work/blas/libcublas.so.13"
if [ "$mode" = host ]; then
    export CUBLAS_NATIVE_BACKEND=host
else
    export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$sdk/lib64"
    export CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1"
    export CUBLAS_NATIVE_BACKEND=device
    export CUDA_NATIVE_BACKEND=nvrm
    [ "$mode" != fake ] || export CUDA_NATIVE_BACKEND=fake
    set -- "$@" -DVECTOR_SWAP_DEVICE "$sdk/lib64/libcudart.so.13"
fi
c++ -std=c++20 -Wall -Wextra -Werror -isystem "$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/vector_swap_test.cc" "$@" -o "$work/swap"
trace="$work/launch.trace"
CUDA_NATIVE_STUB_TRACE="$trace" "$work/swap" "$mode"
if [ "$mode" = host ]; then
    CUBLAS_NATIVE_BACKEND=device "$work/swap" unavailable
fi
if [ "$mode" = fake ]; then
    expected=4
    if ! counts=$(awk -v expected="$expected" '
        /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
        END {
            printf "accepted=%d refused=%d expected=%d\n", accepted, refused, expected
            exit !(accepted == expected && refused == expected)
        }
    ' "$trace"); then
        printf '%s\nSWAP launch trace retained at %s\n' "$counts" "$trace" >&2
        keep_work=true
        exit 1
    fi
    printf '%s\nok   S/D/C/Z swap launch and closed-stream refusal checks (fake, arithmetic pending)\n' "$counts"
else
    printf 'ok   S/D/C/Z swapped both strided vectors (%s)\n' "$mode"
fi
