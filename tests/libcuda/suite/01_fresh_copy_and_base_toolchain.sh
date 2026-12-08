#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 1 of 14: fresh copy and base toolchain
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- fresh copy and base toolchain ---------------------------------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
rc=$?
expect_rc "fresh copy of the staged tree" "$rc" 0
[ -f "$SRC/lib/libcuda/cuda_core.c" ] && [ -f "$SRC/tests/libcuda/api_test.c" ] &&
    [ -f "$SRC/tests/libcuda_test.sh" ] &&
    [ -f "$SRC/tests/libcuda/suite/01_fresh_copy_and_base_toolchain.sh" ]
rc=$?
expect_rc "the staged copy contains the library, tests and runner" "$rc" 0
[ "$rc" -eq 0 ] || { cat "$W/checkout.log"; exit 98; }
L=$SRC/lib/libcuda
T=$SRC/tests/libcuda
# The sources of the library: the list of its Makefile, read by the helper,
# so that the test and the build agree on what the library is made of.
LIBCUDA_SRCS=
_sources=`sh "$SRC/lib/cuda-native/sources.sh" libcuda "$SRC"` || {
	echo "libcuda_test: the sources of libcuda are not in the tree" >&2
	exit 98
}
for _f in $_sources; do
	LIBCUDA_SRCS="$LIBCUDA_SRCS $SRC/$_f"
done
# The sources of the library, copied into a tree of a mutant: the same
# names, flat, as the copies of the sources have always been.
libcuda_copy() {	# libcuda_copy TREE
	for _f in $LIBCUDA_SRCS; do
		cp "$_f" "$1" || {
			echo "libcuda_test: the copy of $_f into $1 failed" >&2
			exit 98
		}
	done
}
# The sources of the library in a tree of a mutant: the same names, in the
# tree of the mutant.
libcuda_sources_in() {	# libcuda_sources_in TREE
	for _f in $LIBCUDA_SRCS; do
		printf '%s\n' "$1/`basename "$_f"`"
	done
}
SDK=$SRC/lib/cuda-native/sdk/include
SCHEMA=$L/schema/cuda-native-info-1.schema.json
# The sources of the tool: the list the Makefile of the tool builds, one
# place, so that no recipe builds the tool from a list of its own.
INFO_SRCS="$L/cuda-native-info/cuda-native-info.c \
	$L/cuda-native-info/cuda-native-info-query.c \
	$L/cuda-native-info/cuda-native-info-output.c \
	$L/cuda-native-info/escape.c $L/cuda_version.c $L/cuda_uuid.c"
# The native provider of the library talks to libnvrm, and it reads the
# public header of it: the header is in the tree next to the library, and
# it needs no NVIDIA header of its own.
NVRM_INC=$SRC/lib/libnvrm/include

ld --version 2>&1 | grep -q LLD
rc=$?
expect_rc "base linker is LLD" "$rc" 0
cc --version | head -1
c++ --version | head -1

