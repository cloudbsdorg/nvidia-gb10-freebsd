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
*) printf 'usage: %s [host|fake|device] [axpy|copy|scal ...]\n' "$0" >&2; exit 2 ;;
esac
[ "$#" -ne 0 ] || set -- axpy copy scal
for operation do
    case $operation in
    axpy|copy|scal) ;;
    *) printf 'unknown vector operation: %s\n' "$operation" >&2; exit 2 ;;
    esac
done
work=$(mktemp -d "$TMPDIR/cublas-vector-update.XXXXXXXX")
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
fixture="$fixtures/vector_update_test.c"
if [ "$mode" != host ]; then
    fixture="$fixtures/vector_update_device_test.c"
    export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$sdk/lib64"
    export CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1"
fi

for precision in single double; do
    case $precision in
    single) define=-UVECTOR_TEST_DOUBLE ;;
    double) define=-DVECTOR_TEST_DOUBLE ;;
    esac
    exe="$work/vector-$precision"
    case $mode in
    host)
        cc -std=c11 -Wall -Wextra -Werror "$define" -I"$inc" "$fixture" \
            "$work/blas/libcublas.so.13" -Wl,-rpath,"$work/blas" \
            -Wl,-rpath,"$work/lt" -o "$exe"
        ;;
    *)
        cc -std=c11 -Wall -Wextra -Werror "$define" -I"$inc" "$fixture" \
            "$work/blas/libcublas.so.13" "$sdk/lib64/libcudart.so.13" \
            -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" \
            -Wl,-rpath,"$sdk/lib64" -o "$exe"
        ;;
    esac
    for operation do
        case $mode in
        host) CUBLAS_NATIVE_BACKEND=host "$exe" "$operation" ;;
        device)
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=nvrm \
                "$exe" "$operation"
            ;;
        fake)
            trace="$work/$precision-$operation.trace"
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=fake \
                CUDA_NATIVE_STUB_TRACE="$trace" "$exe" "$operation" fake
            case $operation in
            axpy|scal) expected=2 ;;
            copy) expected=1 ;;
            esac
            awk -v expected="$expected" '
                /"event":"launch"/ { count++; if (/"status":0/) accepted++ }
                END {
                    printf "%d launches accepted (expected %d)\n", accepted, expected
                    exit !(accepted == expected && count <= expected + 1)
                }' "$trace"
            ;;
        esac
    done
done
