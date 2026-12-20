#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
: "${CXX:=c++}"
mode=${1:-host}
group=${2:-all}
case $mode in
host) sdk=; provider=host ;;
fake) sdk=${CUDA_NATIVE_SDK:?set the native SDK}; provider=fake ;;
device) sdk=${CUDA_NATIVE_SDK:?set the native SDK}; provider=nvrm ;;
*) echo 'usage: native_cublas_ger_test.sh [host|fake|device] [all|real|complex]' >&2; exit 2 ;;
esac
case $group in
all|real|complex) ;;
*) echo 'expected all, real, or complex GER group' >&2; exit 2 ;;
esac

work=$(mktemp -d "$TMPDIR/cublas-ger.XXXXXXXX")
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
        set -- "$@" -DGER_TEST_DEVICE "$sdk/lib64/libcudart.so.13" \
            -Wl,-rpath,"$sdk/lib64"
    fi
    "$CXX" -std=c++20 -Wall -Wextra -Werror -isystem "$sdkinc" \
        "$root/tests/libcublas/ger_test.cc" "$@" -o "$bin"
    case $mode in
    host)
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=host "$bin"
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=device "$bin" unavailable
        ;;
    fake)
        trace="$work/$name.trace"
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
            CUDA_NATIVE_BACKEND=fake "$bin" fake
        awk -v name="$name" '
            /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
            END {
                printf "%s GER launches: %d accepted, %d refused\n", name, accepted, refused;
                exit !(accepted == 3 && refused == 1)
            }' "$trace"
        ;;
    device)
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND="$provider" "$bin"
        ;;
    esac
    printf 'ok   %s GER (%s)\n' "$name" "$mode"
}

if [ "$group" != complex ]; then
    run_case SGER -DTEST_FLOAT
    run_case DGER -DTEST_DOUBLE
fi
if [ "$group" != real ]; then
    run_case CGERU -DTEST_COMPLEX
    run_case ZGERU -DTEST_COMPLEX_DOUBLE
    run_case CGERC -DTEST_COMPLEX -DTEST_CONJUGATE
    run_case ZGERC -DTEST_COMPLEX_DOUBLE -DTEST_CONJUGATE
fi
