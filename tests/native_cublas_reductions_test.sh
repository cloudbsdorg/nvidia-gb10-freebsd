#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
case "$mode" in
host) sdk=; provider=host ;;
fake) sdk=${CUDA_NATIVE_SDK:?set the native SDK}; provider=fake ;;
device) sdk=${CUDA_NATIVE_SDK:?set the native SDK}; provider=nvrm ;;
*) echo 'usage: native_cublas_reductions_test.sh [host|fake|device]' >&2; exit 2 ;;
esac
work=$(mktemp -d "$TMPDIR/cublas-reductions.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
blas="$work/blas"
lt="$work/lt"
sdkinc="$root/lib/cuda-native/sdk/include"
source="$root/tests/libcublas/vector_reduce_${mode}_test.c"
mkdir "$lt" "$blas"

if [ "$mode" = fake ]; then
    helper="$work/nvptx-compile"
    printf '%s\n' '#!/bin/sh' 'case "$1" in' \
        '--help) echo "usage: nvptx-compile --sm N"; exit 0 ;;' \
        'esac' 'cat >/dev/null' 'cat "$GOLDEN_IMG"' > "$helper"
    chmod 755 "$helper"
    export CUDA_NATIVE_PTX_COMPILER="$helper"
    export GOLDEN_IMG="$root/tests/data/ptxas/vector_add.sm120.nvptximg"
    source="$root/tests/libcublas/vector_reduce_device_test.c"
fi
env MAKEOBJDIR="$lt" make -C "$root/lib/libcublas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$blas" LT_OBJ="$lt" make -C "$root/lib/libcublas" -j4 all \
    CUDA_NATIVE_SDK="$sdk"

ld_path="$blas:$lt"
set -- "$blas/libcublas.so.13" "$lt/libcublasLt.so.13" \
    -Wl,-rpath,"$blas" -Wl,-rpath,"$lt"
if [ "$mode" != host ]; then
    driver="${CUDA_NATIVE_DRIVER_LIBRARY:-$sdk/lib64/libcuda.so.1}"
    ld_path="$ld_path:$sdk/lib64"
    set -- "$@" "$sdk/lib64/libcudart.so.13" -Wl,-rpath,"$sdk/lib64"
fi
for precision in single double; do
    define=-UVECTOR_TEST_DOUBLE
    [ "$precision" != double ] || define=-DVECTOR_TEST_DOUBLE
    bin="$work/reduce-$precision"
    cc -std=c11 -Wall -Wextra -Werror "$define" -I"$sdkinc" "$source" "$@" -o "$bin"
    case "$mode" in
    host)
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=host "$bin"
        ;;
    fake)
        trace="$work/$precision.trace"
        : > "$trace"
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
            CUDA_NATIVE_BACKEND=fake "$bin" invalid
        if rg -q '"event":"launch"' "$trace"; then
            echo "rejected $precision reduction submitted a launch" >&2
            exit 1
        fi
        : > "$trace"
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
            CUDA_NATIVE_BACKEND=fake "$bin" fake
        normal_launches=4
        zero_launches=2
        awk -v expected="$((normal_launches + zero_launches))" '
            /"event":"launch"/ && /"status":0/ { accepted++ }
            END {
                printf "%d launches accepted (expected %d)\n", accepted, expected;
                exit !(accepted == expected)
            }' "$trace"
        ;;
    device)
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND="$provider" "$bin"
        ;;
    esac
    printf 'ok   %s absolute reductions (%s)\n' "$precision" "$mode"
done
