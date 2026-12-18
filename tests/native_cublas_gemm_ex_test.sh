#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Verify the three GEMM Ex entry points used by llama.cpp. With no GPU,
# run the native library against the conformance checker's host oracle.

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
work=$(mktemp -d "$TMPDIR/cublas-gemm-ex.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

entries='cublasGemmEx cublasGemmBatchedEx cublasGemmStridedBatchedEx'
libdir=$root/lib/libcublas
if [ ! -f "$libdir/Makefile" ]; then
	for entry in $entries; do
		printf 'FAIL %s: the native libcublas build is missing\n' "$entry" >&2
	done
	exit 1
fi

mkdir "$work/lt" "$work/blas" "$work/conf"
env MAKEOBJDIR="$work/lt" make -C "$libdir/lt" -j4 all
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" make -C "$libdir" -j4 all
env MAKEOBJDIR="$work/conf" make -C "$libdir/conf" -j4 all

export LD_LIBRARY_PATH="$work/blas:$work/lt"
export CUBLAS_NATIVE_BACKEND=host
failed=0
for entry in $entries; do
	"$work/conf/cublas-conf" --lib "$work/blas/libcublas.so.13" \
	    --entry "$entry" || failed=1
done
exit "$failed"
