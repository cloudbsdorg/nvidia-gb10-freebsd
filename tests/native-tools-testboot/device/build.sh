#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Run from the repository root with the staged native libraries in PAYLOAD.
# A tree with a change that is not committed, or a file that is not tracked, under the sources of the programs is refused
# (build-guard.sh): a run of programs that the repository cannot show is no evidence.  The full commit and the SHA-256 of every
# program, of the manifest and of the libraries go to $PAYLOAD/device-build.tsv, which the kit stages and its row device-cuda-rows
# copies into the results of the run.
set -eu
p=${PAYLOAD:?set PAYLOAD to the absolute staging directory}
source_dir=$PWD/tests/native-tools-testboot/device
sh "$source_dir/build-guard.sh" check "$PWD"
inc=$PWD/lib/cuda-native/sdk/include
fixtures=$PWD/tests/libcublas
build() {
    name=$1
    src=$2
    shift 2
    case $src in
    *.cc) set -- /usr/bin/c++ -std=c++20 "$@" ;;
    *) set -- /usr/bin/cc -std=gnu11 "$@" ;;
    esac
    "$@" -Wall -Wextra -Werror -isystem "$inc" "$src" "$p/libcublas.so.13" "$p/libcublasLt.so.13" "$p/libcudart.so.13" "$p/libcuda.so.1" -lm -o "$p/device_$name"
}
build driver "$source_dir/device_driver.c"
build runtime "$source_dir/device_runtime.c"
cd "$fixtures"
for f in dgemm cgemm gemv; do build "$f" "${f}_device_test.c"; done
build gemv_batch gemv_device_test.c -DGEMV_TEST_BATCH
build hgemm hgemm_test.c -DTEST_HGEMM_DEVICE
build grouped grouped_gemm_device_test.c
build vector_ex vector_ex_device_test.cc
build fp4 lt_fp4_test.c -DTEST_FP4_DEVICE
build fp8 lt_fp8_device_test.c
build fast fast_precision_test.c -DFAST_PRECISION_DEVICE
for t in s d c; do
    case $t in s) def=-DTEST_FLOAT ;; d) def=-DTEST_DOUBLE ;; c) def=-DTEST_COMPLEX ;; esac
    for op in getrf getrs trsm; do build "${op}_$t" "${op}_device_test.cc" "$def"; done
    if [ "$t" != s ]; then build "trsm_batch_$t" trsm_batched_device_test.cc "$def" -DTEST_BATCH; fi
    if [ "$t" != c ]; then
        def=-UVECTOR_TEST_DOUBLE
        if [ "$t" = d ]; then def=-DVECTOR_TEST_DOUBLE; fi
        build "update_$t" vector_update_device_test.c "$def"
        build "reduce_$t" vector_reduce_device_test.c "$def"
        build "dot_$t" vector_dot_norm_test.c "$def" -DVECTOR_DOT_DEVICE
    fi
done
build startup "$source_dir/device_startup.c"
build sgemm "$source_dir/device_sgemm.c" -I.
build ptx "$source_dir/device_ptx.c"
build math "$source_dir/device_math.c" "$source_dir/device_math_warp.c" "$source_dir/device_math_scalar.c" "$source_dir/device_math_coherence.c" -pthread
build occupancy "$source_dir/device_occupancy.cc"
build occupancy_blocks "$source_dir/occupancy_blocks.c"
build directives "$source_dir/device_directives.c"
cp "$source_dir/device-cuda-rows.txt" "$p/"
sh "$source_dir/build-guard.sh" record "$PWD" "$p" "$p/device-build.tsv"
