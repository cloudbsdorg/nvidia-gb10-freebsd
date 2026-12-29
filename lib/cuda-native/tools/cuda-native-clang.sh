#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda-native-clang.sh - how the SDK finds its compiler.  Sourced by the shell
# tools (mksdk.sh, nvptxas) and kept in the same order as the C helper
# fatbin/cn_clang.c, which tests/cuda_native_toolchain_test.sh compares.
#
# cuda_native_clang sets CN_CLANG to the chosen clang++, CN_CLANG_MAJOR to
# its major version and CN_CLANG_VERSION to "MAJOR MINOR PATCH" (all three
# are required, as in the C helper), and returns 0.  It returns 2 and prints one message on
# standard error when no clang qualifies.  The order:
#   1. CUDA_NATIVE_CLANG, unless the process runs with a different real and
#      effective user or group (the shell's form of issetugid).  When it is
#      set it is the only candidate: a bad value is refused, not skipped.
#   2. /usr/bin/clang++ when its --print-targets lists nvptx64 (CloudBSD base).
#   3. the first of /usr/local/llvm21, llvm22, llvm23 whose clang++ lists
#      nvptx64 (stock FreeBSD with the ports llvm package).  The lowest major
#      is tried first, so one host uses one compiler predictably.
# CN_CLANG_MIN is the lowest clang major the SDK accepts; a later major is
# accepted when the driver recognizes the CUDA version of the SDK.

CN_CLANG_MIN=21
# A ports package for the remedy. Selection uses the driver probe.
CN_CLANG_PKG=23
CN_CLANG_BASE=/usr/bin/clang++
CN_CLANG_PORTS="/usr/local/llvm21/bin/clang++ /usr/local/llvm22/bin/clang++ /usr/local/llvm23/bin/clang++"
CN_CLANG_TARGET=nvptx64-nvidia-cuda
# The one remedy every refusal names.
CN_CLANG_FIX="the compiler must recognize this SDK CUDA version; on FreeBSD install devel/llvm$CN_CLANG_PKG (pkg install llvm$CN_CLANG_PKG), or set CUDA_NATIVE_CLANG to a clang++ with the NVPTX target"

# cn_clang_privileged: true when the process is setuid or setgid.
# Time: O(1).  Space: O(1).
cn_clang_privileged() {
	[ "$(id -u)" != "$(id -ru)" ] || [ "$(id -g)" != "$(id -rg)" ]
}

# cn_clang_has_nvptx CLANG: true when CLANG runs and lists the nvptx64 target.
# Time: O(clang start).  Space: O(1).
cn_clang_has_nvptx() {
	[ -x "$1" ] || return 1
	cn_out=$("$1" --print-targets 2>/dev/null) || return 1
	printf '%s\n' "$cn_out" | grep -q '^ *nvptx64 '
}

# cn_clang_layout CLANG: print the nvptx64 data layout string, or nothing.
# Time: O(clang start).  Space: O(1).
cn_clang_layout() {
	cn_out=$("$1" --target="$CN_CLANG_TARGET" -S -emit-llvm -x c /dev/null -o - 2>/dev/null) || return 1
	printf '%s\n' "$cn_out" | sed -n 's/^target datalayout = "\(.*\)"$/\1/p' | sed -n 1p
}

# cn_clang_version CLANG: print "MAJOR MINOR PATCH", or nothing.
# Time: O(clang start).  Space: O(1).
cn_clang_version() {
	cn_out=$("$1" --version 2>/dev/null) || return 1
	printf '%s\n' "$cn_out" |
	    sed -n 's/.*clang version \([0-9][0-9]*\)\.\([0-9][0-9]*\)\.\([0-9][0-9]*\).*/\1 \2 \3/p' |
	    sed -n 1p
}

# cn_clang_accepts_sdk CLANG SDKROOT: run only the driver. CUDA detection
# reads include/cuda.h before libdevice or the generated headers exist.
# Time: O(clang start). Space: O(1).
cn_clang_accepts_sdk() {
	"$1" -fdriver-only -Werror -x cuda --cuda-path="$2" \
	    -nocudalib --cuda-device-only -fsyntax-only /dev/null >/dev/null 2>&1
}

# cuda_native_clang SDKROOT: ask the driver to check the actual CUDA headers.
# Time: O(candidates x clang start).  Space: O(1).
cuda_native_clang() {
	cn_sdk=$1
	CN_CLANG=
	CN_CLANG_MAJOR=
	CN_CLANG_VERSION=
	cn_tried=
	if [ -n "${CUDA_NATIVE_CLANG:-}" ] && ! cn_clang_privileged; then
		set -- "$CUDA_NATIVE_CLANG"
	else
		set -- "$CN_CLANG_BASE" $CN_CLANG_PORTS
	fi
	for cn_c in "$@"; do
		cn_tried="$cn_tried $cn_c"
		cn_clang_has_nvptx "$cn_c" || continue
		cn_v=$(cn_clang_version "$cn_c")
		cn_m=${cn_v%% *}
		if [ -z "$cn_m" ] || [ "$cn_m" -lt "$CN_CLANG_MIN" ]; then
			[ "$#" -eq 1 ] || continue
			echo "${CUDA_NATIVE_TOOL:-cuda-native}: no clang $CN_CLANG_MIN or later with the NVPTX target: $cn_c is version ${cn_m:-unknown}; $CN_CLANG_FIX" >&2
			return 2
		fi
		cn_clang_accepts_sdk "$cn_c" "$cn_sdk" || continue
		CN_CLANG=$cn_c
		CN_CLANG_MAJOR=$cn_m
		CN_CLANG_VERSION=$cn_v
		return 0
	done
	echo "${CUDA_NATIVE_TOOL:-cuda-native}: no clang $CN_CLANG_MIN with the NVPTX target (looked at:$cn_tried): $CN_CLANG_FIX" >&2
	return 2
}

# cn_clang_check_layout SDKROOT: refuse (return 2, one message) when the clang
# that cuda_native_clang finds has an nvptx64 data layout other than the one
# version.json of the tree records, because bitcode and PTX built by one
# layout do not link with the other.  No clang found: nothing to compare,
# return 0 (the caller is another clang; the tree cannot know its layout).  An
# explicit CUDA_NATIVE_CLANG that is unusable is refused with the search's
# own message.
# Time: O(clang start).  Space: O(1).
cn_clang_check_layout() {
	if ! cuda_native_clang "$1" 2>/dev/null; then
		# An explicit CUDA_NATIVE_CLANG that is unusable is refused, as
		# mksdk.sh and cuda-native-clang refuse it; with no override and
		# no clang found there is nothing to compare.
		[ -n "${CUDA_NATIVE_CLANG:-}" ] && ! cn_clang_privileged || return 0
		cuda_native_clang "$1"
		return 2
	fi
	cn_have=$(cn_clang_layout "$CN_CLANG")
	cn_want=$(sed -n 's/.*"nvptx_datalayout":"\([^"]*\)".*/\1/p' "$1/version.json" 2>/dev/null | sed -n 1p)
	if [ -z "$cn_want" ]; then
		echo "${CUDA_NATIVE_TOOL:-cuda-native}: $1/version.json records no nvptx64 data layout; rebuild the SDK with this clang: sh lib/cuda-native/mksdk.sh" >&2
		return 2
	fi
	if [ "$cn_have" != "$cn_want" ]; then
		echo "${CUDA_NATIVE_TOOL:-cuda-native}: $CN_CLANG has a different nvptx64 data layout than the clang that built this SDK; rebuild the SDK with this clang: sh lib/cuda-native/mksdk.sh (or set CUDA_NATIVE_CLANG to the clang that built it)" >&2
		return 2
	fi
}
