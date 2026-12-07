# Copyright (c) 2026 SkunkWerks, GmbH
# SPDX-License-Identifier: BSD-2-Clause
#
# nvidia_sensors.ko: GPU temperature, power, utilisation and clocks as
# sysctls under dev.nvidia.N, read from the RM user shared data page (the
# source NVML and nvidia-smi read).  Built on its own, against the same
# open-gpu-kernel-modules tree as the loaded nvidia.ko:
#	make -C src/gb10-sensors SYSDIR=/usr/src/sys LD=ld.lld [OGKM=/path]

KMOD=	nvidia_sensors
SRCS=	nvidia_sensors.c
SRCS+=	bus_if.h device_if.h pci_if.h

OGKM_VERSION?=	580.178.04
OGKM?=		${.CURDIR}/../../work/sources/open-gpu-kernel-modules-${OGKM_VERSION}

CFLAGS+=	-I${OGKM}/src/common/sdk/nvidia/inc
CFLAGS+=	-I${OGKM}/kernel-open/common/inc
CFLAGS+=	-I${OGKM}/src/nvidia/arch/nvalloc/unix/include
CFLAGS+=	-DNV_VERSION_STRING=\"${OGKM_VERSION}\"

WERROR=		-Werror
CWARNFLAGS+=	-Wall -Wmissing-prototypes -Wstrict-prototypes

.include <bsd.kmod.mk>
