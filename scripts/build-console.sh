#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# build-console.sh - build vt_share.ko (the vt(4) backend that shares the
# console between outputs) and nvidia_console.ko (the NVIDIA provider that
# registers every lit head with it).
#
# Usage: scripts/build-console.sh [-h|--help] [LOG]
#   LOG       build log to write; it must resolve under
#             ${GB10_WORK:-<repo>/work}/logs; defaults to
#             ${GB10_WORK:-<repo>/work}/logs/build-console-<UTC stamp>.log
#
# Environment:
#   GB10_WORK work root holding build/tree (from scripts/prepare-tree.sh) and logs/
#   SYSDIR    kernel source sys/ directory; defaults to /usr/src/sys
#   NM        the nm(1) used to check the exports; defaults to /usr/bin/nm
#
# nvidia_console.ko is a client of the NVKMS KAPI, so it is built against
# the patched NVIDIA headers in $GB10_WORK/build/tree/common/inc.  Run
# scripts/prepare-tree.sh first.  Both modules are only built, never loaded.
#
# Exit codes: 0 build OK; 1 usage error, missing input or unsafe path;
# 3 build failed: make's exit status was non-zero, a module is missing or
# empty, or a module was not linked by the base LLD.

set -eu

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
LC_ALL=C
LD=/usr/bin/ld
OBJCOPY=/usr/bin/objcopy
export PATH LC_ALL LD OBJCOPY

WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
SYSDIR=${SYSDIR:-/usr/src/sys}

SCRIPTDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$SCRIPTDIR/.." && pwd -P)
. "$SCRIPTDIR/lib.sh"

EXIT_OK=0
EXIT_USAGE=1
EXIT_BUILD=3

usage() {
	cat <<EOF2
usage: build-console.sh [-h|--help] [LOG]

  LOG   build log to write; it must resolve under
        ${WORK}/logs
        default: ${WORK}/logs/build-console-<UTC stamp>.log

Builds vt_share.ko and nvidia_console.ko into ${WORK}/build.
nvidia_console.ko needs ${WORK}/build/tree (scripts/prepare-tree.sh).
EOF2
}

case ${1:-} in
-h|--help)
	usage
	exit $EXIT_OK
	;;
esac

STAMP=$(date -u +%Y%m%dT%H%M%SZ)
LOG=${1:-$WORK/logs/build-console-$STAMP.log}

for d in "$REPO/src/vt-share" "$REPO/src/nvidia-console"; do
	[ -d "$d" ] || { echo "build-console: no $d" >&2; exit $EXIT_USAGE; }
done
KAPIINC=$WORK/build/tree/common/inc
if [ ! -f "$KAPIINC/nvkms-kapi.h" ]; then
	echo "build-console: no $KAPIINC/nvkms-kapi.h: run scripts/prepare-tree.sh first" >&2
	exit $EXIT_USAGE
fi
NV_VERSION=$(sources_get "$REPO/SOURCES" ogkm_tag) || {
	echo "build-console: no ogkm_tag in $REPO/SOURCES" >&2
	exit $EXIT_USAGE
}

mkdir -p -- "$WORK/logs" "$WORK/build"
log_path_safe build-console "$LOG" || exit $EXIT_USAGE

if [ -L "$WORK/tmp" ]; then
	echo "build-console: refusing $WORK/tmp: symlink" >&2
	exit $EXIT_USAGE
fi
mkdir -p "$WORK/tmp"
SCRATCH=$(mktemp -d "$WORK/tmp/build.XXXXXXXX") || {
	echo "build-console: cannot make a scratch directory in $WORK/tmp" >&2
	exit $EXIT_USAGE
}
TMPDIR=$SCRATCH
export TMPDIR
trap 'rm -rf -- "$SCRATCH"' EXIT INT TERM

# bsd.kmod.mk builds in the directory it runs in: copy the sources so the
# checkout keeps no build output.
SRC=$WORK/build/console
rm -rf -- "$SRC"
mkdir -p -- "$SRC"
cp -R -- "$REPO/src/vt-share" "$SRC/vt-share"
cp -R -- "$REPO/src/nvidia-console" "$SRC/nvidia-console"

LOGDIR=$(dirname -- "$LOG")
LOGWORK=$LOGDIR/.build-console.$$.log
( set -C; : > "$LOGWORK" ) 2>/dev/null || {
	echo "build-console: cannot write $LOGWORK" >&2
	exit $EXIT_USAGE
}

# make runs with an empty environment: nothing the caller exported can
# change what is built.
run_make() {
	env -i PATH="$PATH" LC_ALL=C TMPDIR="$TMPDIR" LD="$LD" \
	    OBJCOPY="$OBJCOPY" /usr/bin/make -C "$1" SYSDIR="$SYSDIR" \
	    all
}
rc=0
run_make "$SRC/vt-share" >> "$LOGWORK" 2>&1 || rc=$?
if [ "$rc" -eq 0 ]; then
	env -i PATH="$PATH" LC_ALL=C TMPDIR="$TMPDIR" LD="$LD" \
	    OBJCOPY="$OBJCOPY" /usr/bin/make -C "$SRC/nvidia-console" \
	    SYSDIR="$SYSDIR" KAPIINC="$KAPIINC" NV_VERSION="$NV_VERSION" \
	    all >> "$LOGWORK" 2>&1 || rc=$?
fi
mv -f -- "$LOGWORK" "$LOG"

echo "log: $LOG"
if [ "$rc" -ne 0 ]; then
	echo "build: FAILED (make rc $rc)"
	exit $EXIT_BUILD
fi

NM=${NM:-/usr/bin/nm}

# nvidia_console.ko must resolve every vt_share symbol it uses: a module
# keeps its symbols local unless the Makefile exports them, and an
# unresolved one fails at kldload, not at build.  Checked on the built
# files, before anything is published.
check_exports() {
	_undef=$("$NM" -u "$SRC/nvidia-console/nvidia_console.ko") ||
	    { echo "$NM failed on $SRC/nvidia-console/nvidia_console.ko; check that NM names a working nm and that the module built"; return 1; }
	_def=$("$NM" "$SRC/vt-share/vt_share.ko") ||
	    { echo "$NM failed on $SRC/vt-share/vt_share.ko; check that NM names a working nm and that the module built"; return 1; }
	_used=$(printf '%s\n' "$_undef" | awk '$2 ~ /^(vsc_|vt_share_)/ { print $2 }')
	[ -n "$_used" ] || { echo "nm found no vt_share symbol in nvidia_console.ko"; return 1; }
	_unresolved=
	for _sym in $_used; do
		printf '%s\n' "$_def" | grep -q " [TDB] $_sym\$" || _unresolved="$_unresolved $_sym"
	done
	[ -z "$_unresolved" ] || { echo "vt_share.ko does not export:$_unresolved; add it to EXPORT_SYMS in src/vt-share/Makefile"; return 1; }
	return 0
}

for m in vt_share:vt-share nvidia_console:nvidia-console; do
	name=${m%%:*}
	dir=${m##*:}
	ko=$SRC/$dir/$name.ko
	if [ ! -s "$ko" ]; then
		echo "build: FAILED (no $name.ko)"
		exit $EXIT_BUILD
	fi
	# The base linker must have linked it: a GNU ld .ko builds but does
	# not load.
	readelf -p .comment "$ko" 2>/dev/null | grep -q 'Linker: LLD' || {
		echo "build: FAILED ($name.ko was not linked by LLD)"
		exit $EXIT_BUILD
	}
done
if ! reason=$(check_exports); then
	echo "build: FAILED ($reason)"
	exit $EXIT_BUILD
fi
for m in vt_share:vt-share nvidia_console:nvidia-console; do
	name=${m%%:*}
	dir=${m##*:}
	ko=$SRC/$dir/$name.ko
	out=$WORK/build/$name.ko
	outwork=$WORK/build/.$name.$$.ko
	( set -C; : > "$outwork" ) 2>/dev/null || {
		echo "build: FAILED (cannot write $outwork)"
		exit $EXIT_BUILD
	}
	cp -- "$ko" "$outwork" || { rm -f -- "$outwork"; echo "build: FAILED (cannot copy $name.ko)"; exit $EXIT_BUILD; }
	chmod 555 "$outwork"
	mv -f -- "$outwork" "$out"
	echo "$name.ko: $(stat -f %z "$out") bytes, sha256 $(sha256 -q "$out")"
done
echo "build: OK"
exit $EXIT_OK
