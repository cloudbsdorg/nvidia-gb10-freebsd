#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# sources.sh - where run.sh finds the headers it builds the seat tool and the
# DRM probe against.  Source it; it is not run on its own.
#
#   seat_sources REPO WORK VER [DEST]
#
# With DEST, writes DEST/nvkms-ioctl.h, the NVKMS ioctl header with the seat control
# ioctl, and sets SEAT_DRM_INC to the directory holding nvidia-drm-ioctl.h.
# The sources are looked for where make.sh puts them first, WORK/build/tree
# (the NVIDIA tree with the patch series applied: its header already has the
# seat ioctl and is copied as it is).  Failing that, the extracted NVIDIA
# tarball WORK/sources/NVIDIA-FreeBSD-x86_64-VER/src is used, and the one
# section of the patch series that patches the header
# (patches/freebsd/display/02-modeset-os-layer.diff) is applied to a copy.
# Without DEST, verify any required patch on a disposable copy.
# Status 1, with the reasons on stderr, when required headers are missing.

SEAT_IOCTL_MARK=NVKMS_IOCTL_CBSD_SEAT
SEAT_HEADER_DIFF=patches/freebsd/display/02-modeset-os-layer.diff
SEAT_HEADER_PATH=nvidia-modeset/nvkms-ioctl.h
SEAT_DRM_HEADER=nvidia-drm-ioctl.h

# When checking a mounted clone, a symlink into the running system cannot
# satisfy a prerequisite of the clone.
seat_readable() {
	[ -f "$1" ] && [ -r "$1" ] || return 1
	[ -n "${root:-}" ] || return 0
	case $(realpath "$1" 2>/dev/null) in "$root"/*) return 0 ;; esac
	return 1
}

seat_sources() {
	_ss_repo=$1
	_ss_work=$2
	_ss_ver=$3
	_ss_dest=${4:-}
	_ss_built=$_ss_work/build/tree
	_ss_tar=$_ss_work/sources/NVIDIA-FreeBSD-x86_64-$_ss_ver/src
	_ss_ioctl=
	SEAT_DRM_INC=
	if seat_readable "$_ss_built/$SEAT_HEADER_PATH" && grep -q "$SEAT_IOCTL_MARK" "$_ss_built/$SEAT_HEADER_PATH"; then
		_ss_ioctl=$_ss_built/$SEAT_HEADER_PATH
	elif seat_readable "$_ss_tar/$SEAT_HEADER_PATH"; then
		_ss_ioctl=$_ss_tar/$SEAT_HEADER_PATH
	elif seat_readable "$_ss_built/$SEAT_HEADER_PATH"; then
		echo "the header $_ss_built/$SEAT_HEADER_PATH has no seat ioctl (the patch series is not applied to it: run make build) and there is no extracted NVIDIA tarball to patch instead" >&2
	else
		echo "no $SEAT_HEADER_PATH under $_ss_work: neither $_ss_built (make build) nor $_ss_tar (the extracted NVIDIA tarball)" >&2
	fi
	for _ss_d in "$_ss_built/nvidia-drm" "$_ss_tar/nvidia-drm"; do
		if seat_readable "$_ss_d/$SEAT_DRM_HEADER"; then
			SEAT_DRM_INC=$_ss_d
			break
		fi
	done
	if [ -z "$SEAT_DRM_INC" ]; then
		echo "no $SEAT_DRM_HEADER under $_ss_work (looked in $_ss_built/nvidia-drm and $_ss_tar/nvidia-drm)" >&2
	fi
	[ -n "$_ss_ioctl" ] && [ -n "$SEAT_DRM_INC" ] || return 1
	if [ -z "$_ss_dest" ]; then
		grep -q "$SEAT_IOCTL_MARK" "$_ss_ioctl" && return 0
		(
			scratch=$(mktemp -d "${TMPDIR:-$_ss_work/tmp}/seat-header.XXXXXXXX") || exit 1
			trap 'rm -rf "$scratch"' EXIT
			seat_sources "$1" "$2" "$3" "$scratch"
		)
		return $?
	fi

	cp "$_ss_ioctl" "$_ss_dest/nvkms-ioctl.h" || return 1
	if ! grep -q "$SEAT_IOCTL_MARK" "$_ss_dest/nvkms-ioctl.h"; then
		. "$_ss_repo/tests/patch_lib.sh"
		patch_section "$_ss_repo/$SEAT_HEADER_DIFF" "$SEAT_HEADER_PATH" | patch -f -d "$_ss_dest" -s &&
		    grep -q "$SEAT_IOCTL_MARK" "$_ss_dest/nvkms-ioctl.h" || {
			echo "the seat ioctl patch ($SEAT_HEADER_DIFF) does not apply to $_ss_ioctl" >&2
			return 1
		}
	fi
	return 0
}
