#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Link the installed SDK declarations against the native libraries.

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
work=$(mktemp -d "$TMPDIR/cublas-startup.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

libdir=$root/lib/libcublas
mkdir "$work/lt" "$work/blas"
env MAKEOBJDIR="$work/lt" make -C "$libdir/lt" -j4 all
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" make -C "$libdir" -j4 all
# These queries must work with libcublasLt versions predating the new exports.
nm -u "$work/blas/libcublas.so.13" > "$work/blas-imports"
if grep -E 'cublasLtGet(Status(Name|String)|CudartVersion|Property)' "$work/blas-imports"; then
    echo "Classic cuBLAS queries import new cuBLASLt symbols" >&2
    import_status=1
else
    import_status=0
fi
for fixture in startup pointer_mode query; do
    cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
        "$root/tests/libcublas/${fixture}_test.c" "$work/blas/libcublas.so.13" \
        "$work/lt/libcublasLt.so.13" -o "$work/$fixture"
    LD_LIBRARY_PATH="$work/blas:$work/lt" CUBLAS_NATIVE_BACKEND=host "$work/$fixture"
done
exit "$import_status"
