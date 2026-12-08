#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 10 of 14: the bounds of the escaping
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- the bounds of the escaping -------------------------------------------
# The decoder of UTF-8 reads no byte past the length it is given: a
# sequence that the buffer ends in the middle of is not a sequence, and the
# byte that is not there is not read.  The bytes of every case are in an
# allocation of their exact size, so the address sanitizer of the build sees
# a read past the end of the input as the overflow it is.  The bounded
# buffer holds the whole of the escaped text or nothing at all: a value
# that does not fit leaves the buffer empty, so a caller never reads a
# spliced or a shortened value as if it were the whole one.
cc $CFLAGS -fsanitize=address -I"$O/info" -I"$L" -I"$L/cuda-native-info" \
    -I"$SDK" -I"$T" "$T/escape_bounds_test.c" \
    "$L/cuda-native-info/escape.c" -o "$W/bin/escape_bounds_test" \
    >"$W/build-escape-bounds.log" 2>&1
rc=$?
expect_rc "the bounds test of the escaping compiles with the address sanitizer" \
    "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-escape-bounds.log"
if [ -x "$W/bin/escape_bounds_test" ]; then
	"$W/bin/escape_bounds_test" >"$W/escape-bounds.out" 2>&1
	rc=$?
	cat "$W/escape-bounds.out"
	expect_rc "the escaping reads no byte past the input it is given" "$rc" 0
	if grep -q 'AddressSanitizer' "$W/escape-bounds.out"; then
		bad "the address sanitizer reports no read past the input of the escaping"
		sed -n '1,40p' "$W/escape-bounds.out"
	else
		ok "the address sanitizer reports no read past the input of the escaping"
	fi
else
	bad "the bounds test of the escaping is not built"
fi
# The header of the escaping promises what the code does: the buffer holds
# the whole of the escaped text or nothing at all.  A header that promises
# the opposite would be a lie the reader of the header believes.
grep -q 'the whole of the escaped text or' "$L/cuda-native-info/escape.h" &&
    grep -q 'nothing at all' "$L/cuda-native-info/escape.h"
rc=$?
expect_rc "the header of the escaping states the whole or nothing rule" "$rc" 0
if grep -q 'is dropped whole' "$L/cuda-native-info/escape.h"; then
	bad "the header of the escaping does not promise a dropped piece"
else
	ok "the header of the escaping does not promise a dropped piece"
fi
# The manual names the code points that its rule covers: a reader cannot
# tell from the rule alone whether a character is written as text.
grep -q 'U+0000 to' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+001F' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+007F' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+009F' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+061C' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+200E' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+200F' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+2028' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+2029' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+202A to' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+202E' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+2066 to' "$L/cuda-native-info/cuda-native-info.1" &&
    grep -q 'U+2069' "$L/cuda-native-info/cuda-native-info.1"
rc=$?
expect_rc "the manual names every range of the table of the control code points" \
    "$rc" 0

