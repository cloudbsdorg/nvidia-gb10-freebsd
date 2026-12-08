#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# nvidia.sh - the words of the NVIDIA driver for tests/app-compat: the only file of the kit that names the
# vendor.  The runner, the libraries and the steps read these named values and never the vendor's name.
# lib/words.sh sources the driver file the environment selects (APPC_DRIVER; drivers/DEFAULT names the
# default); a second GPU vendor adds drivers/<name>.sh with the same names and changes nothing else.
# Sourced; not a command.

GPU_VENDOR=NVIDIA			# the vendor as the messages and the help say it
SYSCTL_GRANTED=hw.nvidiamodeset.seat_granted	# the seat policy of our driver: the count of grants in force
SYSCTL_VERSION=hw.nvidia.version	# the version string of the stock driver; the _major _minor _patch integers are ours
SYSCTL_VERSION_MAJOR=hw.nvidia.version_major
SYSCTL_VERSION_MINOR=hw.nvidia.version_minor
SYSCTL_VERSION_PATCH=hw.nvidia.version_patch
DRIVER_PACKAGE_GLOB='nvidia*'		# pkg query -g: the driver's packages
DRIVER_CONTROL_NODE=/dev/nvidiactl	# present when the driver is loaded (a baseline run needs only this)
DRIVER_MODESET_NODE=/dev/nvidia-modeset	# present when the modeset module is loaded (a seat-policy run needs it)
DRM_FILE=nvidia-drm			# the file name of the DRM module (kldstat -n)
DRM_MODULE=nvidia_drm			# the name the kernel gives that module (kldstat -m): an underscore, not a hyphen
MODESET_LOG=nvidia-modeset		# the prefix of the lines the modeset module logs
RESULT_DRM_KEY=nvidia_drm_loaded	# the key of the DRM state in a result line (schema app-compat-result/3)
XORG_DRIVER=nvidia			# the name of the X server's driver module and of the generated device
# the line the module logs when its seat check or a node check says no, from the start of the line:
# "nvidia-modeset: display <what> refused for uid <N>[ through DRM]: the seat ..." (<what> is lower case words, digits,
# hyphens and underscores; dmesg may put a "[seconds] " timestamp before it); nothing broader counts
REFUSAL_LOG_PATTERN='^(\[[0-9. ]+\] )?nvidia-modeset: display [a-z0-9 _-]+ refused for uid [0-9]+( through DRM)?: '
