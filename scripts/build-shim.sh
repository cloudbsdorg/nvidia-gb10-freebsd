#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# build-shim.sh - measure the compile state of NVIDIA's FreeBSD OS
# layer: build TREE/<module> for the running architecture (aarch64 or
# amd64) and summarise the compiler errors.
#
# Usage: scripts/build-shim.sh [--module=nvidia|nvidia-modeset|nvidia-drm|nvidia-linux|nvidia-modeset-linux] [TREE] [LOG]
#   --module the module directory to build: nvidia (the default),
#            nvidia-modeset, nvidia-drm, nvidia-linux (nvidia_linux.ko) or
#            nvidia-modeset-linux (nvidia_modeset_linux.ko). The module may also be named by
#            its bare word as the first argument (nvidia-modeset), the form
#            the README's build recipe uses.
#   TREE      prepared working tree (from scripts/prepare-tree.sh); defaults
#             to ${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}/build/tree
#   LOG       build log to write; defaults to
#             ${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}/logs/build-shim-<UTC stamp>.log
#
# Environment:
#   GB10_WORK work root holding the default TREE and logs/
#   SYSDIR    kernel source sys/ directory; defaults to /usr/src/sys
#   RMOBJ     the RM core object to link in place of NVIDIA's prebuilt
#             blob (scripts/build-rmcore.sh + build-stubs.sh produce
#             $WORK/build/nv-kernel-gb10.o for the nvidia module, and
#             scripts/build-rmcore.sh --core=nvidia-modeset produces
#             $WORK/build/nv-modeset-kernel-aarch64.o on aarch64 or
#             $WORK/build/nv-modeset-kernel-amd64.o on amd64 for the
#             modeset module); defaults to the path for the architecture
#             resolved below. The nvidia-drm module has no RM core of its
#             own and never copies one.
#   GB10_TEST_HOOKS
#             set to 1 to let the test hooks below be taken from the
#             environment; without it they are ignored and the host's own
#             architecture decides
#   GB10_TEST_ARCH
#             test hook: the architecture to build for, aarch64 or amd64;
#             honoured only with GB10_TEST_HOOKS=1, and when it is unset
#             (or the hooks are off) the host's `uname -p` decides. Any
#             other architecture is refused with exit 1, never a fallback
#             to aarch64
#   DRMKMODDIR
#             the drm-kmod source tree nvidia-drm is built against: the
#             tree the running drm.ko was built from. Required for
#             --module=nvidia-drm and NOTHING ELSE: there is no default
#             that guesses (the module's own Makefile defaults to
#             ${HOME}/git/drm-kmod, which is right on no other host), and
#             a DRMKMODDIR that is not an absolute path, is not a
#             directory or holds no linuxkpi_version.mk is refused.
#             The stamp in TREE/<module>/.gb10-sysdir records it, so a
#             changed DRMKMODDIR cleans the objects before the build.
#   BSDSRCTOP
#             the top of the FreeBSD source tree nvidia-drm is built
#             against (the Makefile takes its headers from there, not
#             from the installed /usr/src). Defaults to the parent of
#             SYSDIR. Must be an absolute path.
#
# Exit codes: 0 build OK; 1 usage error, or an unsafe LOG (a symlink, or
# its directory does not resolve under $WORK/logs) or an unsafe $WORK/tmp
# (a symlink, not owned by the current user, or group/other writable), or
# a refused DRMKMODDIR/BSDSRCTOP, or an unsupported architecture (anything
# but aarch64 or amd64);
# 2 TREE/<module> missing, or TREE/.prepared does not say "state done" (an
# incomplete or interrupted prepare-tree.sh run must never be measured);
# 3 build failed: make's exit status was non-zero, the pre-build
# `make clean` (SYSDIR stamp change, see below) failed, or make returned 0
# but left no non-empty TREE/<module>/<module>.ko - "build: OK" prints only
# when this run's module exists, so an inherited MAKEFLAGS=-i/-n can never
# report a build that did not happen (pass-3 u04 #1). The summary
# ("errors: N" and the sorted unique error lines, file:line: error: ...)
# prints on the OK and FAILED paths alike; "build: OK" or
# "build: FAILED (...)" follows it, and the module's size/sha256 prints
# only on the OK path. A stale module
# is removed before make so a failed build can never be summarised from
# an earlier run's artifact. make runs under
# `env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOBJDIR
# -u MAKEOBJDIRPREFIX`, so flags or object-directory overrides leaked from
# a parent make or a CI wrapper cannot change what the build does or where
# its objects go.
#
# SYSDIR stamp: the objects in TREE/<module> are compiled against one
# SYSDIR; silently reusing them after SYSDIR (or its sys/param.h
# __FreeBSD_version) changed once produced an identical nvidia.ko sha256
# across a SYSDIR change (2026-11-18). The SYSDIR path and version are
# recorded in TREE/<module>/.gb10-sysdir; when the recorded stamp differs -
# or is absent while objects of unknown origin are present - `make clean`
# runs before the build. The stamp also records the BSDSRCTOP and the
# DRMKMODDIR of the nvidia-drm module, whose objects are built against
# those two trees' headers. It also records NV_CORE_LINUX_COMPAT and
# NVKMS_CORE_LINUX_COMPAT (the legacy Linux bridge switches), so switching
# either one cleans the objects first.
# The log is never /tmp; scratch files stay under $WORK/tmp.

set -eu

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

# The old name of the RACCT knob is refused before anything else is read.
if [ -n "${GB10_RACCT:-}" ]; then
	echo "build-shim: GB10_RACCT was renamed NVGA_RACCT; set NVGA_RACCT=yes, no or auto" >&2
	exit 1
fi

WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
SYSDIR=${SYSDIR:-/usr/src/sys}

SCRIPTDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$SCRIPTDIR/lib.sh"

# The architecture the OS-layer modules are built for: the running
# architecture, not a fixed one. It is the host's own architecture
# (`uname -p`) unless the test hook GB10_TEST_ARCH says otherwise: the hook
# is taken from the environment only with GB10_TEST_HOOKS=1, validated and
# announced by test_hook, exactly as build-rmcore.sh does it. Without it
# the host decides, whatever the environment says.
HOSTARCH=$(uname -p) || {
	echo "build-shim: cannot read the host architecture with uname -p" >&2
	exit 1
}
ARCH=$(test_hook build-shim GB10_TEST_ARCH "$HOSTARCH") || exit 1
# aarch64 and amd64 are the two architectures FreeBSD names this way (see
# uname -p). Anything else is refused outright: a silent fallback to
# aarch64 would build the wrong object and call it right.
case $ARCH in
aarch64|amd64) ;;
*)
	echo "build-shim: unsupported architecture: $ARCH (aarch64 or amd64)" >&2
	exit 1
	;;
esac
# The make variables for the resolved architecture: MACHINE is FreeBSD's
# machine name and MACHINE_ARCH its C architecture name (arm64/aarch64 on
# aarch64, amd64/amd64 on amd64). Both make runs - the pre-build
# `make clean` and the build itself - take them from here.
case $ARCH in
aarch64)
	MACHINE=arm64
	MACHINE_ARCH=aarch64
	;;
amd64)
	MACHINE=amd64
	MACHINE_ARCH=amd64
	;;
esac

# The module directory to build. Both modules come from the same prepared
# tree and are built the same way; they differ in the directory built, the
# module required at the end, the RM core object swapped in and the RM
# core file it replaces.
MODULE=nvidia
usage() {
	echo "usage: build-shim.sh [--module=nvidia|nvidia-modeset|nvidia-drm|nvidia-linux|nvidia-modeset-linux] [TREE] [LOG]" >&2
}
while [ $# -gt 0 ]; do
	case $1 in
	--module=*)
		MODULE=${1#--module=}
		shift
		;;
	--module)
		if [ $# -lt 2 ]; then
			echo "build-shim: --module needs a module name" >&2
			usage
			exit 1
		fi
		MODULE=$2
		shift 2
		;;
	--)
		shift
		break
		;;
	-*)
		echo "build-shim: unknown option: $1" >&2
		usage
		exit 1
		;;
	*)
		break
		;;
	esac
done
# The module may also be named by its bare word as the first argument: the
# README's build recipe is one line, and "nvidia", "nvidia-modeset" and
# "nvidia-drm" are not plausible TREE paths.
if [ $# -gt 0 ]; then
	case $1 in
	nvidia|nvidia-modeset|nvidia-drm|nvidia-linux|nvidia-modeset-linux)
		MODULE=$1
		shift
		;;
	esac
fi

if [ $# -gt 2 ]; then
	usage
	exit 1
fi

case $MODULE in
nvidia)
	MODDIR=nvidia
	MODKO=nvidia.ko
	RMOBNAME=nv-kernel.o
	# The GB10 core object keeps one name for both architectures:
	# nv-kernel-gb10.o is linked in on aarch64 and on amd64.
	RMOBJDEF=$WORK/build/nv-kernel-gb10.o
	;;
nvidia-modeset)
	MODDIR=nvidia-modeset
	MODKO=nvidia-modeset.ko
	RMOBNAME=nv-modeset-kernel.o
	# The modeset core object is named after the architecture it was
	# built for: nv-modeset-kernel-aarch64.o on aarch64,
	# nv-modeset-kernel-amd64.o on amd64 - the very names
	# scripts/build-rmcore.sh --core=nvidia-modeset writes.
	RMOBJDEF=$WORK/build/nv-modeset-kernel-$ARCH.o
	;;
nvidia-drm)
	# The DRM module has no RM core of its own: it is NVIDIA's own
	# FreeBSD code against drm-kmod, so there is no core object to
	# swap in and none is copied (RMOBNAME stays empty).
	MODDIR=nvidia-drm
	MODKO=nvidia-drm.ko
	RMOBNAME=
	RMOBJDEF=
	;;
nvidia-linux)
	# The Linux compat provider of nvidia.ko: our own BSD
	# module, no RM core.
	MODDIR=nvidia-linux
	MODKO=nvidia_linux.ko
	RMOBNAME=
	RMOBJDEF=
	;;
nvidia-modeset-linux)
	MODDIR=nvidia-modeset-linux
	MODKO=nvidia_modeset_linux.ko
	RMOBNAME=
	RMOBJDEF=
	;;
*)
	echo "build-shim: unknown module: $MODULE (nvidia, nvidia-modeset, nvidia-drm, nvidia-linux or nvidia-modeset-linux)" >&2
	usage
	exit 1
	;;
esac

TREE=${1:-$WORK/build/tree}
STAMP=$(date -u +%Y%m%dT%H%M%SZ)
LOG=${2:-$WORK/logs/build-shim-$STAMP.log}

# The make variables a module needs beyond MACHINE, MACHINE_ARCH and
# SYSDIR. They are held in the positional parameters (one word each, so a
# path with a space stays one argument) and handed to both make runs -
# the pre-build `make clean` and the build itself - because the module's
# Makefile cannot even be parsed without them: it includes
# ${DRMKMODDIR}/linuxkpi_version.mk.
#
# DRMKMODDIR is REQUIRED for nvidia-drm and has no default that guesses:
# the module's own Makefile defaults to ${HOME}/git/drm-kmod, which is
# right on no other host, and a wrong drm-kmod tree builds headers that
# do not match the running drm.ko. BSDSRCTOP defaults to the parent of
# SYSDIR (the FreeBSD source tree that tree lives in).
if [ "$MODULE" = nvidia-drm ]; then
	if [ -z "${DRMKMODDIR:-}" ]; then
		echo "build-shim: DRMKMODDIR is not set: nvidia-drm is built against the drm-kmod source tree (the one the running drm.ko was built from)" >&2
		exit 1
	fi
	case $DRMKMODDIR in
	/*) ;;
	*)
		echo "build-shim: refusing DRMKMODDIR $DRMKMODDIR: it must be an absolute path" >&2
		exit 1
		;;
	esac
	if [ ! -d "$DRMKMODDIR" ]; then
		echo "build-shim: refusing DRMKMODDIR $DRMKMODDIR: not a directory" >&2
		exit 1
	fi
	if [ ! -f "$DRMKMODDIR/linuxkpi_version.mk" ]; then
		echo "build-shim: refusing DRMKMODDIR $DRMKMODDIR: no linuxkpi_version.mk in it" >&2
		exit 1
	fi
	BSDSRCTOP=${BSDSRCTOP:-$(dirname "$SYSDIR")}
	case $BSDSRCTOP in
	/*) ;;
	*)
		echo "build-shim: refusing BSDSRCTOP $BSDSRCTOP: it must be an absolute path" >&2
		exit 1
		;;
	esac
	if [ ! -d "$BSDSRCTOP" ]; then
		echo "build-shim: refusing BSDSRCTOP $BSDSRCTOP: not a directory" >&2
		exit 1
	fi
	set -- "BSDSRCTOP=$BSDSRCTOP" "DRMKMODDIR=$DRMKMODDIR"
else
	set --
fi

if [ ! -d "$TREE/$MODDIR" ]; then
	echo "build-shim: no $TREE/$MODDIR: run scripts/prepare-tree.sh first" >&2
	exit 2
fi

# The TREE must be a COMPLETED prepare-tree.sh run: line 2 of its .prepared
# marker must say "state done" (line 1 names the script and the resolved
# path that wrote it). A marker still saying "state building" belongs to a
# run in flight or an interrupted one; measuring that tree would report a
# half-built state as the real one. Fail closed: an unreadable or missing
# marker is refused too.
if [ ! -f "$TREE/.prepared" ] \
    || [ "$(sed -n '2p' "$TREE/.prepared" 2>/dev/null)" != "state done" ]; then
	echo "build-shim: refusing TREE $TREE: .prepared does not say 'state done': run scripts/prepare-tree.sh" >&2
	exit 2
fi

# LOG may be any path: refuse a symlink, and refuse anything whose
# directory does not resolve (realpath) under $WORK/logs, so the build
# log can never be written through a symlink or outside the work root.
# The rule is log_path_safe in lib.sh, shared with build-firmware.sh.
log_path_safe build-shim "$LOG" || exit 1

# $WORK/tmp must belong to the current user and must not be writable by
# group or other, or scratch files could be planted by someone else.
# stat(1) uses lstat(2) unless given -L, so a symlink to a directory would
# answer the owner/mode check from the LINK ITSELF (its own 0755 mode and
# this user's uid always pass) while TMPDIR then points at the arbitrary -
# possibly 0777, possibly /tmp - target: refuse a symlink before the stat
# (pass-2 u04 #2, same fix as fetch-sources.sh's DESTDIR).
if [ -L "$WORK/tmp" ]; then
	echo "build-shim: refusing $WORK/tmp: symlink" >&2
	exit 1
fi
mkdir -p "$WORK/tmp"
tmpstat=$(stat -f '%u %Lp' "$WORK/tmp") || {
	echo "build-shim: cannot stat $WORK/tmp" >&2
	exit 1
}
tmpowner=${tmpstat%% *}
tmpmode=${tmpstat##* }
uid=$(id -u)
if [ "$tmpowner" != "$uid" ]; then
	echo "build-shim: refusing $WORK/tmp: owned by uid $tmpowner, not $uid" >&2
	exit 1
fi
if [ $((0$tmpmode & 022)) -ne 0 ]; then
	echo "build-shim: refusing $WORK/tmp: group or other writable (mode $tmpmode)" >&2
	exit 1
fi
TMPDIR=$WORK/tmp
export TMPDIR

# SYSDIR stamp (see the header): record which SYSDIR - and which
# __FreeBSD_version from its sys/param.h - the objects in TREE/$MODDIR are
# built against, and clean them when that changes. Reusing objects built
# against an older SYSDIR silently links stale code: on 2026-11-18 a
# SYSDIR change produced a byte-identical nvidia.ko because only the .ko
# was removed, not the objects it was linked from. The stamp lives in
# TREE/$MODDIR; prepare-tree.sh rebuilds TREE from scratch, so a fresh tree
# starts unstamped (and object-free, so no clean is needed).
STAMPFILE=$TREE/$MODDIR/.gb10-sysdir
sysver=$(awk '$1 == "#define" && $2 == "__FreeBSD_version" { print $3; exit }' \
    "$SYSDIR/sys/param.h" 2>/dev/null) || sysver=
[ -n "$sysver" ] || sysver=unknown
# NV_CORE_LINUX_COMPAT and NVKMS_CORE_LINUX_COMPAT (the legacy in-core Linux
# bridge) choose which sources the objects are compiled from; make
# reads them from the environment. They are in the stamp so that switching one
# cleans first: without them an up-to-date native tree relinks the native objects,
# prints "build: OK" and the module has no Linuxulator dependency.
# (The patched Makefiles take the legacy path only for the value "yes", so an
# unset and an empty switch are the same build and the same stamp line.)
# RACCT: the kernel's resource accounting.  <sys/racct.h>
# turns racct_add_cred(), racct_sub_cred() and racct_get_available() into
# inline no-ops unless the module is compiled with RACCT, and NVIDIA's own
# opt_global.h does not carry the kernel's option set.  So the nvidia module
# is compiled with -DRACCT exactly when the kernel has the option (the
# patched Makefile reads NVGA_RACCT=yes), and links the kernel's real
# functions; without it the module says "kernel accounting is unavailable"
# (hw.nvidia.gpu_kernel_accounting 0) and only its own limits apply.
# NVGA_RACCT is yes, no or auto (the default): auto asks the running kernel,
# which has the kern.racct.enable sysctl only when RACCT is compiled in.
# Set it to yes or no to build for a kernel other than the running one.
NVGA_RACCT=${NVGA_RACCT:-auto}
NVGA_RACCT_SRC=$NVGA_RACCT
case $NVGA_RACCT in
yes|no) ;;
auto)
	if /sbin/sysctl -N kern.racct.enable >/dev/null 2>&1; then
		NVGA_RACCT=yes
	else
		NVGA_RACCT=no
	fi
	;;
*)
	echo "build-shim: NVGA_RACCT must be yes, no or auto, not '$NVGA_RACCT'" >&2
	exit 1
	;;
esac
if [ "$MODULE" = nvidia ]; then
	echo "build-shim: RACCT $NVGA_RACCT ($(if [ "$NVGA_RACCT" = yes ]; then echo "the kernel's accounting is linked"; else echo "kernel accounting is unavailable: rctl(8) rules on memorylocked will not apply; NVGA_RACCT=$NVGA_RACCT came from $([ "$NVGA_RACCT_SRC" = auto ] && echo "the running kernel, which has no kern.racct.enable" || echo "the environment"); set NVGA_RACCT=yes to build for a kernel with options RACCT"; fi))"
fi
sysstamp="sysdir $SYSDIR
version $sysver
nv_core_linux_compat ${NV_CORE_LINUX_COMPAT:-}
nvkms_core_linux_compat ${NVKMS_CORE_LINUX_COMPAT:-}
racct $NVGA_RACCT"
# The nvidia-drm module's objects are built against the drm-kmod tree's
# headers and against the FreeBSD source tree BSDSRCTOP points at, so
# both belong in the stamp: a changed one must clean the objects (the
# conftest headers are generated from them) before the build reuses them.
if [ "$MODULE" = nvidia-drm ]; then
	sysstamp="$sysstamp
bsdsrctop $BSDSRCTOP
drmkmoddir $DRMKMODDIR"
fi
# A symlinked stamp would be read from, and written through to, somewhere
# else; refuse it like every other path this script writes.
if [ -L "$STAMPFILE" ]; then
	echo "build-shim: refusing $STAMPFILE: symlink" >&2
	exit 1
fi
oldstamp=$(cat "$STAMPFILE" 2>/dev/null) || oldstamp=
need_clean=0
clean_why=
if [ "$sysver" = unknown ]; then
	# An unreadable sys/param.h cannot prove the objects match: clean
	# always, even when an earlier run left the same "unknown" stamp.
	need_clean=1
	clean_why="$SYSDIR/sys/param.h is unreadable, so the objects cannot be proven to match"
elif [ -n "$oldstamp" ]; then
	if [ "$oldstamp" != "$sysstamp" ]; then
		need_clean=1
		clean_why=
		# name every stamp line that differs: the key is its first word; a key missing on one side is <absent>
		printf '%s\n' "$sysstamp" > "$TMPDIR/stamp-new.$$"
		printf '%s\n' "$oldstamp" > "$TMPDIR/stamp-old.$$"
		for _k in $(awk '{ print $1 }' "$TMPDIR/stamp-new.$$" "$TMPDIR/stamp-old.$$" | sort -u); do
			_n=$(awk -v k="$_k" '$1 == k { f = 1; sub(/^[^ ]* ?/, ""); print; exit } END { if (!f) print "<absent>" }' "$TMPDIR/stamp-new.$$")
			_o=$(awk -v k="$_k" '$1 == k { f = 1; sub(/^[^ ]* ?/, ""); print; exit } END { if (!f) print "<absent>" }' "$TMPDIR/stamp-old.$$")
			[ "$_n" = "$_o" ] || clean_why="$clean_why${clean_why:+; }$_k '$_o' -> '$_n'"
		done
		rm -f "$TMPDIR/stamp-new.$$" "$TMPDIR/stamp-old.$$"
		[ -n "$clean_why" ] || clean_why="the stamp format changed"
	fi
else
	# No stamp: any object already in the tree is of unknown origin.
	for _f in "$TREE/$MODDIR"/*.o "$TREE/$MODDIR"/*.kld "$TREE/$MODDIR"/*.ko; do
		if [ -e "$_f" ]; then
			need_clean=1
			clean_why="no stamp, and objects of unknown origin are in the tree"
			break
		fi
	done
fi
# The linker the build pinned (make.sh exports it as LD) is handed to make
# as a command-line variable: a Makefile or a make default cannot replace it,
# and the record of what linked the module names the linker that ran.
if [ -n "${LD:-}" ]; then
	set -- "LD=$LD" "$@"
fi
# the kernel's RACCT option for the patched nvidia Makefile (see above)
set -- "NVGA_RACCT=$NVGA_RACCT" "$@"
: > "$LOG"
if [ "$need_clean" -eq 1 ]; then
	echo "build-shim: running make clean first: $clean_why"
	crc=0
	env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOBJDIR -u MAKEOBJDIRPREFIX \
	    make -C "$TREE/$MODDIR" \
	    MACHINE="$MACHINE" MACHINE_ARCH="$MACHINE_ARCH" \
	    SYSDIR="$SYSDIR" \
	    "$@" \
	    clean >> "$LOG" 2>&1 || crc=$?
	if [ "$crc" -ne 0 ]; then
		echo "build-shim: FAILED (make clean rc $crc)"
		exit 3
	fi
fi
# Written BEFORE the build: the stamp then always names the SYSDIR the
# objects in the tree - complete or partial - were compiled against.
printf '%s\n' "$sysstamp" > "$STAMPFILE"

# RM core swap - link against the open RM core for the resolved
# architecture (plus the fail-closed stubs) when it has been built;
# otherwise link whatever core object is already in TREE - and SAY which
# object that is by sha256,
# because an earlier run's swap may have replaced NVIDIA's blob and "as-is"
# would misreport what gets linked (pass-2 u04 #3). Only the disposable
# TREE copy of the core object is ever touched; NVIDIA's own file under
# src/ stays pristine.
# A module with an empty RMOBNAME (nvidia-drm, nvidia-linux, nvidia-modeset-linux)
# links no RM core object: nothing is copied into its directory.
if [ -z "$RMOBNAME" ]; then
	echo "note: the $MODULE module has no RM core object; none is linked in"
else
	RMOBJ=${RMOBJ:-$RMOBJDEF}
	if [ -f "$RMOBJ" ]; then
		cp "$RMOBJ" "$TREE/$MODDIR/$RMOBNAME"
		echo "rm core: $RMOBJ -> $TREE/$MODDIR/$RMOBNAME sha256 $(sha256 -q "$TREE/$MODDIR/$RMOBNAME")"
	elif [ "$ARCH" = aarch64 ] && [ "$MODULE" = nvidia ] &&
	    [ "${GB10_SHIM_PASS:-final}" != compile ]; then
		echo "build-shim: missing $RMOBJ. Run scripts/build-stubs.sh after the OS compile pass." >&2
		exit 2
	elif [ -f "$TREE/$MODDIR/$RMOBNAME" ]; then
		echo "rm core: no $RMOBJ: linking the $RMOBNAME already in TREE, sha256 $(sha256 -q "$TREE/$MODDIR/$RMOBNAME")"
	else
		echo "rm core: no $RMOBJ and no $TREE/$MODDIR/$RMOBNAME in TREE: the link will have no RM core object"
	fi
fi

# The build itself: the make variables of the resolved architecture
# (MACHINE/MACHINE_ARCH), -k so every file gets a verdict. Build in
# TREE/$MODDIR itself, not an object directory: with
# MAKEOBJDIR + the obj target, the module's Makefile's stdarg.h symlink and
# the kmod link are made in the object directory, where the compiler does
# not find them (nv_stdarg.h:36: 'stdarg.h' file not found).
# The tree is disposable (prepare-tree.sh rebuilds it from scratch on every
# run), so in-tree objects are fine.
# Remove any stale module first: a failed make must never leave an
# earlier run's artifact behind for the summary to report. Keep make's
# exit status instead of discarding it with "|| true". env -u strips the
# inherited make variables (pass-3 u04 #1): a MAKEFLAGS=-i/-n leaked from
# a parent make or a CI wrapper would otherwise turn a failed or dry-run
# build into an exit 0, and MAKEOBJDIR(PREFIX) would move the objects
# away from the tree that gets summarised.
rm -f "$TREE/$MODDIR/$MODKO"
rc=0
env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOBJDIR -u MAKEOBJDIRPREFIX \
    make -C "$TREE/$MODDIR" -k \
    MACHINE="$MACHINE" MACHINE_ARCH="$MACHINE_ARCH" \
    SYSDIR="$SYSDIR" \
    "$@" \
    all >> "$LOG" 2>&1 || rc=$?

# summarise - print "errors: N" and the sorted unique ' error: ' lines of
# LOG with their file:line prefixes.
# Time:  O(L log L) for L log lines (grep pass, then sort -u).
# Space: O(E) for E error lines held by sort.
summarise() {
	_n=$(grep -c ' error: ' "$LOG" || true)
	printf 'errors: %s\n' "${_n:-0}"
	if [ "${_n:-0}" -gt 0 ]; then
		grep ' error: ' "$LOG" | sort -u
	fi
}

echo "log: $LOG"
summarise
if [ "$rc" -ne 0 ]; then
	echo "build: FAILED (make rc $rc)"
	exit 3
fi
# "build: OK" requires positive evidence: a non-empty module produced by
# THIS run (the stale one was removed before make). Without this gate a
# make that exits 0 while building nothing - an inherited MAKEFLAGS=-i/-n
# that reached it, or a Makefile regression - reports a build that did not
# happen (pass-3 u04 #1).
if [ ! -s "$TREE/$MODDIR/$MODKO" ]; then
	echo "build: FAILED (no $MODKO)"
	exit 3
fi
echo "build: OK"
echo "$MODKO: $(stat -f %z "$TREE/$MODDIR/$MODKO") bytes, sha256 $(sha256 -q "$TREE/$MODDIR/$MODKO")"
exit 0
