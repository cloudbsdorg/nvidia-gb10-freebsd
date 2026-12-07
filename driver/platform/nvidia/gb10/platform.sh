#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# platform.sh - the NVIDIA GB10 platform: the one place scripts/make.sh
# learns what this platform builds, installs and configures.  make.sh
# sources it through one register_platform line and calls the five hooks
# below for every registered platform; nothing else in make.sh names the
# platform.  A second platform adds its own directory with a file like
# this one and one register_platform line.
#
# The hooks use what make.sh provides: $repo, $WORK, step, die, lld_check
# and mk_hook.
#
#   gb10_platform_buildable   is the module of the platform built here?
#   gb10_platform_loader      the loader.conf lines of the platform
#   gb10_platform_modules     the modules it installs, by installed path
#   gb10_platform_build       build them
#   gb10_platform_built       are they built (the build is current)?
#   gb10_platform_stage       copy them into a stage directory

# gb10smmu.ko is ours, not NVIDIA's: it programs the SMMUv3 in front of the
# GB10 GPU and is built from driver/platform/nvidia/gb10/smmu on its own.  It is an arm64
# thing, so it is built and installed on arm64 only.
gb10_platform_buildable() {
	case $(uname -m) in
	arm64|aarch64) return 0 ;;
	esac
	return 1
}

# The PCI identity of the GB10 GPU: the module programs the SMMU in front
# of that GPU and of no other device.  The identity is in the module's own
# header, so there is one place that says it and the probe here and the
# module cannot disagree about which device the GPU is.
GB10_PCI_HEADER=driver/platform/nvidia/gb10/smmu/gb10smmu_gpu.h

# gb10_pci_id NAME: the value of a #define in the module's header, as the
# PCI tools print it (0x10de).
gb10_pci_id() {
	_gp=$(sed -n "s/^#define[[:space:]]*$1[[:space:]]*0x\([0-9a-fA-F]\{1,8\}\).*/\1/p" \
	    "$repo/$GB10_PCI_HEADER" 2>/dev/null | head -1)
	[ -n "$_gp" ] || return 1
	printf '0x%04x' "$((0x$_gp))"
}

GB10_PCI_VENDOR=$(gb10_pci_id GB10SMMU_PCI_VENDOR || true)
GB10_PCI_DEVICE=$(gb10_pci_id GB10SMMU_PCI_DEVICE || true)

# gb10_gpu_present - has this machine the GB10 GPU?
#
# The probe reads the PCI devices of the running machine.  A configuration
# written for another machine (an image build) says what that machine has:
# MK_GB10_PCI=1 for a machine with the GPU, MK_GB10_PCI=0 for one without.
# When the variable is not given, the running machine is asked: pciconf
# lists the PCI devices with -l and adds the details with -v, so the
# listing is asked for with -lv.
gb10_gpu_present() {
	case ${MK_GB10_PCI:-} in
	1) return 0 ;;
	0) return 1 ;;
	esac
	[ -n "$GB10_PCI_VENDOR" ] && [ -n "$GB10_PCI_DEVICE" ] || return 1
	_gp_pciconf=$(mk_hook GB10_TEST_PCICONF /usr/sbin/pciconf) ||
		_gp_pciconf=/usr/sbin/pciconf
	"$_gp_pciconf" -lv 2>/dev/null |
	    grep -q "vendor=$GB10_PCI_VENDOR device=$GB10_PCI_DEVICE"
}

# gb10smmu_wanted - is the loader to load the module of ours?
#
# The module is loaded on arm64, but only on a machine that has the GB10
# GPU: it has nothing to program without the GPU, and a machine that has
# the GPU without the module answering faults the GPU's firmware.
gb10smmu_wanted() {
	gb10_platform_buildable || return 1
	gb10_gpu_present || return 1
	return 0
}

# The loader lines of the platform: the module first (the loader loads the
# modules of the file in the order of the file, and the nvidia driver is
# loaded later, by devd), its mode, and the 4 MiB system-memory page size,
# which is the GB10's: only a machine that has the GB10 is configured for it.
gb10_platform_loader() {
	if gb10smmu_wanted; then
		printf '%s\n' "/boot/loader.conf gb10smmu_load YES" \
		    "/boot/loader.conf gb10smmu.mode 2" \
		    "/boot/loader.conf hw.nvidia_gb10_max_page_size 4194304"
	fi
}

gb10_platform_modules() {
	if gb10_platform_buildable; then
		printf '%s\n' "/boot/modules/gb10smmu.ko"
	fi
}

# Our own module, next to the other ones: the SMMU in front of the GB10
# GPU.  It is arm64 only and it is built, never loaded.
gb10_platform_build() {
	if gb10_platform_buildable; then
		step gb10smmu sh "$repo/scripts/build-gb10smmu.sh"
		[ -s "$WORK/build/gb10smmu.ko" ] || die "missing after the build: $WORK/build/gb10smmu.ko"
		lld_check "$WORK/build/gb10smmu.ko"
	fi
}

gb10_platform_built() {
	if gb10_platform_buildable; then
		[ -s "$WORK/build/gb10smmu.ko" ] || return 1
	fi
	return 0
}

# gb10_platform_stage MODDIR: install the module into the stage.
gb10_platform_stage() {
	if gb10_platform_buildable; then
		[ -s "$WORK/build/gb10smmu.ko" ] || die "stage: $WORK/build/gb10smmu.ko is missing: run make build"
		install -m 555 -- "$WORK/build/gb10smmu.ko" "$1/gb10smmu.ko"
	fi
}
