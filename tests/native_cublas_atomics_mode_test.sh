#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned writable scratch directory}"
work=$(mktemp -d "$TMPDIR/cublas-atomics-mode.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
blas="$root/lib/libcublas"
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK=
cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/atomics_mode_test.c" "$work/blas/libcublas.so.13" \
    -o "$work/atomics-mode"
export LD_LIBRARY_PATH="$work/blas:$work/lt"
for backend in host device; do
    CUBLAS_NATIVE_BACKEND="$backend" "$work/atomics-mode"
    printf 'ok   handle atomics mode with %s backend selected\n' "$backend"
done
