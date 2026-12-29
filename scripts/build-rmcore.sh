#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# build-rmcore.sh - build NVIDIA's open RM core (src/nvidia of
# open-gpu-kernel-modules 580.178.04, MIT) as a FreeBSD object for the
# running architecture (aarch64 or amd64), to replace the prebuilt
# nv-kernel.o in the OS-layer tree. The same script builds the open
# modeset core (src/nvidia-modeset), which replaces NVIDIA's prebuilt
# nv-modeset-kernel.o.
#
# Usage: scripts/build-rmcore.sh [--core=nvidia|nvidia-modeset] [OUT] [LOG]
#   --core   the core to build: nvidia (the RM core, the default) or
#            nvidia-modeset (the open modeset core). The core may also be
#            named by its bare word as the first argument
#            (nvidia-modeset), the form the README's build recipe uses.
#   OUT   where to copy the built object; defaults to
#         ${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}/build/nv-kernel-<arch>.o (nvidia)
#         or .../build/nv-modeset-kernel-<arch>.o (nvidia-modeset), where
#         <arch> is aarch64 or amd64, the architecture built for
#   LOG   gmake output log; defaults to
#         ${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}/logs/build-rmcore-<core>-<UTC>.log
#
# Environment:
#   GB10_WORK work root holding sources/, build/, logs/ and tmp/; it must
#             be an ABSOLUTE path (the build cd's into the copied tree
#             before it writes the marker and OUT)
#   RMCORE_JOBS  positive cap on parallel compilation (default half the CPUs).
#   GB10_TEST_HOOKS
#             set to 1 to let the four test hooks below be taken from the
#             environment; without it they are ignored and the repo's own
#             SOURCES, ogkm patches and the fixed gmake are used
#   SOURCES   test hook: pin file with ogkm_commit; defaults to <repo>/SOURCES
#   GMAKE     test hook: gmake to run; defaults to /usr/local/bin/gmake
#   OGKM_PATCHES test hook: a patch directory (a series file and the diffs
#               it names) to apply to the build copy; defaults to
#               <repo>/patches/ogkm, whose required core/01-build.diff must
#               be present (a patch dir without it exits 1)
#   GB10_TEST_ARCH
#             test hook: architecture to build for, aarch64 or amd64;
#             honoured only with GB10_TEST_HOOKS=1, and when it is unset
#             (or the hooks are off) the host's `uname -p` decides. Any
#             other architecture is refused with exit 1, never a fallback
#             to aarch64
#
# A hook in use must be one word of [A-Za-z0-9_./-] and is announced on
# stderr as "build-rmcore: test hook <NAME> in use".
#
# Copies the pinned source checkout
# $GB10_WORK/sources/open-gpu-kernel-modules-580.178.04 to
# $GB10_WORK/build/ogkm, first checking with git that the checkout is at
# SOURCES' ogkm_commit, that its tracked tree is clean at that commit, and
# that it holds no untracked or ignored file that would ride along in the
# copy (refusing otherwise). build/ogkm must resolve strictly under
# $GB10_WORK/build and must not be a symlink (safe_build_dir in
# scripts/lib.sh); an existing build/ogkm is
# replaced only when its .gb10-ogkm marker's first line names this script
# and that exact resolved path; any other directory is refused and left
# untouched. The marker's second line says "state building" until the
# object is built, then is rewritten to "state done" via a temp file and
# mv(1). Every
# series of $OGKM_PATCHES is then applied to the copy in the order of its
# series file, after a header check refuses any patch whose ---/+++ paths are
# absolute or hold a .. component (on
# failure the patch name is printed and the script exits 1, exactly like
# prepare-tree.sh does). This run's scratch is an unpredictable mktemp(1)
# directory under $GB10_WORK/tmp and TMPDIR points at it. Then builds
# src/$CORE with TARGET_OS=FreeBSD
# and TARGET_ARCH set for the architecture resolved below (aarch64 stays
# aarch64; amd64 is built as OGKM's x86_64), CFLAGS passed
# through the environment as '-Wall -mbranch-protection=standard' on
# aarch64, so every core object carries the BTI/PAC GNU property note (see
# the gmake call below for why it must be the environment), and as just
# '-Wall' on amd64, where the branch-protection flag does not apply, plus
# a neutral build stamp,
# NV_BUILD_USER=cloudbsd and
# NV_BUILD_HOST=build (both `?=` in utils.mk), so no internal user or host
# name is embedded in the object, and copies
# _out/FreeBSD_aarch64/$COREOBJ (aarch64) or
# _out/FreeBSD_x86_64/$COREOBJ (amd64)
# to OUT. Prints OUT's size and sha256, and — when a prepared OS-layer tree
# with objects exists ($GB10_WORK/build/tree/$CORE/*.o) — the number of
# symbols undefined in OUT that the OS layer does not define (for the
# modeset core the tree's own nv-modeset-kernel.o is one of those objects
# once the tree has been built against the core, so the number then reads
# 0). Exits 1 if
# gmake fails, produces no object, or — on aarch64 only — produces an
# object WITHOUT the
# AArch64 BTI property note (FreeBSD 16 arm64 links every kmod with
# -zbti-report=error, so such an object can never link into nvidia.ko:
# the check happens here, before the marker says "state done", not later
# in another script). An unsupported architecture is refused with exit 1
# as well; it never falls back to aarch64. Nothing is written outside
# $GB10_WORK
# (and an explicit OUT/LOG) and /tmp is never used.

set -eu

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

# a cap of more than six digits is far above any core count and would not
# survive the shell's own comparison
case ${RMCORE_JOBS-1} in
''|0*|*[!0-9]*|???????*)
	echo "build-rmcore: RMCORE_JOBS must be a positive decimal integer of at most six digits" >&2
	exit 1 ;;
esac

OGKMDIR=open-gpu-kernel-modules-580.178.04
WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
# GB10_WORK must be an ABSOLUTE path: the build below cd's into the copied
# tree and writes $BUILDDIR/$MARKER.new and $OUT relative to the new
# directory, so a relative work root turns a good build into a failure at
# the redirect (and leaves the scratch behind). Refusing beats
# absolutising, and it closes the leading-'-' case as well: a work root
# beginning with '-' would be read as an option by rm(1) and head(1).
case $WORK in
/*) ;;
*)
	echo "build-rmcore: GB10_WORK must be an absolute path: $WORK" >&2
	exit 1
	;;
esac
SRC=$WORK/sources/$OGKMDIR
BUILDDIR=$WORK/build/ogkm
MARKER=.gb10-ogkm

# The core to build. Both cores come from the same pinned checkout and are
# built with the same flags; they differ in the directory built, the object
# produced, the default OUT and the Makefile that must not strip the
# property note. The ogkm Makefile patch (core/01-build.diff) is
# required for the nvidia core only: src/nvidia/Makefile strips
# .note.gnu.property, src/nvidia-modeset/Makefile does not.
CORE=nvidia
usage() {
	echo "usage: build-rmcore.sh [--core=nvidia|nvidia-modeset] [OUT] [LOG]" >&2
}
while [ $# -gt 0 ]; do
	case $1 in
	--core=*)
		CORE=${1#--core=}
		shift
		;;
	--core)
		if [ $# -lt 2 ]; then
			echo "build-rmcore: --core needs a core name" >&2
			usage
			exit 1
		fi
		CORE=$2
		shift 2
		;;
	--)
		shift
		break
		;;
	-*)
		echo "build-rmcore: unknown option: $1" >&2
		usage
		exit 1
		;;
	*)
		break
		;;
	esac
done
# The core may also be named by its bare word as the first argument: the
# README's build recipe is one line, and "nvidia" and "nvidia-modeset" are
# not plausible OUT paths.
if [ $# -gt 0 ]; then
	case $1 in
	nvidia|nvidia-modeset)
		CORE=$1
		shift
		;;
	esac
fi

if [ $# -gt 2 ]; then
	usage
	exit 1
fi

case $CORE in
nvidia)
	COREDIR=src/nvidia
	COREOBJ=nv-kernel.o
	OSOBJDIR=$WORK/build/tree/nvidia
	REQPATCH=core/01-build.diff
	;;
nvidia-modeset)
	COREDIR=src/nvidia-modeset
	COREOBJ=nv-modeset-kernel.o
	OSOBJDIR=$WORK/build/tree/nvidia-modeset
	REQPATCH=
	;;
*)
	echo "build-rmcore: unknown core: $CORE (nvidia or nvidia-modeset)" >&2
	usage
	exit 1
	;;
esac

SCRIPTDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$SCRIPTDIR/.." && pwd)
. "$SCRIPTDIR/lib.sh"
# SOURCES decides which commit the build must be at and GMAKE is the program
# that compiles it, so both are test hooks: taken from the environment only
# with GB10_TEST_HOOKS=1, validated and announced by test_hook. Without it
# the repo's own SOURCES and the fixed gmake are used, whatever the
# environment says.
SOURCESFILE=$(test_hook build-rmcore SOURCES "$REPO/SOURCES") || exit 1
GMAKE=$(test_hook build-rmcore GMAKE /usr/local/bin/gmake) || exit 1
# OGKM_PATCHES decides which patches enter the build copy, so it is a test
# hook like SOURCES and GMAKE: taken from the environment only with
# GB10_TEST_HOOKS=1, validated and announced by test_hook. Without it the
# repo's own patches are used, whatever the environment says.
OGKMPATCHDIR=$(test_hook build-rmcore OGKM_PATCHES "$REPO/patches/ogkm") || exit 1
# GB10_TEST_ARCH decides the architecture the core is built for, so it is
# a test hook like SOURCES and GMAKE: taken from the environment only with
# GB10_TEST_HOOKS=1, validated and announced by test_hook. Without it the
# host's own architecture decides, whatever the environment says.
HOSTARCH=$(uname -p) || {
	echo "build-rmcore: cannot read the host architecture with uname -p" >&2
	exit 1
}
ARCH=$(test_hook build-rmcore GB10_TEST_ARCH "$HOSTARCH") || exit 1
# aarch64 and amd64 are the two architectures FreeBSD names this way (see
# uname -p). Anything else is refused outright: a silent fallback to
# aarch64 would build the wrong object and call it right.
case $ARCH in
aarch64|amd64) ;;
*)
	echo "build-rmcore: unsupported architecture: $ARCH (aarch64 or amd64)" >&2
	exit 1
	;;
esac
# The default OUT names the object by the architecture it was built for:
# nv-kernel-amd64.o / nv-modeset-kernel-amd64.o on amd64,
# nv-kernel-aarch64.o / nv-modeset-kernel-aarch64.o on aarch64.
case $CORE in
nvidia) OUTDEF=$WORK/build/nv-kernel-$ARCH.o ;;
nvidia-modeset) OUTDEF=$WORK/build/nv-modeset-kernel-$ARCH.o ;;
esac
# The build settings that differ between the two architectures.
# TARGET_ARCH is OGKM's own name for the architecture: amd64 is built as
# x86_64, and the object then lands in _out/FreeBSD_x86_64/. On aarch64
# every core object must carry the BTI/PAC property note, which is what
# -mbranch-protection=standard puts there; on amd64 the flag has no
# meaning, so CFLAGS carries only -Wall.
# LD_TARGET_EMULATION_FLAG_FreeBSD_aarch64 tells utils.mk which emulation
# ld.lld must use: utils.mk has entries for FreeBSD/x86 and
# FreeBSD/x86_64 but none for FreeBSD/aarch64, so the ld.lld -r
# --format=binary link of the modeset core's shader blobs would fail with
# "target emulation unknown". It is passed for the nvidia core too, which
# has no such link: harmless. On amd64 it is not passed at all: utils.mk
# already carries FreeBSD_x86_64/elf_x86_64_fbsd, and the aarch64 flag
# has nothing to say there.
case $ARCH in
aarch64)
	OGKM_TARGET_ARCH=aarch64
	OGKM_OUTDIR=FreeBSD_aarch64
	OGKM_CFLAGS='-Wall -mbranch-protection=standard'
	;;
amd64)
	OGKM_TARGET_ARCH=x86_64
	OGKM_OUTDIR=FreeBSD_x86_64
	OGKM_CFLAGS='-Wall'
	;;
esac
# The ogkm Makefile patch is load-bearing for the nvidia core: it drops the
# objcopy step that removes .note.gnu.property, without which the BTI/PAC
# property notes this build exists to produce are stripped back out of the
# object. Require it to be present up front (for that core only; the
# modeset core's Makefile does not strip the note); that it applies is
# enforced by apply_patches below (exit 1 on failure).
if [ -n "$REQPATCH" ] && [ ! -f "$OGKMPATCHDIR/$REQPATCH" ]; then
	echo "build-rmcore: required patch missing: $OGKMPATCHDIR/$REQPATCH" >&2
	exit 1
fi

OUT=${1:-$OUTDEF}
LOG=${2:-$WORK/logs/build-rmcore-$CORE-$(date -u +%Y%m%dT%H%M%SZ).log}
# The build below cd's into the copied tree; a relative OUT/LOG must still
# resolve against the caller's directory, so make both absolute now.
case $OUT in /*) ;; *) OUT=$PWD/$OUT ;; esac
case $LOG in /*) ;; *) LOG=$PWD/$LOG ;; esac
# Scratch under an unpredictable mktemp(1) name: a fixed $$-suffixed path
# is guessable, and a symlink planted at it would redirect every scratch
# write. TMPDIR follows the scratch dir, so any child's temp files land
# there too and never in /tmp.
mkdir -p "$WORK/tmp"
SCRATCH=$(mktemp -d "$WORK/tmp/build-rmcore.XXXXXXXX") || {
	echo "build-rmcore: cannot create scratch dir under $WORK/tmp" >&2
	exit 1
}
TMPDIR=$SCRATCH
export TMPDIR

# cleanup - remove this run's scratch dir on exit. The case guard pins the
# rm -rf to the mktemp name shape under $WORK/tmp, so even a clobbered
# SCRATCH cannot reach anything else.
# Time:  O(1) (a handful of files).
# Space: O(1).
cleanup() {
	case $SCRATCH in
	"$WORK"/tmp/build-rmcore.????????)
		rm -rf "$SCRATCH"
		;;
	esac
}
# EXIT always runs cleanup; INT/TERM exit with the conventional 128+n
# status so the trap cannot clean up and then let the build carry on.
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# The source checkout must be at the commit SOURCES pins, before anything
# is copied or built.
if [ ! -f "$SOURCESFILE" ]; then
	echo "build-rmcore: missing SOURCES file: $SOURCESFILE" >&2
	exit 1
fi
want_commit=$(sources_get "$SOURCESFILE" ogkm_commit) || {
	echo "build-rmcore: SOURCES: no ogkm_commit" >&2
	exit 1
}
if [ ! -d "$SRC" ]; then
	echo "build-rmcore: run scripts/fetch-sources.sh first ($SRC missing)" >&2
	exit 1
fi
# git_safe, like every git call here: a leaked GIT_DIR must not answer for
# a decoy repository while the clean-tree checks look at the real one.
got_commit=$(git_safe git -C "$SRC" rev-parse HEAD 2>/dev/null) || {
	echo "build-rmcore: $SRC is not a git checkout" >&2
	exit 1
}
if [ "$got_commit" != "$want_commit" ]; then
	echo "build-rmcore: commit mismatch for $SRC: SOURCES pins $want_commit, checkout is at $got_commit" >&2
	exit 1
fi
# The pinned commit alone is not evidence: the tracked tree must also match
# HEAD, or what is copied and built is not the pin. Shared with
# fetch-sources.sh, which checks the same checkout (scripts/lib.sh).
git_tree_is_clean build-rmcore git "$SRC" || exit 1
# The copy must be exactly the pin: refuse untracked or ignored files too,
# which a recursive copy would silently carry into the build.
git_tree_has_no_extra_files build-rmcore git "$SRC" || exit 1

# Path safety before anything destructive: BUILDDIR must resolve strictly
# under $WORK/build, must not be a symlink, and must carry the $MARKER file
# if it already exists (safe_build_dir, scripts/lib.sh).
safe_build_dir "$BUILDDIR" "$MARKER" || exit 1
# Replace an existing BUILDDIR only if this script made it: the marker's
# first line must name this script and this exact resolved path; any other
# directory is refused and left untouched.
if [ -e "$BUILDDIR" ]; then
	BRES=$(realpath "$BUILDDIR" 2>/dev/null) || BRES=
	mfirst=$(head -n 1 "$BUILDDIR/$MARKER" 2>/dev/null) || mfirst=
	if [ "$mfirst" != "gb10 build-rmcore.sh $BRES" ]; then
		echo "build-rmcore: refusing to replace $BUILDDIR: $MARKER does not begin with 'gb10 build-rmcore.sh $BRES'" >&2
		exit 1
	fi
	rm -rf "$BUILDDIR"
fi
mkdir -p "$BUILDDIR" "$(dirname "$LOG")"
BRES=$(realpath "$BUILDDIR") || {
	echo "build-rmcore: cannot resolve $BUILDDIR" >&2
	exit 1
}
# Mark the copy first, so an interrupted run can still be replaced: line 1
# says who wrote the marker and where it stands, line 2 says "state
# building"; rewritten to "state done" via a temp file and mv(1) once the
# object is built.
printf 'gb10 build-rmcore.sh %s\nstate building\n' "$BRES" > "$BUILDDIR/$MARKER"
cp -R "$SRC"/. "$BUILDDIR"/

# apply_patches - apply the series of $OGKMPATCHDIR to the build copy
# (apply_series in scripts/lib.sh): in the order of its series file, after
# refusing any patch whose ---/+++ header paths are absolute or hold a ..
# component (patch -p0 would follow them out of the copy); on the first
# failure, name the patch and exit 1, exactly like prepare-tree.sh does.
# Time:  O(P) patch(1) runs for P series entries; each header scan is linear
#        in the patch file's lines, each run linear in the size of the file
#        it patches (patch(1) internals).
# Space: O(P) lines in two scratch files in the build copy.
apply_patches() {
	apply_series build-rmcore "$OGKMPATCHDIR" "$BUILDDIR" || exit 1
}
apply_patches
# The BTI/PAC property notes are what -zbti-report=error checks, so a tree in
# which the core's Makefile still strips them would build an object that
# cannot link. Refuse it here rather than after a long build.
if grep -q -- '--remove-section=.note.gnu.property' "$BUILDDIR/$COREDIR/Makefile"; then
	echo "build-rmcore: $COREDIR/Makefile still strips .note.gnu.property after patching" >&2
	exit 1
fi

# Half the CPUs, at least one.
JOBS=$(sysctl -n hw.ncpu)
JOBS=$((JOBS / 2))
if [ "$JOBS" -lt 1 ]; then
	JOBS=1
fi
if [ "${RMCORE_JOBS:-$JOBS}" -lt "$JOBS" ]; then
	JOBS=$RMCORE_JOBS
fi

cd "$BUILDDIR/$COREDIR"
# CFLAGS goes through the environment, never the gmake command line:
# utils.mk is `CFLAGS ?= -Wall` with `+=` appends after it, so an
# environment CFLAGS keeps every core flag and adds
# -mbranch-protection=standard on aarch64 (BTI+PAC property notes in every
# object, which the -zbti-report=error kmod link on FreeBSD 16 arm64
# requires), while a command-line CFLAGS would replace all of NVIDIA's
# flags. On amd64 CFLAGS is just '-Wall': the branch-protection flag is an
# AArch64 notion and has no meaning there.
# The AArch64 emulation flag (see the per-architecture settings above)
# travels as a gmake variable, and only on aarch64: utils.mk already
# carries FreeBSD_x86_64/elf_x86_64_fbsd for amd64, so the aarch64 flag
# has nothing to say there. It is left out of the argument list on amd64
# rather than passed empty - an empty gmake argument is an error ("make:
# *** empty variable name"). $1 and $2 were consumed by the argument
# parsing above and are not used again, so the list may be rebuilt here.
set --
if [ "$ARCH" = aarch64 ]; then
	set -- "LD_TARGET_EMULATION_FLAG_FreeBSD_aarch64=aarch64elf"
fi
if ! env -u MAKEFLAGS -u GNUMAKEFLAGS -u MFLAGS -u MAKELEVEL \
	CFLAGS="$OGKM_CFLAGS" \
	nice -n 10 "$GMAKE" -j"$JOBS" \
	TARGET_OS=FreeBSD TARGET_ARCH="$OGKM_TARGET_ARCH" \
	CC=cc CXX=c++ LD=ld.lld OBJCOPY=llvm-objcopy \
	NV_BUILD_USER=cloudbsd NV_BUILD_HOST=build \
	"$@" > "$LOG" 2>&1; then
	echo "build-rmcore: gmake failed; see $LOG" >&2
	exit 1
fi

OBJ=_out/$OGKM_OUTDIR/$COREOBJ
if [ ! -f "$OBJ" ]; then
	echo "build-rmcore: gmake exited 0 but $BUILDDIR/$COREDIR/$OBJ is missing; see $LOG" >&2
	exit 1
fi

# Positive evidence of branch protection before the marker may say "state
# done" (pass-3 u09 #2): FreeBSD 16 arm64 links every kmod with
# -zbti-report=error, so an object without the AArch64 BTI property note
# cannot link into nvidia.ko at all - and the failure would otherwise
# surface in another script, after this one had already claimed the core
# was ready. The note is checked case-insensitively: readelf prints it as
# "aarch64 feature: BTI, PAC, GCS" (LLVM 21) or "AArch64 feature: ..."
# (older tools), and both spellings must be accepted. The check belongs to
# aarch64 alone: amd64 objects carry no such note and need none.
if [ "$ARCH" = aarch64 ]; then
	if ! readelf -n "$OBJ" 2>/dev/null | grep -qi 'AArch64 feature: BTI'; then
		echo "build-rmcore: $OBJ lacks the AArch64 BTI property note; rebuild with -mbranch-protection=standard and keep .note.gnu.property" >&2
		exit 1
	fi
fi

# The build copy is complete: rewrite the marker to "state done" via a temp
# file and mv(1), so no reader ever sees "done" on a half-built copy or a
# half-written marker.
{
	printf 'gb10 build-rmcore.sh %s\n' "$BRES"
	printf 'state done\n'
} > "$BUILDDIR/$MARKER.new"
mv "$BUILDDIR/$MARKER.new" "$BUILDDIR/$MARKER"

mkdir -p "$(dirname "$OUT")"
cp "$OBJ" "$OUT"
printf '%s: %s bytes, sha256 %s\n' "$COREOBJ" \
	"$(stat -f %z "$OUT")" "$(sha256 -q "$OUT")"
# Under set -e a failing command substitution would exit here, after a good
# build; report it instead (the symbol check is in kmod_symbols_test.sh).
if _n=$(count_missing "$OUT" "$OSOBJDIR" "$SCRATCH"); then
	[ -n "$_n" ] && printf 'undefined not in OS layer: %s\n' "$_n"
else
	echo "build-rmcore: note: could not count undefined symbols against the OS layer (no OS-layer objects yet?)"
fi
echo "build-rmcore: $OUT ready (log: $LOG)"
