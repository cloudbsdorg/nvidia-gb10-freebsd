#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Run through landctl build-guard with the assigned scratch directory.
# For fake mode, the SDK may use a compiler that emits PTX-only cubins.

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
case $mode in
host) sdk= ;;
fake|device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK} ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac
work=$(mktemp -d "$TMPDIR/cublas-dgemm.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

blas="$root/lib/libcublas"
inc="$root/lib/cuda-native/sdk/include"
fixtures="$root/tests/libcublas"
mkdir "$work/lt" "$work/blas"
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$sdk"
export LD_LIBRARY_PATH="$work/blas:$work/lt"
if [ "$mode" = host ]; then
    c++ -std=c++20 -Wall -Wextra -Werror -DTEST_DOUBLE -isystem "$inc" \
        "$fixtures/typed_gemm_test.cc" "$work/blas/libcublas.so.13" \
        -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -o "$work/dgemm"
    for form in single strided pointers; do
        CUBLAS_NATIVE_BACKEND=host "$work/dgemm" "$form"
        printf 'ok   FP64 %s host GEMM\n' "$form"
    done
    exit
fi

export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$sdk/lib64"
export CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1"
export CUBLAS_NATIVE_BACKEND=device
cc -std=c11 -Wall -Wextra -Werror -I"$inc" "$fixtures/dgemm_device_test.c" \
    "$work/blas/libcublas.so.13" "$sdk/lib64/libcudart.so.13" \
    -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -Wl,-rpath,"$sdk/lib64" \
    -o "$work/dgemm"
if [ "$mode" = device ]; then
    CUDA_NATIVE_BACKEND=nvrm "$work/dgemm"
    printf 'ok   FP64 GEMM device arithmetic in all three forms\n'
else
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_STUB_TRACE="$work/dgemm.trace" \
        "$work/dgemm" fake
    forms=3
    awk -v expected="$forms" '/"event":"launch"/ {
            count++
            if (/"status":0/) accepted++
        }
        END {
            printf "FP64 fake launches accepted %d of %d (expected %d)\n",
                accepted, count, expected
            exit !(count == expected && accepted == expected)
        }' "$work/dgemm.trace"
fi
