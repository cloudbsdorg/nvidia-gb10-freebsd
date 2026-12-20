#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
suite=${2:-all}
case "$mode" in
host) sdk=; provider=host ;;
fake) sdk=${CUDA_NATIVE_SDK:?set the native SDK}; provider=fake ;;
device) sdk=${CUDA_NATIVE_SDK:?set the native SDK}; provider=nvrm ;;
*) echo 'unknown reduction test backend' >&2; exit 2 ;;
esac
supported_groups='absolute dot-norm complex-dot complex-norm complex-amax real-amin complex-amin complex-asum'
groups=
if [ "$suite" = all ]; then
    groups=$supported_groups
else
    for group in $supported_groups; do
        if [ "$suite" = "$group" ]; then
            groups=$group
            break
        fi
    done
fi
if [ -z "$groups" ]; then
    printf 'unknown reduction test group "%s". Valid groups: all %s\n' \
        "$suite" "$supported_groups" >&2
    exit 2
fi
work=$(mktemp -d "$TMPDIR/cublas-reductions.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
blas="$work/blas"
lt="$work/lt"
sdkinc="$root/lib/cuda-native/sdk/include"
mkdir "$lt" "$blas"

if [ "$mode" = fake ]; then
    helper="$work/nvptx-compile"
    printf '%s\n' '#!/bin/sh' 'case "$1" in' \
        '--help) echo "usage: nvptx-compile --sm N"; exit 0 ;;' \
        'esac' 'cat >/dev/null' 'cat "$GOLDEN_IMG"' > "$helper"
    chmod 755 "$helper"
    export CUDA_NATIVE_PTX_COMPILER="$helper"
    export GOLDEN_IMG="$root/tests/data/ptxas/vector_add.sm120.nvptximg"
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
for group in $groups; do
    operation_flag=
    refused_expected=any
    case "$group" in
    absolute)
        source="$root/tests/libcublas/vector_reduce_host_test.c"
        if [ "$mode" != host ]; then
            source="$root/tests/libcublas/vector_reduce_device_test.c"
        fi
        # Two operations in both modes, plus two empty device results.
        launches=6
        ;;
    complex-dot)
        source="$root/tests/libcublas/vector_complex_dot_test.c"
        # Four nonempty cases in each mode and one empty device result per operation.
        launches=18
        ;;
    complex-amax|real-amin|complex-amin|complex-asum)
        source="$root/tests/libcublas/vector_absolute_test.c"
        case "$group" in
        complex-amax) operation_flag=-DVECTOR_ABS_COMPLEX_MAX ;;
        real-amin) operation_flag=-DVECTOR_ABS_REAL_MIN ;;
        complex-amin) operation_flag=-DVECTOR_ABS_COMPLEX_MIN ;;
        complex-asum) operation_flag=-DVECTOR_ABS_COMPLEX_SUM ;;
        esac
        # Three nonempty cases in both modes and four empty device results.
        launches=10
        refused_expected=2
        ;;
    complex-norm)
        source="$root/tests/libcublas/vector_complex_norm_test.c"
        # Four nonempty cases in both modes and three empty device results.
        launches=11
        refused_expected=2
        ;;
    dot-norm)
        source="$root/tests/libcublas/vector_dot_norm_test.c"
        # Seven nonempty cases in both modes, plus two empty device results.
        launches=16
        ;;
    *) printf 'unsupported reduction test group "%s"\n' "$group" >&2; exit 2 ;;
    esac

    extra_flags=
    if [ "$group" != absolute ] && [ "$mode" != host ]; then
        extra_flags=-DVECTOR_DOT_DEVICE
    fi
    for precision in single double; do
        define=-UVECTOR_TEST_DOUBLE
        [ "$precision" != double ] || define=-DVECTOR_TEST_DOUBLE
        bin="$work/reduce-$group-$precision"
        cc -std=c11 -Wall -Wextra -Werror "$define" ${extra_flags:+"$extra_flags"} \
            ${operation_flag:+"$operation_flag"} \
            -I"$sdkinc" "$source" "$@" -lm -o "$bin"
        case "$mode" in
        host)
            LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=host "$bin"
            ;;
        fake)
            trace="$work/$group-$precision.trace"
            : > "$trace"
            LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
                CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
                CUDA_NATIVE_BACKEND=fake "$bin" invalid
            if rg -q '"event":"launch"' "$trace"; then
                echo "rejected $group $precision reduction submitted a launch" >&2
                exit 1
            fi
            : > "$trace"
            LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
                CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
                CUDA_NATIVE_BACKEND=fake "$bin" fake
            awk -v expected="$launches" -v failures="$refused_expected" '
                /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
                END {
                    printf "%d launches accepted (expected %d)\n", accepted, expected;
                    exit !(accepted == expected && (failures == "any" || refused == failures))
                }' "$trace"
            ;;
        device)
            LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
                CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND="$provider" "$bin"
            ;;
        esac
        printf 'ok   %s %s reductions (%s)\n' "$precision" "$group" "$mode"
    done
done
