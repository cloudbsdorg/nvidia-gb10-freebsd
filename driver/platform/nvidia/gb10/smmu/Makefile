# Copyright (c) 2026 SkunkWerks, GmbH
# SPDX-License-Identifier: BSD-2-Clause
#
# gb10smmu.ko: enables the SMMU in front of the GB10 GPU.  Built on its own:
#	make -C driver/platform/nvidia/gb10/smmu SYSDIR=/usr/src/sys

KMOD=	gb10smmu
# The module: attach and detach, the GPU in the device tree, what the IORT
# says, the queues, the stage-2 tables and the steps of the attach.
SRCS=	gb10smmu_main.c gb10smmu_gpu_find.c gb10smmu_iort_read.c
SRCS+=	gb10smmu_queue.c gb10smmu_s2.c gb10smmu_init.c
# The facts of the one board the first version hardcoded, and the check of
# the IORT against them.
SRCS+=	gb10smmu_board.c
# The IORT parser, kept in files of their own so that the unit test can
# build the same source the module builds.
SRCS+=	gb10smmu_iort.c gb10smmu_iort_ranges.c gb10smmu_iort_nodes.c
# <sys/bus.h> pulls in the two interface headers the kernel generates from
# its own device_if.m and bus_if.m; conf/kmod.mk makes the rules for them.
SRCS+=	device_if.h
SRCS+=	bus_if.h
# The ACPICA headers (contrib/dev/acpica/include/acpi.h) include the
# kernel's opt_acpi.h.  The module build makes one for us: conf/kmod.mk
# links it from KERNBUILDDIR when the build has one and writes an empty
# one when it does not (the NVIDIA driver does the same).
SRCS+=	opt_acpi.h

.include <bsd.kmod.mk>
