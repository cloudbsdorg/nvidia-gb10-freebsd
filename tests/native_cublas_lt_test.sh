#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Link and exercise the native cuBLASLt descriptor and preference API.

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
work=$(mktemp -d "$TMPDIR/cublas-lt.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

env MAKEOBJDIR="$work" make -C "$root/lib/libcublas/lt" -j4 all
cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/lt_attributes_test.c" "$work/libcublasLt.so.13" \
    -o "$work/lt_attributes"
LD_LIBRARY_PATH="$work" "$work/lt_attributes"
