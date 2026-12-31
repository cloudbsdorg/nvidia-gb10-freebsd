#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# The calls of qwen4exp in their order, with the sizes of tests/data/qwen4exp/sizes.txt (or SIZES=path), through cublasGemmEx
# and cublasLtMatmul, checked against the reference and timed.  host: the host backend, now.  device: the card (a row of the device kit);
# the library is built with CUDA_NATIVE_SDK for it.  It prints what it measured and never judges speed.

set -eu
mode=${1:-host}
case $mode in host|device) ;; *) echo "usage: $0 [host|device]" >&2; exit 2 ;; esac
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
work=$(mktemp -d "$TMPDIR/cublas-qwen4exp.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
sdk=
[ "$mode" = host ] || sdk=${CUDA_NATIVE_SDK:?device mode needs CUDA_NATIVE_SDK}
env MAKEOBJDIR="$work/lt" make -C "$root/lib/libcublas/lt" -j4 all CUDA_NATIVE_SDK="$sdk"
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" make -C "$root/lib/libcublas" -j4 all CUDA_NATIVE_SDK="$sdk"
cc -std=gnu11 -Wall -Wextra -Werror -O1 -I"$root/lib/cuda-native/sdk/include" "$root/tests/libcublas/qwen4exp_calls.c" \
    -o "$work/qwen4exp_calls" "$work/lt/libcublasLt.so.13" "$work/blas/libcublas.so.13" -lm -Wl,-rpath,"$work/blas":"$work/lt"
# the host backend runs the small rows only; MAX_FLOP=0 runs everything
[ "$mode" != host ] || : "${MAX_FLOP:=5e8}"
MAX_FLOP=${MAX_FLOP:-0} CUBLAS_NATIVE_BACKEND=$mode "$work/qwen4exp_calls" "${SIZES:-$root/tests/data/qwen4exp/sizes.txt}"
printf 'ok   qwen4exp calls (%s)\n' "$mode"
