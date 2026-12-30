#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# device_target_programs.sh - build the device programs that device_target_test.sh judges for every capability (device_math, device_ptx,
# device_directives, occupancy_blocks) against a libcuda.so.1, into a directory: that directory is DEVICE_TARGET_PROGS.  No card is used:
# the programs are run with CUDA_NATIVE_BACKEND=fake and DEVICE_PTX_SM, and end when they have written the text of their module.
# usage: sh device_target_programs.sh OUTDIR LIBCUDA [LIBNVRM_A]
#   LIBCUDA  a libcuda.so.1 of this tree built for the host, for example
#            (cd lib/libcuda && MAKEOBJDIR=$SCRATCH/libcuda make CUDA_NATIVE_TESTING=yes) and then $SCRATCH/libcuda/libcuda.so.1
# then: LD_LIBRARY_PATH=$(dirname LIBCUDA) NVPTX_COMPILE=<nvptx-compile> DEVICE_TARGET_PROGS=OUTDIR sh device_target_test.sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
OUT=${1:?usage: device_target_programs.sh OUTDIR LIBCUDA}
LIB=${2:?usage: device_target_programs.sh OUTDIR LIBCUDA [LIBNVRM_A]}
NVRM_A=${3:-}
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
# what the library does with a module before a card sees it: its compiler seam and the lowering it does itself (library_compile.c)
LIBCUDA_SRC=$REPO/lib/libcuda
cc -std=gnu11 -Wall -Wextra -Werror -isystem "$INC" -I"$LIBCUDA_SRC" "$D/library_compile.c" "$LIBCUDA_SRC/cuda_compiler.c" \
    "$LIBCUDA_SRC/cuda_compiler_module.c" "$LIBCUDA_SRC/cuda_compiler_process.c" "$REPO"/lib/cuda-native/ptxas/ptx_lower*.c -o "$OUT/library_compile"
# the capabilities of the compiled registry: linked with libnvrm.a of this tree (cd lib/libnvrm && MAKEOBJDIR=DIR make OGKM=...), whose
# headers want the open kernel module headers of OGKM (default: the source tree named in SOURCES, under GB10_WORK or work/)
if [ -n "$NVRM_A" ]; then
	OGKM=${OGKM:-${GB10_WORK:-$REPO/work}/sources/open-gpu-kernel-modules-$(awk '$1 == "ogkm_tag" { print $2 }' "$REPO/SOURCES")}
	NVRM_SRC=$REPO/lib/libnvrm
	cc -std=gnu11 -Wall -Wextra -Werror -I"$NVRM_SRC" -I"$NVRM_SRC/include" -I"$NVRM_SRC/chips" -I"$OGKM/src/common/sdk/nvidia/inc" \
	    -I"$OGKM/src/common/sdk/nvidia/inc/ctrl" -I"$OGKM/src/nvidia/arch/nvalloc/unix/include" -I"$OGKM/src/common/inc" \
	    "$D/device_capabilities.c" "$NVRM_A" -lthr -o "$OUT/device_capabilities"
fi
echo "built $OUT: device_math device_ptx device_directives occupancy_blocks library_compile${NVRM_A:+ device_capabilities}"
