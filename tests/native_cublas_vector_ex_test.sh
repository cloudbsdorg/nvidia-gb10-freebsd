#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Run through the build guard. Fake mode accepts a PTX-only SDK.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
if [ "$#" -ne 0 ]; then shift; fi
case $mode in
host) sdk= ;;
fake|device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK} ;;
*) printf 'usage: %s [host|fake|device] [axpy|dot|dotc|nrm2|scal ...]\n' "$0" >&2; exit 2 ;;
esac
[ "$#" -ne 0 ] || set -- axpy dot dotc nrm2 scal
work=$(mktemp -d "$TMPDIR/cublas-vector-ex.XXXXXXXX")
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

if [ "$mode" != host ]; then
    export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$sdk/lib64"
    export CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1"
    export CUBLAS_NATIVE_BACKEND=device
    c++ -std=c++20 -Wall -Wextra -Werror -isystem "$inc" "$fixtures/vector_ex_device_test.cc" \
        "$work/blas/libcublas.so.13" "$sdk/lib64/libcudart.so.13" \
        -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -Wl,-rpath,"$sdk/lib64" \
        -o "$work/vector-ex-device"
fi

for operation do
    case $operation in
    axpy) define=TEST_AXPY; name=cublasAxpyEx ;;
    dot) define=TEST_DOT; name=cublasDotEx ;;
    dotc) define=TEST_DOTC; name=cublasDotcEx ;;
    nrm2) define=TEST_NRM2; name=cublasNrm2Ex ;;
    scal) define=TEST_SCAL; name=cublasScalEx ;;
    *) printf 'unknown vector operation: %s\n' "$operation" >&2; exit 2 ;;
    esac
    case $mode in
    host)
        c++ -std=c++20 -Wall -Wextra -Werror -D"$define" -isystem "$inc" \
            "$fixtures/vector_ex_test.cc" "$work/blas/libcublas.so.13" \
            -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -lm -o "$work/vector-ex"
        CUBLAS_NATIVE_BACKEND=host "$work/vector-ex"
        printf 'ok   %s all six host tuples\n' "$name"
        ;;
    device)
        CUDA_NATIVE_BACKEND=nvrm "$work/vector-ex-device" "$operation"
        ;;
    fake)
        trace="$work/$operation.trace"
        CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_STUB_TRACE="$trace" \
            "$work/vector-ex-device" "$operation" fake
        tuples=6
        pointer_modes=2
        awk -v name="$name" -v expected="$((tuples * pointer_modes))" '
            /"event":"launch"/ { count++; if (/"status":0/) accepted++ }
            END {
                printf "%s accepted %d fake launches (expected %d)\n",
                    name, accepted, expected
                exit !(accepted == expected && count <= expected + 1)
            }' "$trace"
        ;;
    esac
done
