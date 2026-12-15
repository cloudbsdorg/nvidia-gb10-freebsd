#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# mklibs.sh - build the libraries the SDK tree carries, in the order they
# depend on each other: libcuda (the driver library), libcudart (the
# runtime, shared and static), libcudadevrt (the device runtime archive) and
# libnvidia-ml (the NVML subset, over libnvrm).  mksdk.sh copies them into
# lib64.
#
#   sh lib/cuda-native/mklibs.sh LIBDIR
#
# LIBDIR must not exist, or be an empty directory, and must not be a
# symbolic link.  It receives libcuda.so.1 and libcuda.so, libcudart.so.13
# and libcudart.so, libcudart_static.a, libcudadevrt.a, libnvidia-ml.so.1 and
# libnvidia-ml.so and the header of the device runtime.  The object files are built in a directory beside LIBDIR
# that the script removes when it is done.  The compiler is the base
# compiler and the linker is LLD.
#
# Exit: 0 built (prints "libs: LIBDIR"), 2 usage or refused, 1 a step failed.

PATH=/sbin:/bin:/usr/sbin:/usr/bin
export PATH
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1

usage() {
	echo "usage: sh $0 LIBDIR"
}
die2() {
	echo "mklibs: $*" >&2
	exit 2
}

case ${1:-} in
-h | --help)
	usage
	exit 0
	;;
"" | -*)
	usage >&2
	exit 2
	;;
esac
[ $# -eq 1 ] || { usage >&2; exit 2; }
OUT=$1
# Time: O(trailing slashes).  Space: O(1).
while :; do
	case $OUT in
	?*/) OUT=${OUT%/} ;;
	*) break ;;
	esac
done
[ -L "$OUT" ] && die2 "$OUT is a symbolic link; give a real directory"
if [ -e "$OUT" ]; then
	[ -d "$OUT" ] || die2 "$OUT exists and is not a directory"
	[ -z "$(ls -A -- "$OUT")" ] ||
	    die2 "$OUT is not empty; give a new or empty directory"
fi
command -v make >/dev/null 2>&1 || die2 "no make in PATH; install the base system tools"
ld --version 2>&1 | grep -q LLD ||
    die2 "the linker in PATH is not LLD; put the base ld first in PATH"

parent=$(dirname -- "$OUT")
[ -d "$parent" ] || mkdir -p -- "$parent" || exit 1
WORK=$(mktemp -d "$parent/.mklibs.XXXXXXXX") || exit 1
trap 'rm -rf -- "$WORK"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir "$WORK/libcuda" "$WORK/libcudart" "$WORK/libcudadevrt" "$WORK/libnvidia-ml" || exit 1
jobs=$(( $(sysctl -n hw.ncpu 2>/dev/null || echo 2) / 2 ))
[ "$jobs" -ge 1 ] || jobs=1

# build NAME DIR: one library, built with BSD make in its own object dir.
# Time: O(build of the library).  Space: O(objects).
build() {
	(cd "$2" && MAKEOBJDIR="$WORK/$1" make -j"$jobs") >"$WORK/$1.log" 2>&1 || {
		echo "mklibs: building $1 failed; its errors, then the last lines of its log:" >&2
		grep -E 'error:|undefined symbol|don.t know how' "$WORK/$1.log" | cut -c1-300 | sed -n 1,10p >&2
		tail -n 5 "$WORK/$1.log" >&2
		exit 1
	}
}
build libcuda "$HERE/../libcuda"
build libcudart "$HERE/../libcudart"
build libcudadevrt "$HERE/libcudadevrt"
build libnvidia-ml "$HERE/../libnvidia-ml"

NEW=$WORK/out
mkdir "$NEW" || exit 1
cp "$WORK/libcuda/libcuda.so.1" "$NEW/libcuda.so.1" || exit 1
ln -s libcuda.so.1 "$NEW/libcuda.so" || exit 1
cp "$WORK/libcudart/libcudart.so.13" "$NEW/libcudart.so.13" || exit 1
ln -s libcudart.so.13 "$NEW/libcudart.so" || exit 1
cp "$WORK/libcudart/libcudart_static.a" "$NEW/libcudart_static.a" || exit 1
cp "$WORK/libcudadevrt/libcudadevrt.a" "$NEW/libcudadevrt.a" || exit 1
cp "$WORK/libnvidia-ml/libnvidia-ml.so.1" "$NEW/libnvidia-ml.so.1" || exit 1
ln -s libnvidia-ml.so.1 "$NEW/libnvidia-ml.so" || exit 1
cp "$HERE/libcudadevrt/cuda_native_devrt.h" "$NEW/cuda_native_devrt.h" || exit 1
chmod 755 "$NEW" || exit 1
if [ -d "$OUT" ]; then
	rmdir -- "$OUT" || die2 "$OUT is no longer empty; give another directory"
fi
mv -h -- "$NEW" "$OUT" || {
	echo "mklibs: cannot put the libraries at $OUT" >&2
	exit 1
}
[ -f "$OUT/libcuda.so.1" ] || {
	echo "mklibs: $OUT changed while the libraries were built" >&2
	exit 1
}
echo "libs: $OUT"
