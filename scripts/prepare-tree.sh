#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prepare-tree.sh - build the port working tree: NVIDIA's pristine src/ plus
# ports-style patches (one unified diff per changed source file).
#
# Usage: scripts/prepare-tree.sh [TREE]
#   TREE      working tree to build; defaults to
#             ${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}/build/tree
#
# Environment:
#   GB10_WORK work root holding sources/ and the default TREE
#   GB10_TEST_HOOKS
#             set to 1 to let the two test hooks below be taken from the
#             environment; without it they are ignored and the repo's own
#             files are used
#   PATCHES   test hook: directory of patch-* files; defaults to <repo>/patches
#   SOURCES   test hook: pin file with nvidia_freebsd_sha256; defaults to
#             <repo>/SOURCES
#
# A hook in use must be one word of [A-Za-z0-9_./-] and is announced on
# stderr as "prepare-tree: test hook <NAME> in use".
#
# The source tarball is
# ${GB10_WORK}/sources/NVIDIA-FreeBSD-x86_64-580.178.04.tar.xz (fetched and
# checksum-verified by scripts/fetch-sources.sh); this script re-verifies its
# sha256 against SOURCES before extracting, and exits 1 on a mismatch without
# touching TREE. Only <topdir>/src/ and <topdir>/firmware/ are extracted:
# src/ with two leading components stripped, so the tree holds TREE/nvidia,
# TREE/common, ..., and firmware/ with one stripped, so the tree holds
# TREE/firmware/gsp_ga10x (the GSP firmware images and their firmware(9)
# kmod Makefiles). Every run rebuilds
# from scratch: TREE must be a real directory strictly under $WORK/build
# (never $WORK/build itself, never a symlink - safe_build_dir in
# scripts/lib.sh checks before anything is written or deleted), an existing
# TREE is replaced only when its .prepared marker's first line names this
# script and that exact resolved path, and patches are applied in lexical
# order after a header check refuses any patch whose ---/+++ paths are
# absolute or hold a .. component. A patch directory that does not exist is
# refused outright: the glob would stay literal, every patch would be
# silently skipped, and a patch-less tree would be reported complete.
# TREE/.prepared line 1 is
# "gb10 prepare-tree.sh <resolved path>" and line 2 "state building" while
# the run is in flight; at the very end it is rewritten via a temp file and
# mv(1) to "state done" followed by each
# applied patch's name and sha256, and after the patches the repo's own
# src/ additions are copied in and recorded the same way (copy_repo_src
# below): the arm64 PCIe BAR memory-attribute policy header to
# TREE/nvidia/nv_memattr.h, so the patched nvidia_os.c and nvidia_subr.c
# can #include "nv_memattr.h" with no Makefile change; the UVM interface
# glue (driver/core/uvm-interface) and the three MIT interface headers it needs from the
# open RM core checkout, all to TREE/nvidia/; and
# driver/core/pageimport/nv_pageimport.h (the
# cross-GPU import core) to TREE/common/inc/nv_pageimport.h, which
# nvidia.ko and nvidia-drm.ko both find through -I../common/inc.
# driver/core/client-owner/nv_client_owner.h and nvco_glue.h (the RM client
# ownership table and its kernel glue for nvidia-uvm.ko, Track #2373) to
# TREE/nvidia/. The architecture floor (driver/core/archfloor/nv_arch_floor.c and
# .h, Track #2457: nvidia.ko attaches to GA10x (RTX 30) and later only) goes to
# TREE/nvidia/ as well, built through the patched nvidia/Makefile. The GPU
# access check and the wired memory accounting (driver/core/gpu-access: the rules,
# the interface and the glue, Track #2374 and #2376) go to TREE/nvidia/ too;
# the glue is compiled into nvidia.ko through the nvidia/Makefile patch. The
# mode and the group of the RM nodes (driver/core/gpu-access/nvga_nodes.h) go to
# TREE/nvidia/ and to TREE/nvidia-modeset/, because nvidia-modeset.ko makes a
# node of its own and both modules must carry the same rule. The
# version sysctl source/header and the shared freestanding
# nvrm_version.h parser go to both TREE/nvidia/ and TREE/nvidia-modeset/; each
# of those copies has its own manifest line with a third column, the
# destination relative to TREE, so a stale copy is named by the freshness check.
# The seat policy of the NVIDIA display (driver/core/seat/nv_seat_policy.h and
# nv_seat_glue.h, Track #2375) goes to TREE/nvidia-modeset/, the module that
# owns the display.
# Nothing is written outside TREE and /tmp is never used.

set -eu

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TOPDIR=NVIDIA-FreeBSD-x86_64-580.178.04
WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
TARBALL=$WORK/sources/$TOPDIR.tar.xz

SCRIPTDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$SCRIPTDIR/.." && pwd)
. "$SCRIPTDIR/lib.sh"
# PATCHES and SOURCES decide what is applied and which pin the tarball is
# verified against, so they are test hooks: taken from the environment only
# with GB10_TEST_HOOKS=1, validated and announced by test_hook. Without it
# the repo's own files are used, whatever the environment says.
PATCHDIR=$(test_hook prepare-tree PATCHES "$REPO/patches") || exit 1
SOURCESFILE=$(test_hook prepare-tree SOURCES "$REPO/SOURCES") || exit 1

if [ $# -gt 1 ]; then
	echo "usage: prepare-tree.sh [TREE]" >&2
	exit 1
fi

TREE=${1:-$WORK/build/tree}
# Path safety first, before anything is read, written or deleted: TREE must
# resolve to a real directory strictly under $WORK/build (never equal to it),
# must not be a symlink, and must carry the .prepared marker if it already
# exists (scripts/lib.sh). A string match on "/" cannot tell $WORK/build
# itself, a '//' spelling or a symlinked escape from a real build tree;
# realpath can.
safe_build_dir "$TREE" .prepared || exit 1

if [ ! -f "$TARBALL" ]; then
	echo "run scripts/fetch-sources.sh first" >&2
	exit 1
fi

# Re-verify the tarball against SOURCES before touching TREE.
if [ ! -f "$SOURCESFILE" ]; then
	echo "prepare-tree: missing SOURCES file: $SOURCESFILE" >&2
	exit 1
fi
want_sha=$(sources_get "$SOURCESFILE" nvidia_freebsd_sha256) || {
	echo "prepare-tree: SOURCES: no nvidia_freebsd_sha256" >&2
	exit 1
}
got_sha=$(sha256 -q "$TARBALL")
if [ "$got_sha" != "$want_sha" ]; then
	echo "prepare-tree: sha256 mismatch for $TARBALL: expected $want_sha got $got_sha" >&2
	exit 1
fi

# apply_patches - for every $PATCHDIR/patch-* in lexical order (LC_ALL=C
# globbing): refuse a patch whose ---/+++ header paths are absolute or hold
# a .. component (patch -p0 would follow them out of TREE), apply it to
# TREE, and record its name and sha256 in the manifest temp file that
# finalize_marker folds into .prepared. On the first failure, name the
# patch and exit 1. A PATCHDIR that does not exist is refused before the
# loop: the glob would stay literal, `[ -e "$p" ]` would skip it, and the
# run would report a patch-less tree as complete (an empty but EXISTING
# PATCHDIR stays legal - zero patches is a valid configuration, a missing
# directory is a mistake).
# Time:  O(P) patch(1) + sha256(1) runs for P patch files; each header scan
#        is linear in the patch file's lines, each patch run linear in the
#        size of the file it patches (patch(1) internals).
# Space: O(P) lines accumulated in the manifest temp file.
apply_patches() {
	if [ ! -d "$PATCHDIR" ]; then
		echo "prepare-tree: PATCHDIR does not exist: $PATCHDIR" >&2
		exit 1
	fi
	: > "$TREE/.prepared.patches"
	for p in "$PATCHDIR"/patch-*; do
		[ -e "$p" ] || continue
		if ! patch_headers_safe "$p"; then
			echo "prepare-tree: refusing patch $(basename "$p"): ---/+++ path is absolute or holds a .. component" >&2
			exit 1
		fi
		if ! patch -d "$TREE" -p0 -E -s -i "$p"; then
			echo "prepare-tree: patch failed: $(basename "$p")" >&2
			exit 1
		fi
		printf '%s  %s\n' "$(basename "$p")" "$(sha256 -q "$p")" \
		    >> "$TREE/.prepared.patches"
	done
}

# copy_repo_src - copy the repo's own source additions into TREE and record
# each in the manifest temp file that finalize_marker folds into .prepared.
# The arm64 BAR memory-attribute policy header (driver/core/memattr) and the
# UVM interface of the OS layer (driver/core/uvm-interface, built into nvidia.ko through
# patch-nvidia_nvidia-sources.mk) go to TREE/nvidia/ beside the sources that
# include them. The UVM glue also needs three of the open RM core's own
# MIT-licensed interface headers that NVIDIA's FreeBSD tarball does not ship
# (nv_uvm_types.h, nv_uvm_user_types.h, nvgputypes.h): they are copied from
# the pinned open-gpu-kernel-modules checkout that scripts/fetch-sources.sh
# verified, and recorded in the manifest as "ogkm:<path in that checkout>"
# so tests/kmod_symbols_test.sh can re-hash them. The cross-GPU import core
# header goes to TREE/common/inc/, and its FreeBSD side nv_pageimport_os.c
# to TREE/nvidia/. A missing file fails the run loudly (set -e): silently
# skipping it would only break the build later in a less obvious way.
# Time:  O(F) copy and sha256 runs for F added files.
# Space: O(F) manifest lines.
copy_repo_src() {
	_ogkm=$WORK/sources/open-gpu-kernel-modules-580.178.04
	mkdir -p "$TREE/nvidia"
	for _f in driver/core/memattr/nv_memattr.h driver/platform/ampere/altra/altra_mcfg.h \
	    driver/core/uvm-interface/nv-uvm-interface.h driver/core/uvm-interface/nv-uvm-interface.c \
	    driver/core/uvm-interface/nvuvm_hooks.inc driver/core/uvm-interface/nvuvm_session.inc \
	    driver/core/uvm-interface/nvuvm_memory.inc driver/core/uvm-interface/nvuvm_faults.inc \
	    driver/core/uvm-interface/nvuvm_peers.inc \
	    driver/core/client-owner/nv_client_owner.h driver/core/client-owner/nvco_glue.h \
	    driver/core/archfloor/nv_arch_floor.h driver/core/archfloor/nv_arch_floor.c \
	    driver/core/gpu-access/nvga_policy.h driver/core/gpu-access/nvga_glue.h \
	    driver/core/gpu-access/nvga_glue.c driver/core/gpu-access/nvga_nodes.h \
	    driver/core/gpu-access/nvga_init.inc driver/core/gpu-access/nvga_check.inc \
	    driver/core/gpu-access/nvga_wired.inc driver/core/gpu-access/nvga_format.inc \
	    driver/core/gpu-access/nvga_sysctl.inc; do
		cp "$REPO/$_f" "$TREE/nvidia/$(basename "$_f")"
		printf '%s  %s\n' "$_f" "$(sha256 -q "$REPO/$_f")" \
		    >> "$TREE/.prepared.patches"
	done
	# The mode and the group of the RM nodes
	# (driver/core/gpu-access/nvga_nodes.h): nvidia.ko makes /dev/nvidiactl
	# and /dev/nvidiaN and nvidia-modeset.ko makes /dev/nvidia-modeset,
	# and all of them must carry the same mode and the same group.  The
	# header is compiled into both modules, so neither needs a symbol of
	# the other; the modeset copy carries its own manifest line with the
	# destination, so a stale copy is named by the freshness check.
	mkdir -p "$TREE/nvidia-modeset"
	cp "$REPO/driver/core/gpu-access/nvga_nodes.h" \
	    "$TREE/nvidia-modeset/nvga_nodes.h"
	printf '%s  %s  %s\n' "driver/core/gpu-access/nvga_nodes.h" \
	    "$(sha256 -q "$REPO/driver/core/gpu-access/nvga_nodes.h")" \
	    "nvidia-modeset/nvga_nodes.h" >> "$TREE/.prepared.patches"
	# Version and identity sysctls: our own source and the single shared
	# nvrm_version parser are compiled into both kernel modules. Record one
	# manifest entry per copy: source path, sha256 and the copy's destination
	# relative to TREE (the lib/ source path for the parser).
	mkdir -p "$TREE/nvidia-modeset"
	for _f in driver/core/version/nv_version_sysctl.c \
	    driver/core/version/nv_version_sysctl.h \
	    lib/libnvrm/include/nvrm/nvrm_version.h; do
		for _module in nvidia nvidia-modeset; do
			cp "$REPO/$_f" "$TREE/$_module/$(basename "$_f")"
			printf '%s  %s  %s\n' "$_f" "$(sha256 -q "$REPO/$_f")" \
			    "$_module/$(basename "$_f")" >> "$TREE/.prepared.patches"
		done
	done
	# The seat policy of the NVIDIA display (Track #2375): the pure policy
	# and the kernel glue are compiled into nvidia-modeset.ko, which is the
	# module that owns the display.
	for _f in driver/core/seat/nv_seat_policy.h \
	    driver/core/seat/nv_seat_glue.h; do
		cp "$REPO/$_f" "$TREE/nvidia-modeset/$(basename "$_f")"
		printf '%s  %s  %s\n' "$_f" "$(sha256 -q "$REPO/$_f")" \
		    "nvidia-modeset/$(basename "$_f")" >> "$TREE/.prepared.patches"
	done
	for _f in src/nvidia/interface/nv_uvm_types.h \
	    src/nvidia/interface/nv_uvm_user_types.h \
	    src/common/sdk/nvidia/inc/nvgputypes.h; do
		if [ ! -f "$_ogkm/$_f" ]; then
			echo "prepare-tree: missing $_ogkm/$_f (run scripts/fetch-sources.sh)" >&2
			exit 1
		fi
		cp "$_ogkm/$_f" "$TREE/nvidia/$(basename "$_f")"
		printf 'ogkm:%s  %s\n' "$_f" "$(sha256 -q "$_ogkm/$_f")" \
		    >> "$TREE/.prepared.patches"
	done
	# The cross-GPU import core (docs/PRIME-IMPORT.md): both nvidia.ko and
	# nvidia-drm.ko include it, and both are built with -I../common/inc.
	mkdir -p "$TREE/common/inc"
	cp "$REPO/driver/core/pageimport/nv_pageimport.h" \
	    "$TREE/common/inc/nv_pageimport.h"
	printf '%s  %s\n' "driver/core/pageimport/nv_pageimport.h" \
	    "$(sha256 -q "$REPO/driver/core/pageimport/nv_pageimport.h")" \
	    >> "$TREE/.prepared.patches"
	# Its FreeBSD side, our own BSD-licensed file (not NVIDIA's); the
	# nvidia/Makefile patch adds it to SRCS.
	cp "$REPO/driver/core/pageimport/nv_pageimport_os.c" \
	    "$TREE/nvidia/nv_pageimport_os.c"
	printf '%s  %s\n' "driver/core/pageimport/nv_pageimport_os.c" \
	    "$(sha256 -q "$REPO/driver/core/pageimport/nv_pageimport_os.c")" \
	    >> "$TREE/.prepared.patches"
}

# copy_bridge_src - the Linux compat provider KPI (Track #2363): the core side
# (nvidia_bridge.h and nvidia_bridge.c) goes to TREE/nvidia/, where the zz
# Makefile patch adds nvidia_bridge.c to SRCS; the two provider modules get
# their own directories, TREE/nvidia-linux (nvidia_linux.ko) and
# TREE/nvidia-modeset-linux (nvidia_modeset_linux.ko), each with the shared
# headers. Every copy is made by copy_one, which records the SOURCE file in the
# manifest once per destination. A missing file fails the run (set -e).
# Time:  O(F) copy and sha256 runs for the F copies made.
# Space: O(F) manifest lines.
copy_one() {	# copy_one <path under driver/core/linux-bridge> <path under TREE>
	cp "$REPO/driver/core/linux-bridge/$1" "$TREE/$2"
	printf '%s  %s\n' "driver/core/linux-bridge/$1" \
	    "$(sha256 -q "$REPO/driver/core/linux-bridge/$1")" >> "$TREE/.prepared.patches"
}
copy_bridge_src() {
	mkdir -p "$TREE/nvidia" "$TREE/nvidia-linux" "$TREE/nvidia-modeset-linux"
	copy_one nvidia_bridge.h nvidia/nvidia_bridge.h
	copy_one nvidia_bridge.c nvidia/nvidia_bridge.c
	copy_one nvidia_bridge.h nvidia-linux/nvidia_bridge.h
	copy_one nvbridge_ioctl.h nvidia-linux/nvbridge_ioctl.h
	copy_one nvidia-linux/Makefile nvidia-linux/Makefile
	copy_one nvidia-linux/nvidia_linux_mod.c nvidia-linux/nvidia_linux_mod.c
	copy_one nvbridge_ioctl.h nvidia-modeset-linux/nvbridge_ioctl.h
	copy_one nvidia-modeset-linux/Makefile nvidia-modeset-linux/Makefile
	copy_one nvidia-modeset-linux/nvidia_modeset_linux_mod.c nvidia-modeset-linux/nvidia_modeset_linux_mod.c
}

# finalize_marker - rewrite TREE/.prepared at the very end: the gb10 marker
# line, "state done", then the applied-patch manifest, via a temp file and
# mv(1) in the same directory, so a concurrent reader (build-shim.sh) never
# sees a half-written marker and "state done" only ever appears on a
# complete tree.
# Time:  O(P) manifest lines copied once.
# Space: O(P) lines in the temp file.
finalize_marker() {
	{
		printf 'gb10 prepare-tree.sh %s\n' "$TREER"
		printf 'state done\n'
		cat "$TREE/.prepared.patches"
	} > "$TREE/.prepared.new"
	rm -f "$TREE/.prepared.patches"
	mv "$TREE/.prepared.new" "$TREE/.prepared"
}

# Replace an existing TREE only if this script made it: safe_build_dir
# verified the .prepared marker file is there; its first line must name
# this script and this exact resolved path, or the tree is left untouched.
if [ -e "$TREE" ]; then
	TREER=$(realpath "$TREE" 2>/dev/null) || TREER=
	first=$(head -n 1 "$TREE/.prepared" 2>/dev/null) || first=
	if [ "$first" != "gb10 prepare-tree.sh $TREER" ]; then
		echo "prepare-tree: refusing to replace $TREE: .prepared does not begin with 'gb10 prepare-tree.sh $TREER'" >&2
		exit 1
	fi
	rm -rf "$TREE"
fi
mkdir -p "$TREE"
TREER=$(realpath "$TREE") || {
	echo "prepare-tree: cannot resolve $TREE" >&2
	exit 1
}
# Mark the tree first, so an interrupted run can still be replaced: line 1
# says who wrote the marker and where it stands, line 2 says "state
# building". finalize_marker rewrites both, plus the patch manifest, via a
# temp file and mv(1) at the very end.
printf 'gb10 prepare-tree.sh %s\nstate building\n' "$TREER" > "$TREE/.prepared"
TMPDIR=$TREE # keep any patch(1) scratch inside TREE; never /tmp
export TMPDIR

tar -xJf "$TARBALL" -C "$TREE" --strip-components 2 "$TOPDIR/src/"
# firmware/ keeps its own directory name: strip only the top directory.
tar -xJf "$TARBALL" -C "$TREE" --strip-components 1 "$TOPDIR/firmware/"
apply_patches
copy_repo_src
copy_bridge_src
finalize_marker

echo "prepare-tree: $TREE ready"
