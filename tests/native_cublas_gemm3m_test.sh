#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
mode=${1:-host}
case $mode in
host) sdk=; provider=host ;;
fake) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK for fake mode}; provider=fake ;;
device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK for device mode}; provider=nvrm ;;
*) echo 'usage: native_cublas_gemm3m_test.sh [host|fake|device]' >&2; exit 2 ;;
esac
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
: "${CXX:=c++}"

work=$(mktemp -d "$TMPDIR/cublas-gemm3m.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
blas="$work/blas"
lt="$work/lt"
sdkinc="$root/lib/cuda-native/sdk/include"
mkdir "$lt" "$blas"

env MAKEOBJDIR="$lt" make -C "$root/lib/libcublas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$blas" LT_OBJ="$lt" make -C "$root/lib/libcublas" -j4 all \
    CUDA_NATIVE_SDK="$sdk"

run_case()
{
    name=$1
    shift
    bin="$work/$name"
    set -- "$@" "$blas/libcublas.so.13" "$lt/libcublasLt.so.13" \
        -Wl,-rpath,"$blas" -Wl,-rpath,"$lt"
    ld_path="$blas:$lt"
    if [ "$mode" != host ]; then
        driver="${CUDA_NATIVE_DRIVER_LIBRARY:-$sdk/lib64/libcuda.so.1}"
        ld_path="$ld_path:$sdk/lib64"
        set -- "$@" -DGEMM3M_TEST_DEVICE "$sdk/lib64/libcudart.so.13" \
            -Wl,-rpath,"$sdk/lib64"
    fi
    "$CXX" -std=c++20 -Wall -Wextra -Werror -isystem "$sdkinc" \
        "$root/tests/libcublas/gemm3m_test.cc" "$@" -o "$bin"
    case $mode in
    host)
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=host "$bin"
        ;;
    fake|device)
        trace="$work/$name.trace"
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
            CUDA_NATIVE_BACKEND="$provider" "$bin" "$mode"
        ;;
    esac
    if [ "$mode" = fake ]; then
        awk -v name="$name" '
            /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
            END {
                printf "%s launches: %d accepted, %d refused\n", name, accepted, refused;
                exit !(accepted == 3 && refused == 1)
            }' "$trace"
    fi
    printf 'ok   %s (%s)\n' "$name" "$mode"
}

run_case cublasCgemm3m -DTEST_COMPLEX
run_case cublasZgemm3m -DTEST_COMPLEX_DOUBLE
