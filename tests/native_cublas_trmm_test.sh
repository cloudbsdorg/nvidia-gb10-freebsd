#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
mode=${1-host}
usage()
{
    printf 'usage: %s [host|fake|device]\n' "$0" >&2
    exit 2
}

[ "$#" -le 1 ] || usage
case $mode in
host) sdk= ;;
fake|device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK to the native SDK} ;;
*) usage ;;
esac
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
: "${CXX:=c++}"
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d "$TMPDIR/cublas-trmm.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
blas="$work/blas"
lt="$work/lt"
sdkinc="$root/lib/cuda-native/sdk/include"
mkdir "$lt" "$blas"

env MAKEOBJDIR="$lt" make -C "$root/lib/libcublas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$blas" LT_OBJ="$lt" make -C "$root/lib/libcublas" -j4 all \
    CUDA_NATIVE_SDK="$sdk"

preserve_trace()
{
    failure=$1
    if [ -s "$trace" ]; then
        saved_trace=$(mktemp "$TMPDIR/$api.trace.XXXXXXXX")
        cp "$trace" "$saved_trace"
        printf '%s fake %s. Trace saved to %s.\n' "$api" "$failure" "$saved_trace" >&2
    else
        printf '%s fake %s before recording any launch.\n' "$api" "$failure" >&2
    fi
}

run_case()
{
    api=$1
    shift
    bin="$work/$api"
    ld_path="$blas:$lt"
    cc -std=c11 -Wall -Wextra -Werror "-DTRMM_ENTRY=$api" -isystem "$sdkinc" \
        -c "$root/tests/libcublas/invalid_blas_enum.c" -o "$work/invalid-enum.o"
    set -- "$@" "$work/invalid-enum.o" "$blas/libcublas.so.13" "$lt/libcublasLt.so.13"
    if [ "$mode" != host ]; then
        driver=${CUDA_NATIVE_DRIVER_LIBRARY:-$sdk/lib64/libcuda.so.1}
        ld_path="$ld_path:$sdk/lib64"
        set -- "$@" -DTRMM_TEST_DEVICE -Wl,-E "$sdk/lib64/libcudart.so.13"
    fi
    "$CXX" -std=c++20 -Wall -Wextra -Werror "-DTRMM_ENTRY=$api" \
        -isystem "$sdkinc" "$root/tests/libcublas/trmm_test.cc" "$@" -o "$bin"
    case $mode in
    host)
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=host "$bin"
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=device "$bin" unavailable
        ;;
    fake)
        trace="$work/$api.trace"
        if ! LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
            CUDA_NATIVE_BACKEND=fake "$bin" fake; then
            preserve_trace 'test failure'
            exit 1
        fi
        expected=$(LD_LIBRARY_PATH="$ld_path" "$bin" --launch-count)
        if ! awk -v api="$api" -v expected="$expected" '
            /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
            END {
                printf "%s fake launches: %d accepted, %d refused (expected %d accepted, 1 refused)\n",
                    api, accepted, refused, expected;
                exit !(accepted == expected && refused == 1)
            }' "$trace"; then
            preserve_trace 'launch mismatch'
            exit 1
        fi
        ;;
    device)
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=nvrm "$bin"
        ;;
    esac
    printf 'ok   %s (%s)\n' "$api" "$mode"
}

run_case cublasStrmm -DTEST_FLOAT
run_case cublasDtrmm -DTEST_DOUBLE
run_case cublasCtrmm -DTEST_COMPLEX
run_case cublasZtrmm -DTEST_COMPLEX_DOUBLE
