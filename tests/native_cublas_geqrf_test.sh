#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
: "${CXX:=c++}"
mode=${1:-host}
case "$mode" in
host) sdk=; provider=host ;;
fake) sdk=${CUDA_NATIVE_SDK:?set the native SDK}; provider=fake ;;
device) sdk=${CUDA_NATIVE_SDK:?set the native SDK}; provider=nvrm ;;
*) echo 'usage: native_cublas_geqrf_test.sh [host|fake|device]' >&2; exit 2 ;;
esac
work=$(mktemp -d "$TMPDIR/cublas-geqrf.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
blas="$work/blas"
lt="$work/lt"
sdkinc="$root/lib/cuda-native/sdk/include"
mkdir "$lt" "$blas"

env MAKEOBJDIR="$lt" make -C "$root/lib/libcublas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$blas" LT_OBJ="$lt" make -C "$root/lib/libcublas" -j4 all \
    CUDA_NATIVE_SDK="$sdk"

if [ "$mode" = host ] && readelf -d "$blas/libcublas.so.13" |
    grep -q 'Shared library: \[libm\.so\.'; then
    echo 'host GEQRF introduced a libm dependency' >&2
    exit 1
fi

ld_path="$blas:$lt"
source="$root/tests/libcublas/qr_test.cc"
set -- "$blas/libcublas.so.13" "$lt/libcublasLt.so.13" \
    -Wl,-rpath,"$blas" -Wl,-rpath,"$lt"
if [ "$mode" != host ]; then
    driver="${CUDA_NATIVE_DRIVER_LIBRARY:-$sdk/lib64/libcuda.so.1}"
    ld_path="$ld_path:$sdk/lib64"
    source="$root/tests/libcublas/qr_device_test.cc"
    set -- "$@" "$sdk/lib64/libcudart.so.13" -Wl,-rpath,"$sdk/lib64"
fi
for precision in FLOAT DOUBLE COMPLEX COMPLEX_DOUBLE; do
    bin="$work/geqrf-$precision"
    "$CXX" -std=c++20 -Wall -Wextra -Werror -D"TEST_$precision" \
        -isystem "$sdkinc" "$source" "$@" -o "$bin"
    case "$mode" in
    host)
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=host "$bin"
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=device "$bin" unavailable
        ;;
    fake)
        trace="$work/$precision.trace"
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
            CUDA_NATIVE_BACKEND=fake "$bin" fake
        awk -v accepted_wanted=1 -v refused_wanted=1 '
            /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
            END {
                printf "GEQRF launches: %d accepted, %d refused\n", accepted, refused;
                exit !(accepted == accepted_wanted && refused == refused_wanted)
            }' "$trace"
        ;;
    device)
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND="$provider" "$bin"
        ;;
    esac
    printf 'ok   %s batched GEQRF (%s)\n' "$precision" "$mode"
done
