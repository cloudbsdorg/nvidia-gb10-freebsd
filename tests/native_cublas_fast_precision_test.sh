#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Run through landctl build-guard with the assigned scratch directory.
# For fake or device mode, supply an SDK with a working CUDA compiler.
# The fake provider can use a compiler configured to emit PTX-only cubins.

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
case $mode in
host) sdk= ;;
fake|device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK} ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac
work=$(mktemp -d "$TMPDIR/cublas-fast.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

blas="$root/lib/libcublas"
inc="$root/lib/cuda-native/sdk/include"
fixture="$root/tests/libcublas/fast_precision_test.c"
mkdir "$work/lt" "$work/blas"
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$sdk"
export LD_LIBRARY_PATH="$work/blas:$work/lt"

if [ "$mode" = host ]; then
    cc -std=c11 -Wall -Wextra -Werror -I"$inc" "$fixture" \
        "$work/blas/libcublas.so.13" -Wl,-rpath-link,"$work/lt" \
        -o "$work/fast"
    CUBLAS_NATIVE_BACKEND=host "$work/fast"
    printf 'ok   FAST GEMM Ex host arithmetic and storage validation\n'
    exit
fi

export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$sdk/lib64"
cc -std=c11 -Wall -Wextra -Werror -DFAST_PRECISION_DEVICE -I"$inc" "$fixture" \
    "$work/blas/libcublas.so.13" "$sdk/lib64/libcudart.so.13" \
    -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -Wl,-rpath,"$sdk/lib64" \
    -o "$work/fast"
if [ "$mode" = device ]; then
    env CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1" \
        CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=nvrm "$work/fast"
    printf 'ok   FAST GEMM Ex device arithmetic and storage validation\n'
else
    env CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1" \
        CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=fake \
        CUDA_NATIVE_STUB_TRACE="$work/fast.trace" "$work/fast" fake
    fast_modes=3
    gemm_forms=3
    awk -v expected="$((fast_modes * gemm_forms))" \
        '/"event":"launch"/ { count++; if (/"status":0/) accepted++ }
        END {
            printf "FAST fake provider accepted %d of %d launches (expected %d)\n", accepted, count, expected
            exit !(count == expected && accepted == expected)
        }' "$work/fast.trace"
fi
