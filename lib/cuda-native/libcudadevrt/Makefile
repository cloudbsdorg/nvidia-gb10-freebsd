# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcudadevrt.a: the archive of the device runtime that the link line of a
# CUDA program names.  It is an archive only, no shared library: the CUDA
# toolkit has none either.

LIB=		cudadevrt
SRCS=		cudadevrt.c
INCS=		cuda_native_devrt.h
INCSDIR=	${INCLUDEDIR}
MAN=		../man/libcudadevrt.3
CFLAGS+=	-I${.CURDIR} -std=gnu11 -Wall -Wextra -Werror
WARNS?=		3

.include <bsd.lib.mk>
