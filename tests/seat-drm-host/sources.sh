#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# sources.sh - where run.sh finds the headers it builds the seat tool and the
# DRM probe against (Track #2375).  Source it; it is not run on its own.
#
#   seat_sources REPO WORK VER DEST
#
# Writes DEST/nvkms-ioctl.h, the NVKMS ioctl header with the seat control
# ioctl, and sets SEAT_DRM_INC to the directory holding nvidia-drm-ioctl.h.
# The sources are looked for where make.sh puts them first, WORK/build/tree
# (the NVIDIA tree with the patch series applied: its header already has the
# seat ioctl and is copied as it is).  Failing that, the extracted NVIDIA
# tarball WORK/sources/NVIDIA-FreeBSD-x86_64-VER/src is used, and the one
# section of the patch series that patches the header
# (patches/freebsd/display/02-modeset-os-layer.diff) is applied to a copy.
# Status 1, with the reason on stderr, when neither has the files.

SEAT_IOCTL_MARK=NVKMS_IOCTL_CBSD_SEAT
SEAT_HEADER_DIFF=patches/freebsd/display/02-modeset-os-layer.diff
SEAT_HEADER_PATH=nvidia-modeset/nvkms-ioctl.h
SEAT_DRM_HEADER=nvidia-drm-ioctl.h

seat_sources() {
	_ss_repo=$1
	_ss_work=$2
	_ss_ver=$3
	_ss_dest=$4
	_ss_built=$_ss_work/build/tree
	_ss_tar=$_ss_work/sources/NVIDIA-FreeBSD-x86_64-$_ss_ver/src
	SEAT_DRM_INC=
	if [ -f "$_ss_built/$SEAT_HEADER_PATH" ] && grep -q "$SEAT_IOCTL_MARK" "$_ss_built/$SEAT_HEADER_PATH"; then
		cp "$_ss_built/$SEAT_HEADER_PATH" "$_ss_dest/nvkms-ioctl.h" || return 1
	elif [ -f "$_ss_tar/$SEAT_HEADER_PATH" ]; then
		cp "$_ss_tar/$SEAT_HEADER_PATH" "$_ss_dest/nvkms-ioctl.h" || return 1
		# a tarball tree that was patched already is taken as it is
		if ! grep -q "$SEAT_IOCTL_MARK" "$_ss_dest/nvkms-ioctl.h"; then
			. "$_ss_repo/tests/patch_lib.sh"
			patch_section "$_ss_repo/$SEAT_HEADER_DIFF" "$SEAT_HEADER_PATH" | patch -f -d "$_ss_dest" -s || {
				echo "the seat ioctl patch ($SEAT_HEADER_DIFF) does not apply to $_ss_tar/$SEAT_HEADER_PATH" >&2
				return 1
			}
		fi
	else
		if [ -f "$_ss_built/$SEAT_HEADER_PATH" ]; then
			echo "the header $_ss_built/$SEAT_HEADER_PATH has no seat ioctl (the patch series is not applied to it: run make build) and there is no extracted NVIDIA tarball to patch instead" >&2
			return 1
		fi
		echo "no $SEAT_HEADER_PATH under $_ss_work: neither $_ss_built (make build) nor $_ss_tar (the extracted NVIDIA tarball)" >&2
		return 1
	fi
	for _ss_d in "$_ss_built/nvidia-drm" "$_ss_tar/nvidia-drm"; do
		if [ -f "$_ss_d/$SEAT_DRM_HEADER" ]; then
			SEAT_DRM_INC=$_ss_d
			break
		fi
	done
	if [ -z "$SEAT_DRM_INC" ]; then
		echo "no $SEAT_DRM_HEADER under $_ss_work (looked in $_ss_built/nvidia-drm and $_ss_tar/nvidia-drm)" >&2
		return 1
	fi
	return 0
}
