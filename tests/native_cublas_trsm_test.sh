#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Run through landctl build-guard with the assigned scratch directory.

set -eu
mode=${1:-host}
group=${2:-scalar}
usage()
{
    printf 'usage: %s [host|fake|device] [scalar|batched|trsv|trmv]\n' "$0" >&2
    exit 2
}

[ "$#" -le 2 ] || usage
case $mode in
host|fake|device) ;;
*) usage ;;
esac
operation=TRSM
host_fixture=trsm_test.cc
case $group in
scalar)
    types='FLOAT DOUBLE COMPLEX COMPLEX_DOUBLE'
    fixture=trsm_device_test.cc
    accepted=3
    set --
    ;;
batched)
    types='DOUBLE COMPLEX COMPLEX_DOUBLE'
    fixture=trsm_batched_device_test.cc
    accepted=4
    set -- -DTEST_BATCH
    ;;
trsv|trmv)
    types='FLOAT DOUBLE COMPLEX COMPLEX_DOUBLE'
    operation=TRSV
    fixture=triangular_vector_test.cc
    host_fixture=$fixture
    accepted=4
    set --
    if [ "$group" = trmv ]; then
        operation=TRMV
        accepted=6
        set -- -DTEST_TRMV
    fi
    if [ "$mode" != host ]; then
        set -- "$@" -DTEST_TRIANGULAR_VECTOR_DEVICE
    fi
    ;;
*) usage ;;
esac

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $mode in
host) sdk= ;;
fake)
    sdk=${CUDA_NATIVE_SDK:-"$TMPDIR/step-05-sdk/sdk-ptx-only"}
    provider=fake
    refused=1
    ;;
device)
    sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK to the built native SDK}
    provider=nvrm
    ;;
esac
if [ "$mode" = host ]; then
    fixture=$host_fixture
fi

work=$(mktemp -d "$TMPDIR/cublas-trsm.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
blas="$root/lib/libcublas"
inc="$root/lib/cuda-native/sdk/include"
fixtures="$root/tests/libcublas"
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all CUDA_NATIVE_SDK="$sdk"
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$sdk"

# The factor of a solve on the host: the value of the operation, as the two
# doubles a kernel takes.
cc -std=c11 -Wall -Wextra -Werror -I"$blas" -I"$inc" \
    "$fixtures/trsm_alpha_test.c" -o "$work/alpha"
c++ -std=c++20 -Wall -Wextra -Werror -Wno-ignored-attributes -I"$blas" -isystem "$inc" \
    "$fixtures/device_scalar_test.cc" -o "$work/device-scalars"
"$work/alpha" && "$work/device-scalars" || {
    echo "FAIL: scalar factor arithmetic" >&2
    exit 1
}
printf 'ok   scalar factor arithmetic\n'

for type in $types; do
    if [ "$mode" = host ]; then
        c++ -std=c++20 -Wall -Wextra -Werror -D"TEST_$type" "$@" -isystem "$inc" \
            "$fixtures/$fixture" "$work/blas/libcublas.so.13" \
            "$work/lt/libcublasLt.so.13" -Wl,-rpath,"$work/blas" \
            -Wl,-rpath,"$work/lt" -o "$work/trsm"
        env LD_LIBRARY_PATH="$work/blas:$work/lt" CUBLAS_NATIVE_BACKEND=host \
            "$work/trsm"
        env LD_LIBRARY_PATH="$work/blas:$work/lt" CUBLAS_NATIVE_BACKEND=device \
            "$work/trsm" unavailable
        printf 'ok   %s %s host arithmetic and optional device support\n' "$operation" "$type"
        continue
    fi
    c++ -std=c++20 -Wall -Wextra -Werror -D"TEST_$type" "$@" -isystem "$inc" \
        "$fixtures/$fixture" "$work/blas/libcublas.so.13" \
        "$work/lt/libcublasLt.so.13" "$sdk/lib64/libcudart.so.13" \
        "$sdk/lib64/libcuda.so.1" \
        -Wl,-rpath,"$work/blas" -Wl,-rpath,"$work/lt" -Wl,-rpath,"$sdk/lib64" \
        -o "$work/trsm"
    trace="$work/trsm-$type.trace"
    env LD_LIBRARY_PATH="$work/blas:$work/lt:$sdk/lib64" \
        CUDA_NATIVE_DRIVER_LIBRARY="$sdk/lib64/libcuda.so.1" \
        CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND="$provider" \
        CUDA_NATIVE_STUB_TRACE="$trace" "$work/trsm" "$mode"
    if [ "$mode" = device ]; then
        printf 'ok   %s %s device arithmetic\n' "$operation" "$type"
        continue
    fi
    expected=$accepted
    if [ "$group:$mode:$type" = scalar:fake:DOUBLE ]; then
        expected=$((expected + 1))
    fi
    if ! awk -v operation="$operation" -v expected_ok="$expected" -v expected_refused="$refused" \
        '/"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
        END {
            printf "%s launches: %d accepted, %d refused\n", operation, accepted, refused
            exit !(accepted == expected_ok && refused == expected_refused)
        }' "$trace"; then
        printf '%s %s expected %d accepted and %d refused launches. Trace follows.\n' \
            "$operation" "$type" "$expected" "$refused" >&2
        cat "$trace" >&2
        exit 1
    fi
    printf 'ok   %s %s %s\n' "$operation" "$type" "$mode"
done
