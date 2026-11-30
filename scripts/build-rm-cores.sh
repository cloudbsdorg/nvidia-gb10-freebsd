#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# build-rm-cores.sh - build, from the pinned sources, the two RM core objects
# the native tools kit test links its kernel modules against (Track #2582):
#   WORK/build/nv-kernel-gb10.o            the open RM core with the fail-closed stubs
#   WORK/build/nv-modeset-kernel-<arch>.o  the open modeset core
# <arch> is aarch64 or amd64.  The same steps, in the same order, as make
# build (scripts/make.sh): prepare-tree, build-rmcore, the first build-shim
# pass (an OS-layer compile; exit 3 is the aarch64 result and is allowed
# everywhere, exit 0 only on amd64), build-stubs, build-rmcore --core=nvidia-modeset.
#
# Usage: scripts/build-rm-cores.sh WORK
#   WORK  absolute work root holding sources/ (scripts/fetch-sources.sh makes
#         it); build/ and logs/ are made under it, and build/ is emptied first
#         so no object of an earlier run is taken for this one.
# Environment: SYSDIR, the kernel sys/ tree (scripts/fetch-sys.sh prints it),
#   is passed through to scripts/build-shim.sh.
# Each step writes WORK/logs/rmcores-<step>.log; a failing step prints the
# last lines of its log and names it.  Exit 0 when both objects exist, 1 when
# a step failed or an object is missing, 2 on a usage error.  Nothing is
# written outside WORK; /tmp is never used.

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

die() {
	echo "build-rm-cores: $*" >&2
	exit 1
}

[ $# -eq 1 ] || { echo "usage: build-rm-cores.sh WORK" >&2; exit 2; }
work=$1
case $work in
/*) ;;
*) echo "build-rm-cores: WORK must be an absolute path" >&2; exit 2 ;;
esac
# One trailing slash names the same directory (never strip the root).
case $work in
/) ;;
*/) work=${work%/} ;;
esac
case "$work/" in
*/./* | */../* | *//*) echo "build-rm-cores: WORK must not hold . or .. components" >&2; exit 2 ;;
esac
[ ! -L "$work" ] || die "refusing WORK $work: symlink"
[ -d "$work/sources" ] || die "no sources under $work/sources: run scripts/fetch-sources.sh first"

# Test hooks: BRC_SCRIPTS (the directory holding the step scripts) and
# BRC_ARCH, honoured only with GB10_TEST_HOOKS=1 and announced on stderr.
. "$script_dir/lib.sh"
steps=$(test_hook build-rm-cores BRC_SCRIPTS "$script_dir") || exit 1
case ${GB10_TEST_HOOKS:-0} in
1) arch=$(test_hook build-rm-cores BRC_ARCH "$(uname -p)") || exit 1 ;;
*) arch=$(uname -p) ;;
esac
case $arch in
aarch64 | arm64) arch=aarch64 ;;
amd64) ;;
*) die "no RM core build for architecture $arch" ;;
esac

logdir=$work/logs
rm -rf -- "$work/build"
mkdir -p -- "$work/build" "$logdir" "$work/tmp"
GB10_WORK=$work
TMPDIR=$work/tmp
export GB10_WORK TMPDIR

# step NAME CMD...: run CMD with its output in the step's log; on failure
# print the end of the log and stop.
step() {
	_s_name=$1
	shift
	echo "build-rm-cores: $_s_name"
	if ! "$@" > "$logdir/rmcores-$_s_name.log" 2>&1; then
		tail -n 25 "$logdir/rmcores-$_s_name.log" >&2
		die "step $_s_name failed (log $logdir/rmcores-$_s_name.log)"
	fi
}

step prepare-tree sh "$steps/prepare-tree.sh"
step rmcore sh "$steps/build-rmcore.sh"

# The first shim pass compiles the OS layer; its link needs the RM core that
# does not exist yet on aarch64 (exit 3), and may succeed on amd64 (exit 0).
echo "build-rm-cores: shim-pass1"
rc=0
sh "$steps/build-shim.sh" > "$logdir/rmcores-shim-pass1.log" 2>&1 || rc=$?
case $arch:$rc in
amd64:0 | *:3) ;;
*)
	tail -n 25 "$logdir/rmcores-shim-pass1.log" >&2
	die "shim pass 1 exited $rc (log $logdir/rmcores-shim-pass1.log)"
	;;
esac

step stubs sh "$steps/build-stubs.sh"
step rmcore-modeset sh "$steps/build-rmcore.sh" --core=nvidia-modeset

for f in nv-kernel-gb10.o "nv-modeset-kernel-$arch.o"; do
	[ -f "$work/build/$f" ] || die "missing after the build: $work/build/$f"
	echo "build-rm-cores: ok $f $(sha256 -q "$work/build/$f")"
done
