#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Run with landctl build-guard and the assigned scratch directory.

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
precision=${2:-single-precision}
case $precision in
single-precision) expected_refused=0; set -- -DTEST_COMPLEX ;;
double-precision) expected_refused=1; set -- -DTEST_COMPLEX -DTEST_COMPLEX_DOUBLE ;;
*) printf 'usage: %s [host|fake|device] [single-precision|double-precision]\n' "$0" >&2
   exit 2 ;;
esac
case $mode in
host) sdk= ;;
fake)
    sdk=${CUDA_NATIVE_SDK:-"$TMPDIR/step-05-sdk/sdk-ptx-only"}
    provider=fake
    ;;
device)
    sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK to the built native SDK}
    provider=nvrm
    ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac

work=$(mktemp -d "$TMPDIR/cublas-cgemm.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
blas="$root/lib/libcublas"
inc="$root/lib/cuda-native/sdk/include"
fixtures="$root/tests/libcublas"
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$sdk"

if [ "$mode" = host ]; then
    c++ -std=c++20 -Wall -Wextra -Werror "$@" -isystem "$inc" \
        "$fixtures/typed_gemm_test.cc" "$work/blas/libcublas.so.13" \
        -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -o "$work/cgemm"
    for form in single strided pointers; do
        env LD_LIBRARY_PATH="$work/blas:$work/lt" CUBLAS_NATIVE_BACKEND=host \
            "$work/cgemm" "$form"
        printf 'ok   %s complex %s host GEMM\n' "$precision" "$form"
    done
    exit
fi

cc -std=c11 -Wall -Wextra -Werror "$@" -I"$inc" "$fixtures/cgemm_device_test.c" \
    "$work/blas/libcublas.so.13" "$work/lt/libcublasLt.so.13" \
    "$sdk/lib64/libcudart.so.13" -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" \
    -Wl,-rpath,"$sdk/lib64" -o "$work/cgemm"
env LD_LIBRARY_PATH="$work/blas:$work/lt:$sdk/lib64" \
    CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1" \
    CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND="$provider" \
    CUDA_NATIVE_STUB_TRACE="$work/cgemm.trace" "$work/cgemm" "$mode"
if [ "$mode" = device ]; then
    printf 'ok   %s complex GEMM device arithmetic in all three forms\n' "$precision"
    exit
fi
forms=3
awk -v expected="$forms" -v expected_refused="$expected_refused" '
    /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
    END {
        printf "Complex GEMM launches: %d accepted, %d refused\n",
            accepted, refused
        exit !(accepted == expected && refused == expected_refused)
    }' "$work/cgemm.trace"
