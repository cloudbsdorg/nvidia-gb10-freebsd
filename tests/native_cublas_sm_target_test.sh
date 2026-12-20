#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mode=${1:-host}
case "$mode" in
host) sdk= ;;
fake|device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK to the built native SDK} ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac

work=$(mktemp -d "${TMPDIR:?}/cublas-sm-target.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
blas=$root/lib/libcublas
inc=$root/lib/cuda-native/sdk/include
fixture=$root/tests/libcublas/sm_target_test.c
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$sdk"

export LD_LIBRARY_PATH="$work/blas:$work/lt"
set -- -std=c11 -Wall -Wextra -Werror -I"$inc" "$fixture" \
    "$work/blas/libcublas.so.13" -Wl,-rpath,"$work/blas" \
    -Wl,-rpath,"$work/lt" -o "$work/sm-target"
if [ "$mode" = host ]; then
    cc "$@"
    CUBLAS_NATIVE_BACKEND=host "$work/sm-target"
    CUBLAS_NATIVE_BACKEND=device "$work/sm-target"
    printf 'ok   SM target defaults and refusals without native kernels\n'
    exit
fi

export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$sdk/lib64"
export CUBLAS_NATIVE_BACKEND=device
export CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1"
cc "$@" -DSM_TARGET_DEVICE "$sdk/lib64/libcudart.so.13" -ldl
if [ "$mode" = fake ]; then
    for profile in gb206 gb10; do
        CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profile" \
            "$work/sm-target" fake
        printf 'ok   SM target limit, GEMM grid budget and reset (%s)\n' "$profile"
    done
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=invalid-profile \
        "$work/sm-target" unavailable
    printf 'ok   missing CUDA device leaves the SM target unchanged\n'
else
    CUDA_NATIVE_BACKEND=nvrm "$work/sm-target" device
    printf 'ok   SM target limit, GEMM grid budget, reset and device arithmetic\n'
fi
