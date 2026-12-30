#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# device_target_programs.sh - build the device programs that device_target_test.sh judges for every capability (device_math, device_ptx,
# device_directives, occupancy_blocks) against a libcuda.so.1, into a directory: that directory is DEVICE_TARGET_PROGS.  No card is used:
# the programs are run with CUDA_NATIVE_BACKEND=fake and DEVICE_PTX_SM, and end when they have written the text of their module.
# usage: sh device_target_programs.sh OUTDIR LIBCUDA
#   LIBCUDA  a libcuda.so.1 of this tree built for the host, for example
#            (cd lib/libcuda && MAKEOBJDIR=$SCRATCH/libcuda make CUDA_NATIVE_TESTING=yes) and then $SCRATCH/libcuda/libcuda.so.1
# then: LD_LIBRARY_PATH=$(dirname LIBCUDA) NVPTX_COMPILE=<nvptx-compile> DEVICE_TARGET_PROGS=OUTDIR sh device_target_test.sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
OUT=${1:?usage: device_target_programs.sh OUTDIR LIBCUDA}
LIB=${2:?usage: device_target_programs.sh OUTDIR LIBCUDA}
D=$HERE/device
INC=$REPO/lib/cuda-native/sdk/include
mkdir -p "$OUT"
build() { # build NAME SOURCE...
	name=$1
	shift
	cc -std=gnu11 -Wall -Wextra -Werror -isystem "$INC" -I"$D" "$@" -pthread "$LIB" -lm -o "$OUT/$name"
}
build device_math "$D/device_math.c" "$D/device_math_warp.c" "$D/device_math_scalar.c" "$D/device_math_coherence.c"
build device_ptx "$D/device_ptx.c"
build device_directives "$D/device_directives.c"
build occupancy_blocks "$D/occupancy_blocks.c"
echo "built $OUT: device_math device_ptx device_directives occupancy_blocks"
