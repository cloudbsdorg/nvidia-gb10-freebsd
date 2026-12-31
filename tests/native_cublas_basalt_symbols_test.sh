#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# basalt opens libcublasLt.so.13, then libcublas.so.13, and resolves 23 functions from the built libraries.

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
work=$(mktemp -d "$TMPDIR/cublas-basalt-symbols.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
env MAKEOBJDIR="$work/lt" make -C "$root/lib/libcublas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" make -C "$root/lib/libcublas" -j4 all CUDA_NATIVE_SDK=
cc -std=c11 -Wall -Wextra -Werror "$root/tests/libcublas/basalt_symbols_test.c" -o "$work/basalt_symbols" -ldl
"$work/basalt_symbols" "$work/lt/libcublasLt.so.13" "$work/blas/libcublas.so.13"
# the test sees a missing name: a 24th name that no library has fails it, and names it
if "$work/basalt_symbols" "$work/lt/libcublasLt.so.13" "$work/blas/libcublas.so.13" cublasNoSuchFunction_v2 \
    >"$work/missing.out" 2>&1; then
    echo "not ok - a missing function was not seen" >&2
    exit 1
fi
grep -q 'cublasNoSuchFunction_v2 does not resolve' "$work/missing.out"
printf 'ok   basalt resolves its 23 functions from the built libraries, and a missing one is seen\n'
# the calls basalt makes, on the host backend, with the types it uses: red while a case is a gap
cc -std=gnu11 -Wall -Wextra -Werror -O1 -I"$root/lib/cuda-native/sdk/include" "$root/tests/libcublas/basalt_calls_test.c" \
    -o "$work/basalt_calls" "$work/lt/libcublasLt.so.13" "$work/blas/libcublas.so.13" -ldl -lm \
    -Wl,-rpath,"$work/blas":"$work/lt"
CUBLAS_NATIVE_BACKEND=host "$work/basalt_calls" "$work/lt/libcublasLt.so.13" "$work/blas/libcublas.so.13"
