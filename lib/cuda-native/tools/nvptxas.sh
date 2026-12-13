#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# nvptxas.sh - fail-obvious ptxas stand-in for clang's CUDA driver.  The PTX
# input is preserved after a cuda-native cubin-placeholder header; no machine
# code is assembled and no GPU execution is implied.  CUDA_NATIVE_TRACE names
# an optional JSONL trace file.

PATH=/sbin:/bin:/usr/sbin:/usr/bin
LC_ALL=C
export PATH LC_ALL
umask 022

CUDA_NATIVE_TOOL=nvptxas
tool_path=$(realpath "$0") || exit 1
sdk_root=$(dirname -- "$tool_path")/..
. "$sdk_root/share/cuda-native/cuda-native-tool-lib.sh" || exit 1
. "$sdk_root/share/cuda-native/cuda-native-clang.sh" || exit 1

usage()
{
	echo "usage: $CUDA_NATIVE_TOOL [-m64] [-O0|-O1|-O2|-O3] [-g] [-lineinfo]"
	echo "       $CUDA_NATIVE_TOOL [--dont-merge-basicblocks] [--return-at-end]"
	echo "       $CUDA_NATIVE_TOOL --gpu-name ARCH --output-file FILE [--] INPUT.ptx"
	echo "       $CUDA_NATIVE_TOOL --version [--json]"
	echo "       $CUDA_NATIVE_TOOL -h|--help"
}

[ "${1:-}" = --version ] && handle_version "$@"

arch=
input=
output=
# Time: O(arguments).  Space: O(1); only the three current values are kept.
while [ $# -gt 0 ]; do
	case $1 in
	-h | --help)
		usage
		exit 0
		;;
	-m64 | -O0 | -O1 | -O2 | -O3 | -g | -lineinfo | --dont-merge-basicblocks | --return-at-end)
		shift
		;;
	--gpu-name)
		[ $# -ge 2 ] || die2 "option requires an argument: $1"
		arch=$2
		shift 2
		;;
	--gpu-name=*)
		arch=${1#--gpu-name=}
		shift
		;;
	--output-file)
		[ $# -ge 2 ] || die2 "option requires an argument: $1"
		output=$2
		shift 2
		;;
	--output-file=*)
		output=${1#--output-file=}
		shift
		;;
	--)
		shift
		# Time: O(remaining arguments).  Space: O(1).
		while [ $# -gt 0 ]; do
			[ -z "$input" ] || unexpected_argument "$1" "only one PTX input is accepted"
			input=$1
			shift
		done
		;;
	-*)
		unsupported_option "$1"
		;;
	*)
		[ -z "$input" ] || unexpected_argument "$1" "only one PTX input is accepted"
		input=$1
		shift
		;;
	esac
done
[ -n "$arch" ] || die2 "--gpu-name is required"
[ -n "$output" ] || die2 "--output-file is required"
[ -n "$input" ] || die2 "one PTX input is required"
case $input in
-*) input=./$input ;;
esac
validate_utf8_argument "$arch" "--gpu-name"
validate_utf8_argument "$input" "the input path"
validate_utf8_argument "$output" "the output path"
arch_tail=${arch#sm_}
case $arch_tail in
*[af]) arch_digits=${arch_tail%?} ;;
*) arch_digits=$arch_tail ;;
esac
case $arch in
sm_*) ;;
*) arch_digits= ;;
esac
case $arch_digits in
'' | *[!0-9]*) die2 "--gpu-name must be sm_<N> with an optional a or f suffix: $arch" ;;
esac
# The compiler that runs this tool must be the one that built the tree.
cn_clang_check_layout "$sdk_root" || exit 2
[ -f "$input" ] && [ -r "$input" ] && [ -s "$input" ] ||
    fail "cannot read a nonempty PTX input: $input"
target_count=$(grep -c '^[[:space:]]*\.target[[:space:]]' -- "$input")
case $target_count in
0) fail "input has no .target line: $input" ;;
1) ;;
*) fail "input has multiple .target lines: $input" ;;
esac
target=$(sed -n 's/^[[:space:]]*\.target[[:space:]]*\([^[:space:],]*\).*$/\1/p' "$input")
[ -n "$target" ] || fail "input has an empty .target architecture: $input"
[ "$target" = "$arch" ] ||
    fail ".target $target does not match --gpu-name $arch"
ptx_sha=$(/sbin/sha256 -q -- "$input") || fail "cannot hash PTX input: $input"

[ ! -d "$output" ] || fail "output is a directory: $output"
parent=$(dirname -- "$output")
[ -d "$parent" ] || fail "output directory does not exist: $parent"
tmp=$(mktemp "$parent/.nvptxas.XXXXXXXX") || exit 1
trap 'rm -f -- "$tmp"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
{
	printf 'CUDA-NATIVE-STUB-CUBIN 1\narch=%s\nptx-sha256=%s\n---\n' "$arch" "$ptx_sha"
	cat -- "$input"
} >"$tmp" || fail "cannot write cubin placeholder: $output"
mv -h -- "$tmp" "$output" || fail "cannot write output: $output"
trap - EXIT

if [ -n "${CUDA_NATIVE_TRACE:-}" ]; then
	e_arch=$(json_escape "$arch")
	e_input=$(json_escape "$input")
	e_output=$(json_escape "$output")
	printf '{"tool":"nvptxas","schema":1,"arch":"%s","input":"%s","output":"%s","stub":true}\n' \
	    "$e_arch" "$e_input" "$e_output" >>"$CUDA_NATIVE_TRACE" ||
	    fail "cannot append trace: $CUDA_NATIVE_TRACE"
fi
exit 0
