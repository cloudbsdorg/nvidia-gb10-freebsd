#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# build-cuda-stage.sh - add the native CUDA files to a test-boot stage (Track #2429, #2426, #2437).
#
# usage: build-cuda-stage.sh STAGEDIR COMPILER [OBJDIR]
#   STAGEDIR  a stage built by build-stage-from.sh: it holds SHA256.txt and libnvrm.so.1
#   COMPILER  the nvptx-compile program built from the Mesa fork (agent/2426-nvptx-compile or later)
#   OBJDIR    where libcuda is built (default: a new directory under TMPDIR)
#
# It builds libcuda.so.1 from this checkout, builds cuda_mem_probe, cuda_launch_probe and cuda_stream_vmm_probe against it,
# copies the compiler (stripped, so the staged file is small and the hash is of what runs) and adds one
# "SHA256 (name) = <64 hex>" line for each of the five files to STAGEDIR/SHA256.txt, replacing the line of the same
# name when it is there, so a second run leaves the list with one line per file.  make-be.sh stages the five files
# (row cuda-native-launch needs libcuda.so.1, cuda_launch_probe and nvptx-compile; row cuda-mem needs
# cuda_mem_probe; row cuda-stream-event-vmm needs libcuda.so.1, cuda_stream_vmm_probe and nvptx-compile).
#
# Exit: 0 when the five files are staged, 2 on a usage error, 1 when something does not build or the compiler is not
# a FreeBSD ELF program (the message names it).

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
SDK=$REPO/lib/cuda-native/sdk/include

usage()
{
	echo "usage: build-cuda-stage.sh STAGEDIR COMPILER [OBJDIR]" >&2
	exit 2
}

[ $# -ge 2 ] && [ $# -le 3 ] || usage
STAGE=$1
COMPILER=$2
[ -d "$STAGE" ] || { echo "build-cuda-stage.sh: $STAGE is not a directory" >&2; usage; }
STAGE=$(CDPATH= cd -- "$STAGE" && pwd)	# make runs elsewhere: the paths must not be relative
OBJ=${3:-$(mktemp -d "${TMPDIR:-/var/tmp}/build-cuda-stage.XXXXXX")}
case $OBJ in /*) ;; *) OBJ=$(pwd)/$OBJ ;; esac
[ -f "$STAGE/SHA256.txt" ] || { echo "build-cuda-stage.sh: $STAGE has no SHA256.txt: it is not a stage of build-stage-from.sh" >&2; exit 1; }
[ -f "$COMPILER" ] && [ -x "$COMPILER" ] || { echo "build-cuda-stage.sh: the compiler $COMPILER is not an executable file (build nvptx-compile from the Mesa fork, see cloudbsd/README.md there)" >&2; exit 1; }
[ "$(head -c 4 "$COMPILER" | od -An -tx1 | tr -d ' \n')" = 7f454c46 ] || { echo "build-cuda-stage.sh: the compiler $COMPILER is not an ELF program" >&2; exit 1; }

mkdir -p "$OBJ"
# libcuda: a bsd.lib.mk library, built with the base make
MAKEOBJDIR=$OBJ make -C "$REPO/lib/libcuda" > "$OBJ/build-libcuda.log" 2>&1 || {
	echo "build-cuda-stage.sh: libcuda does not build (see $OBJ/build-libcuda.log)" >&2
	exit 1
}
[ -f "$OBJ/libcuda.so.1" ] || { echo "build-cuda-stage.sh: the build made no libcuda.so.1 in $OBJ" >&2; exit 1; }

# the probes: the compile line of tests/libcuda_test.sh
cc -std=gnu11 -Wall -Wextra -Werror -pthread -I"$SDK" -I"$REPO/tests/libcuda" -o "$OBJ/cuda_stream_vmm_probe" \
    "$REPO/tests/libcuda/cuda_stream_vmm_probe.c" "$REPO/tests/libcuda/cuda_stream_vmm_report.c" \
    "$REPO/tests/libcuda/cuda_stream_vmm_steps.c" "$OBJ/libcuda.so.1" -lthr -lm > "$OBJ/build-cuda_stream_vmm_probe.log" 2>&1 || {
	echo "build-cuda-stage.sh: the probe cuda_stream_vmm_probe does not compile (see $OBJ/build-cuda_stream_vmm_probe.log)" >&2
	exit 1
}
for _p in cuda_mem_probe cuda_launch_probe; do
	cc -std=gnu11 -Wall -Wextra -Werror -pthread -I"$SDK" -o "$OBJ/$_p" "$REPO/tests/libcuda/$_p.c" \
	    "$OBJ/libcuda.so.1" -lthr -lm > "$OBJ/build-$_p.log" 2>&1 || {
		echo "build-cuda-stage.sh: the probe $_p does not compile (see $OBJ/build-$_p.log)" >&2
		exit 1
	}
done

# every file is made and checked in the object directory first: the stage is touched only when all five are ready,
# so a build, compile or strip failure leaves the stage and its list as they were.  The publication itself is one
# atomic rename per file and the list last; a run killed in the middle of it leaves files that do not match the list,
# which make-be.sh refuses (it checks every hash).
strip -o "$OBJ/nvptx-compile" "$COMPILER" || { echo "build-cuda-stage.sh: strip of $COMPILER failed: the stage is unchanged" >&2; exit 1; }
for _f in cuda_mem_probe cuda_launch_probe cuda_stream_vmm_probe nvptx-compile; do chmod 0555 "$OBJ/$_f"; done
chmod 0444 "$OBJ/libcuda.so.1"
_new=$(mktemp "$STAGE/SHA256.txt.XXXXXX")
trap 'rm -f "$_new"' EXIT
grep -v -E '^SHA256 \((libcuda\.so\.1|cuda_mem_probe|cuda_launch_probe|cuda_stream_vmm_probe|nvptx-compile)\) = ' "$STAGE/SHA256.txt" > "$_new" || :
for _f in libcuda.so.1 cuda_mem_probe cuda_launch_probe cuda_stream_vmm_probe nvptx-compile; do
	printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$OBJ/$_f")" >> "$_new"
done
# publish: each file by an atomic rename from a private temporary name in the stage, then the list
for _f in libcuda.so.1 cuda_mem_probe cuda_launch_probe cuda_stream_vmm_probe nvptx-compile; do
	_tmp=$(mktemp "$STAGE/.$_f.XXXXXX")
	cp "$OBJ/$_f" "$_tmp"
	chmod "$(stat -f %Lp "$OBJ/$_f")" "$_tmp"
	mv -f "$_tmp" "$STAGE/$_f"
done
chmod 0644 "$_new"
mv -f "$_new" "$STAGE/SHA256.txt"
trap - EXIT
for _f in libcuda.so.1 cuda_mem_probe cuda_launch_probe cuda_stream_vmm_probe nvptx-compile; do
	grep "^SHA256 ($_f) = " "$STAGE/SHA256.txt"
done
