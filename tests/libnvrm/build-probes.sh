#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# build-probes.sh - build the native probes of the test-boot kit (Track #2362, #2437).
#
# usage: build-probes.sh LIBDIR OUTDIR [PROBE...]
#   LIBDIR   the directory holding libnvrm.so.1 (the library the probe is built against)
#   OUTDIR   where the probes are written
#   PROBE    the name of a probe to build (default: mem_probe, chan_probe and launch_probe); the source is
#            $REPO/tests/libnvrm/<probe>.c.  managed_probe is built when it is named: it needs
#            nvidia-uvm.ko, which the kit does not load by default, and NVIDIA's RM headers to
#            build: OGKM names them (default: the pinned ones under ${GB10_WORK:-$REPO/work}/sources)
#
# The compile line is the one of tests/libnvrm_test.sh: the same flags, the same library, the same
# thread library.  A probe of the kit is therefore the probe of the suite, and not a second copy of it.
#
# Exit: 0 when every probe is built, 2 on a usage error, 1 when a probe does not compile (the message
# names the probe).

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

PROBEDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$PROBEDIR/../.." && pwd)

usage()
{
	echo "usage: build-probes.sh LIBDIR OUTDIR [PROBE...]" >&2
	exit 2
}

[ $# -ge 2 ] || usage
LIBDIR=$1
OUTDIR=$2
shift 2
[ -d "$LIBDIR" ] || { echo "build-probes.sh: $LIBDIR is not a directory" >&2; usage; }
[ -n "$OUTDIR" ] || usage
[ $# -gt 0 ] || set -- mem_probe chan_probe launch_probe

mkdir -p "$OUTDIR" || { echo "build-probes.sh: $OUTDIR cannot be made" >&2; exit 1; }

# compile <probe> [ARG...]: the compile line, with the words a probe adds to it
compile()
{
	_p=$1
	shift
	cc -I"$REPO/lib/libnvrm/include" -std=gnu11 -Wall -Wextra -Werror \
	    -o "$OUTDIR/$_p" "$REPO/tests/libnvrm/$_p.c" -L"$LIBDIR" -lnvrm -lthr "$@" || {
		echo "build-probes.sh: the probe $_p does not compile" >&2
		exit 1
	}
}

# compile_managed_probe: this one asks the RM one question by itself, with the library's own call layer compiled
# in, and hashes the files of the loaded modules
compile_managed_probe()
{
	_tag=$(awk '$1 == "ogkm_tag" { print $2 }' "$REPO/SOURCES")
	_ogkm=${OGKM:-${GB10_WORK:-$REPO/work}/sources/open-gpu-kernel-modules-$_tag}
	_sdk=$_ogkm/src/common/sdk/nvidia/inc
	[ -d "$_sdk" ] || { echo "build-probes.sh: managed_probe needs NVIDIA's RM headers and $_ogkm has none (set OGKM)" >&2; exit 1; }
	compile managed_probe -Wno-unused-parameter -I"$REPO/lib/libnvrm" -I"$REPO/lib/cuda-native/fatbin" \
	    -I"$_sdk" -I"$_sdk/ctrl" -I"$_ogkm/src/nvidia/arch/nvalloc/unix/include" \
	    "$REPO/lib/libnvrm/nvrm_rm_call.c" -lmd
}

# build <probe>: compile one probe of the kit against the library in LIBDIR
# Time: O(1) per probe (one compile); Space: O(1) beyond the compiler's own scratch.
build()
{
	[ -f "$REPO/tests/libnvrm/$1.c" ] || { echo "build-probes.sh: the probe $1 has no source ($REPO/tests/libnvrm/$1.c)" >&2; exit 1; }
	case $1 in
	managed_probe) compile_managed_probe ;;
	*) compile "$1" ;;
	esac
	echo "built $1"
}

# Time: O(n) in the number of probes; Space: O(1) beyond the probes themselves.
for _probe in "$@"; do
	build "$_probe"
done
