# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

KMOD=nvidia_console
SRCS=nvidia_console.c nvc_sysctl.c nvc_events.c nvc_modeset.c nvc_gpu.c
SRCS+=nvc_start.c nvidia_console_policy.c nvidia_console_lost.c
SRCS+=nvidia_console_memattr.c
SRCS+=device_if.h bus_if.h pci_if.h

# One platform file per platform: the only build line a platform adds.
.if ${MACHINE_CPUARCH} == "aarch64"
.PATH: ${.CURDIR}/platform/ampere/altra
SRCS+=altra_memattr.c
.endif
KAPIINC?=
NV_VERSION?=580.178.04

.if empty(KAPIINC)
.error KAPIINC must name the patched NVIDIA common/inc directory
.elif !exists(${KAPIINC}/nvkms-kapi.h)
.error KAPIINC does not contain nvkms-kapi.h: ${KAPIINC}
.endif

CFLAGS+= -I${KAPIINC} -I${.CURDIR}/../vt-share
CFLAGS+= -DNV_VERSION_STRING=\"${NV_VERSION}\"
LD=/usr/bin/ld
OBJCOPY=/usr/bin/objcopy
SYSDIR?=/usr/src/sys

.include <bsd.kmod.mk>
