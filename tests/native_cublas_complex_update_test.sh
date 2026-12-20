#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
blas=$root/lib/libcublas
inc=$root/lib/cuda-native/sdk/include
mode=${1:-host}
case $mode in
host) sdk= ;;
fake|device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK for device checks} ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac
work=$(mktemp -d "${TMPDIR:?}/cublas-complex-update.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$sdk"
export LD_LIBRARY_PATH="$work/blas:$work/lt"

if [ "$mode" = host ]; then
    export CUBLAS_NATIVE_BACKEND=host
    set --
else
    export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$sdk/lib64"
    export CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1"
    export CUBLAS_NATIVE_BACKEND=device
    export CUDA_NATIVE_BACKEND=nvrm
    [ "$mode" != fake ] || export CUDA_NATIVE_BACKEND=fake
    set -- -DVECTOR_COMPLEX_DEVICE "$sdk/lib64/libcudart.so.13" -Wl,-rpath,"$sdk/lib64"
fi
for precision in COMPLEX COMPLEX_DOUBLE; do
    c++ -std=c++20 -Wall -Wextra -Werror -D"TEST_$precision" -isystem "$inc" \
        "$root/tests/libcublas/vector_complex_update_test.cc" \
        "$work/blas/libcublas.so.13" "$@" -Wl,-rpath,"$work/blas" \
        -Wl,-rpath,"$work/lt" -o "$work/update"
    trace="$work/$precision.trace"
    CUDA_NATIVE_STUB_TRACE="$trace" "$work/update" "$mode"
    if [ "$mode" = fake ]; then
        accepted_launches=5
        refused_launches=3
        awk -v accepted_expected="$accepted_launches" -v refused_expected="$refused_launches" '
            /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
            END {
                printf "Complex updates: %d accepted, %d refused\n", accepted, refused
                exit !(accepted == accepted_expected && refused == refused_expected)
            }' "$trace"
    fi
    printf 'ok   %s complex updates %s\n' "$precision" "$mode"
done
