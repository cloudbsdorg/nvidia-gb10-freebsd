#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mode=${1:-host}
sdk=${CUDA_NATIVE_SDK:-}
case "$mode" in
host) build_sdk= provider= ;;
fake) build_sdk=${sdk:?set CUDA_NATIVE_SDK for fake mode} provider=fake ;;
device) build_sdk=${sdk:?set CUDA_NATIVE_SDK for device mode} provider=nvrm ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac

work=$(mktemp -d "${TMPDIR:?}/cublas-gemm-ex-precision.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
if [ -z "$sdk" ]; then
    sdk=$work/sdk
    sh "$root/lib/cuda-native/mklibs.sh" "$work/libs"
    CUDA_NATIVE_LIBDIR=$work/libs sh "$root/lib/cuda-native/mksdk.sh" "$sdk"
fi
mkdir "$work/lt" "$work/blas"
blas=$root/lib/libcublas
inc=$root/lib/cuda-native/sdk/include
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all CUDA_NATIVE_SDK="$build_sdk"
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$build_sdk"
for fixture in gemm_ex_precision_test gemm_ex_int8_test; do
    cc -std=c11 -Wall -Wextra -Werror -I"$inc" \
        "$root/tests/libcublas/$fixture.c" \
        "$work/blas/libcublas.so.13" "$sdk/lib64/libcudart.so.13" \
        -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -Wl,-rpath,"$sdk/lib64" \
        -o "$work/$fixture"
done
export LD_LIBRARY_PATH="$work/blas:$work/lt:$sdk/lib64"
export CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1"
export CUDA_NATIVE_BACKEND="$provider"
CUBLAS_NATIVE_BACKEND=$mode
if [ "$mode" = fake ]; then
    CUBLAS_NATIVE_BACKEND=device
fi
export CUBLAS_NATIVE_BACKEND
failed=0
for tuple in double complex int8; do
    case "$tuple" in
    int8) set -- "$work/gemm_ex_int8_test" "$mode" ;;
    *) set -- "$work/gemm_ex_precision_test" "$tuple" "$mode" ;;
    esac
    if CUDA_NATIVE_STUB_TRACE="$work/$tuple.trace" "$@"; then
        printf 'ok   %s GemmEx %s\n' "$tuple" "$mode"
    else
        printf 'FAIL %s GemmEx %s\n' "$tuple" "$mode" >&2
        failed=1
    fi
done
if [ "$mode" = fake ] && [ "$failed" -eq 0 ]; then
    for tuple in double complex int8; do
        case "$tuple" in
        int8) forms=1 ;;
        *) forms=3 ;;
        esac
        awk -v expected="$forms" -v tuple="$tuple" '
            /"event":"launch"/ { count++; if (/"status":0/) accepted++ }
            END {
                printf "%s GemmEx fake launches accepted %d of %d (expected %d)\n",
                    tuple, accepted, count, expected
                exit !(count == expected && accepted == expected)
            }' "$work/$tuple.trace"
    done
fi
exit "$failed"
