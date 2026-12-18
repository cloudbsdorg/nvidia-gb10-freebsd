# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvidia-ml: the subset of NVML that ggml-cuda and monitoring tools call
# first, over libnvrm.  The library is libnvidia-ml.so.1, the name the real
# NVML has and programs dlopen; it opens libnvrm.so.1 on the first
# nvmlInit, so it links no library of ours.

LIB=		nvidia-ml
SHLIB_MAJOR=	1
VERSION_MAP=	${.CURDIR}/Version.map
SRCS=		nvml_core.c nvml_nvrm.c nvml_device.c nvml_brand.c \
		nvml_monitor.c nvml_alias.c
SDKINC?=	${.CURDIR}/../cuda-native/sdk/include
INCSDIR=	${INCLUDEDIR}
INCS=		${SDKINC}/nvml.h
MAN=		man/libnvidia-ml.3
CFLAGS+=	-I${.CURDIR} -I${SDKINC} -I${.CURDIR}/../libnvrm/include \
		-std=gnu11 -Wall -Wextra -Werror
WARNS?=		3
LDADD=		-lthr

.include <bsd.lib.mk>
