#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_cub_test.sh - <cub/cub.cuh>, the CUB subset (Track #2433).
#
# Steps (the shared ones are in cuda_native_hdr_lib.sh):
# - mklibs.sh builds the libraries, mksdk.sh builds the SDK tree;
# - the size budget and the provenance of every header and test file;
# - every header alone: a CUDA compile for the host and for the device, so
#   each is self-contained;
# - the host path of the whole: tests/cuda-native/cub_test.cu compiles as C++17
#   with -Werror and links against the stub libcudart;
# - the device path: the same input compiled to PTX, the block kernels grepped
#   for the instructions their "// isa:" lines name, and the device-wide
#   kernels of the subset checked to be in the module;
# - the run: tests/cuda-native/cub_host_test.cpp runs the headers' own kernels
#   over the thread emulator of cub_emu.h, and compares every result with a
#   reference written with the standard library (block scan, load and store,
#   reduce, scan in three forms, the radix sort over four key types and bit
#   ranges, the segmented sorts, the size query and a too-small storage).
#
# Run: sh tests/cuda_native_cub_test.sh
# Exit status: the number of failures (at most 76), 77 when LLVM is missing,
# 99 when the setup failed.

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$HERE/cuda_native_hdr_lib.sh"
hdr_setup cub

CUBH="cub/cub.cuh cub/block/block_scan.cuh cub/block/block_load.cuh
    cub/block/block_store.cuh cub/device/device_reduce.cuh
    cub/device/device_scan.cuh cub/device/device_radix_sort.cuh
    cub/device/device_segmented_radix_sort.cuh
    cub/device/device_segmented_sort.cuh cub/detail/runtime.cuh
    cub/detail/keys.cuh cub/detail/scan_core.cuh cub/detail/scan.cuh
    cub/detail/reduce.cuh cub/detail/radix_tile.cuh cub/detail/radix_sort.cuh"
set --
for h in $CUBH; do set -- "$@" "$INC/$h"; done
hdr_budget "$@"
hdr_provenance "$@" "$K/cub_test.cu" "$K/cub_host_test.cpp" "$K/cub_emu.h" \
    "$HERE/cuda_native_cub_test.sh"

# Every header alone, for the host and for the device.
for h in $CUBH; do
	printf '#include <%s>\n' "$h" >"$W/alone.cu"
	for side in host device; do
		"$CXX" -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda \
		    --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" --cuda-${side}-only \
		    -fsyntax-only "$W/alone.cu" >"$W/alone.log" 2>&1
		rc=$?
		expect_rc "<$h> compiles alone for the $side" $rc 0
		[ $rc -eq 0 ] || sed -n 1,10p "$W/alone.log"
	done
done

# The host compile and link of the whole.
if [ "$HAVE_LLD" -eq 1 ]; then
	"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda \
	    --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" --cuda-host-only -c \
	    "$K/cub_test.cu" -o "$W/cub_test.o" >"$W/cub_test.log" 2>&1
	rc=$?
	expect_rc "cub_test.cu compiles for the host" $rc 0
	[ $rc -eq 0 ] || sed -n 1,20p "$W/cub_test.log"
fi

hdr_isa cub_test "$K/cub_test.cu" "$ARCH"
for kernel in reduce_partials reduce_final scan_tile_sums scan_tile_offsets \
    scan_tile_apply radix_histogram radix_scatter radix_segment_pass; do
	if grep -q "^\.visible \.entry .*${kernel}" "$W/cub_test.$ARCH.ptx"; then
		ok "the PTX module has the kernel $kernel"
	else
		bad "the PTX module has no kernel $kernel"
	fi
done

# The run over the thread emulator.
"$CXX" -O1 -Werror -std=c++17 -x c++ -pthread -DCUB_NATIVE_HOST_EMULATION=1 \
    -I"$K" -I"$INC" "$K/cub_host_test.cpp" -o "$W/cub_host" \
    >"$W/cub_host.log" 2>&1
rc=$?
expect_rc "cub_host_test.cpp compiles over the emulator" $rc 0
if [ $rc -eq 0 ]; then
	"$W/cub_host" >"$W/cub_host.out" 2>&1
	rc=$?
	hpass=$(grep -c '^ok ' "$W/cub_host.out")
	hfail=$(grep -c '^FAIL ' "$W/cub_host.out")
	if [ $rc -eq 0 ] && [ "$hfail" -eq 0 ] && [ "$hpass" -gt 0 ]; then
		ok "the cub_host run passes every check ($hpass checks)"
	else
		bad "the cub_host run: $hpass passed, $hfail failed (exit $rc)"
		grep '^FAIL ' "$W/cub_host.out" | sed -n 1,20p
	fi
else
	sed -n 1,20p "$W/cub_host.log"
fi

hdr_finish
