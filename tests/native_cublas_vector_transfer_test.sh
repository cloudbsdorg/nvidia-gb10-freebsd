#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Exercise cuBLAS transfers on native device allocations.
#
# Use CUDA_NATIVE_BACKEND=nvrm on a FreeBSD host with a supported device.

set -eu
mode=${1:-vector}
case $mode in
vector|matrix) ;;
*) printf 'usage: %s [vector|matrix]\n' "$0" >&2; exit 2 ;;
esac
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
work=$(mktemp -d "$TMPDIR/cublas-transfer.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

sdkinc=$root/lib/cuda-native/sdk/include
mkdir "$work/cuda" "$work/cudart" "$work/lt" "$work/blas"
env MAKEOBJDIR="$work/cuda" make -C "$root/lib/libcuda" -j4 all
env MAKEOBJDIR="$work/cudart" make -C "$root/lib/libcudart" -j4 all
env MAKEOBJDIR="$work/lt" make -C "$root/lib/libcublas/lt" -j4 all
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$root/lib/libcublas" -j4 all
cc -std=c11 -Wall -Wextra -Werror -I"$sdkinc" \
    "$root/tests/libcublas/${mode}_transfer_test.c" "$work/cuda/libcuda.so.1" \
    "$work/cudart/libcudart.so.13" -Wl,-rpath,"$work/cuda" \
    -Wl,-rpath,"$work/cudart" -Wl,-rpath,"$work/lt" -o "$work/${mode}_transfer"
LD_LIBRARY_PATH="$work/cuda:$work/cudart:$work/lt" \
    CUDA_NATIVE_DRIVER_LIBRARY="$work/cuda/libcuda.so.1" \
    CUDA_NATIVE_BACKEND="${CUDA_NATIVE_BACKEND:-fake}" \
    "$work/${mode}_transfer" "$work/blas/libcublas.so.13"
