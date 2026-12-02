#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# build-lkpi-refs.sh - build the LinuxKPI reference modules from a kernel
# source tree, for the native-driver guards (Track #2582).  The guards
# (tests/native-tools-testboot/guard.sh guard_lkpi_imports) compare a staged
# nvidia.ko with the symbols the LinuxKPI modules define; on a machine whose
# running kernel directory has none (a jail, a build node) the reference set
# is built here from the pinned sys/ tree instead of read from the host.
#
# Usage: scripts/build-lkpi-refs.sh SYSDIR OUTDIR
#   SYSDIR  the kernel sys/ tree (scripts/fetch-sys.sh prints it)
#   OUTDIR  absolute; made here; the objects go under it
# Builds linuxkpi (required) and, when SYSDIR has them, linuxkpi_gplv2,
# linuxkpi_hdmi, linuxkpi_video, linuxkpi_wlan and lindebugfs (each is
# optional: one that does not build is named on stderr and left out).
# stdout: the path of every .ko built, one per line.  Exit 0 when linuxkpi.ko
# was built, 1 when it was not (or SYSDIR has no modules/linuxkpi), 2 on a
# usage error (including an OUTDIR that is SYSDIR, holds it or is inside it:
# OUTDIR is emptied first).  An existing OUTDIR without the marker file this
# script writes (.build-lkpi-refs) is refused with exit 2 and left alone.
# Nothing is written outside OUTDIR; /tmp is never used.
#
# Test hook, honoured only with GB10_TEST_HOOKS=1 and announced on stderr:
# BLR_MAKE (the make program, one word).

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$script_dir/lib.sh"

die() {
	echo "build-lkpi-refs: $*" >&2
	exit 1
}

[ $# -eq 2 ] || { echo "usage: build-lkpi-refs.sh SYSDIR OUTDIR" >&2; exit 2; }
sysdir=$1
out=$2
for p in "$sysdir" "$out"; do
	case $p in
	/*) ;;
	*) echo "build-lkpi-refs: $p must be an absolute path" >&2; exit 2 ;;
	esac
	case "$p/" in
	*/./* | */../* | *//*) echo "build-lkpi-refs: $p must not hold . or .. components" >&2; exit 2 ;;
	esac
done
# OUTDIR is emptied before the build: it must not be the source tree, hold it,
# or sit inside it.
case "$sysdir/" in
"$out"/*) echo "build-lkpi-refs: OUTDIR $out is SYSDIR or holds it: refused" >&2; exit 2 ;;
esac
case "$out/" in
"$sysdir"/*) echo "build-lkpi-refs: OUTDIR $out is inside SYSDIR: refused" >&2; exit 2 ;;
esac
MAKE=$(test_hook build-lkpi-refs BLR_MAKE /usr/bin/make) || exit 1

[ -d "$sysdir/modules/linuxkpi" ] || die "no modules/linuxkpi in $sysdir: not a kernel source tree"
[ ! -L "$out" ] || die "refusing OUTDIR $out: symlink"
# OUTDIR is emptied only when this script made it (it holds the marker below):
# any other existing path, whatever it resolves to, is left alone.
if [ -e "$out" ]; then
	[ -f "$out/.build-lkpi-refs" ] || { echo "build-lkpi-refs: OUTDIR $out exists and is not one this script made (no .build-lkpi-refs): refused" >&2; exit 2; }
fi
rm -rf -- "$out"
mkdir -p -- "$out"
echo "build-lkpi-refs: made by scripts/build-lkpi-refs.sh; emptied on the next run" > "$out/.build-lkpi-refs"
srctop=$(dirname -- "$sysdir")

built=0
for m in linuxkpi linuxkpi_gplv2 linuxkpi_hdmi linuxkpi_video linuxkpi_wlan lindebugfs; do
	[ -d "$sysdir/modules/$m" ] || continue
	mkdir -p -- "$out/$m"
	if env MAKEOBJDIR="$out/$m" "$MAKE" -C "$sysdir/modules/$m" SYSDIR="$sysdir" SRCTOP="$srctop" \
	    WITHOUT_CTF=yes DEBUG_FLAGS= > "$out/$m.log" 2>&1 && [ -f "$out/$m/$m.ko" ]; then
		echo "$out/$m/$m.ko"
		[ "$m" != linuxkpi ] || built=1
	else
		echo "build-lkpi-refs: $m did not build (log $out/$m.log): $(tail -n 3 "$out/$m.log" | tr '\n' ' ')" >&2
	fi
done
[ "$built" = 1 ] || die "linuxkpi.ko did not build from $sysdir (log $out/linuxkpi.log)"
