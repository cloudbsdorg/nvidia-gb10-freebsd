#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Use the native CUDA SDK for fake or device GEMV verification.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
group=${1:-scalar}
mode=${2:-host}
case $group in
scalar)
    entries='cublasSgemv_v2 cublasDgemv_v2 cublasCgemv_v2'
    expected_ok=3
    expected_failed=1
    set --
    ;;
zgemv)
    entries='cublasZgemv_v2'
    expected_ok=1
    expected_failed=1
    set -- -DGEMV_TEST_COMPLEX_DOUBLE
    ;;
batch)
    entries='cublasSgemvBatched cublasSgemvStridedBatched'
    expected_ok=4
    expected_failed=0
    set -- -DGEMV_TEST_BATCH
    ;;
*) printf 'unknown GEMV group: %s\n' "$group" >&2; exit 2 ;;
esac
case $mode in
host) sdk= ;;
fake|device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK for device GEMV} ;;
*) printf 'unknown GEMV mode: %s\n' "$mode" >&2; exit 2 ;;
esac

work=$(mktemp -d "$TMPDIR/cublas-gemv.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
inc="$root/lib/cuda-native/sdk/include"
mkdir "$work/lt" "$work/blas"
env MAKEOBJDIR="$work/lt" make -C "$root/lib/libcublas/lt" -j4 all \
    CUDA_NATIVE_SDK=
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$root/lib/libcublas" -j4 all CUDA_NATIVE_SDK="$sdk"

if [ "$mode" = host ]; then
    cc -std=gnu11 -Wall -Wextra -Werror -I"$inc" \
        "$root/tests/libcublas/gemv_test.c" -Wl,-rpath,"$work/blas" \
        -Wl,-rpath,"$work/lt" -o "$work/gemv"
    for entry in $entries; do
        env LD_LIBRARY_PATH="$work/blas:$work/lt" CUBLAS_NATIVE_BACKEND=host \
            "$work/gemv" "$work/blas/libcublas.so.13" "$entry"
    done
    exit
fi

cc -std=gnu11 -Wall -Wextra -Werror "$@" -I"$inc" \
    "$root/tests/libcublas/gemv_device_test.c" "$work/blas/libcublas.so.13" \
    "$work/lt/libcublasLt.so.13" "$sdk/lib64/libcudart.so.13" \
    -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -Wl,-rpath,"$sdk/lib64" \
    -o "$work/gemv"
provider=fake
if [ "$mode" = device ]; then
    provider=nvrm
fi
env LD_LIBRARY_PATH="$work/blas:$work/lt:$sdk/lib64" \
    CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1" \
    CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND="$provider" \
    CUDA_NATIVE_STUB_TRACE="$work/trace" "$work/gemv" "$mode"
if [ "$mode" = device ]; then
    printf 'ok   %s GEMV device arithmetic\n' "$group"
    exit
fi
awk -v expected_ok="$expected_ok" -v expected_failed="$expected_failed" \
    '/"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
    END {
        printf "GEMV backend trace: %d accepted, %d refused\n", accepted, refused
        exit !(accepted == expected_ok && refused == expected_failed)
    }' "$work/trace"
