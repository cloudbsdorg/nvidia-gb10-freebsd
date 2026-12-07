# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# The native CUDA runtime: the Runtime API on our own libcuda.  The
# library is libcudart-native.so.13; the soname is libcudart-native.so.13
# and not libcudart.so.13, because the SDK tree ships a link-only stub
# under that name and a program must never load one library when it asked
# for the other.

LIB=		cudart-native
SHLIB_MAJOR=	13
VERSION_MAP=	${.CURDIR}/Version.map
# The reader of the fat binary container is the one of the SDK tools.
CNFATBIN?=	${.CURDIR}/../cuda-native/fatbin
.PATH:		${CNFATBIN}
# The sources of the container: the list of the fatbin Makefile, read by
# the helper, so that the runtime and the tools agree on what the
# container is made of.
CONTAINER_SRCS!=	sh "${CNFATBIN}/../sources.sh" container "${CNFATBIN}"
.if empty(CONTAINER_SRCS)
.error "the container of a fat binary has no sources: the helper did not answer"
.endif
# The sources of the runtime itself.
RUNTIME_SRCS=	cudart_device.c cudart_error.c cudart_launch.c \
		cudart_memory.c cudart_register.c cudart_container.c \
		cudart_launch_config.c cudart_kernel.c cudart_stream.c
SRCS=	${RUNTIME_SRCS} ${CONTAINER_SRCS}
INCSDIR=	${INCLUDEDIR}
# The headers of the SDK: the runtime API and the driver API.
SDKINC?=	${.CURDIR}/../cuda-native/sdk/include
INCS=		${SDKINC}/cuda.h ${SDKINC}/cuda_runtime_api.h
MAN=		man/libcudart.3
# The directory that holds libcuda.so.  The runtime links against it.
LIBCUDA_OBJ?=	${.OBJDIR}/../libcuda
CFLAGS+=	-I${.CURDIR} -I${SDKINC} -I${CNFATBIN} \
		-std=gnu11 -Wall -Wextra -Werror
WARNS?=		3
LDFLAGS+=	-L${LIBCUDA_OBJ}
# libmd gives the container reader its SHA-256; the static archive is not
# position independent, so the runtime needs the base library.
LDADD=		-lcuda -lthr -lmd
DPADD=		${LIBCUDA_OBJ}/libcuda.so

.include <bsd.lib.mk>

# The linker name of the runtime is libcudart.so, so that -lcudart finds
# it in the directory that holds it.  The soname stays
# libcudart-native.so.13, so the loader never takes the SDK stub for the
# runtime.
${.OBJDIR}/libcudart.so: ${.OBJDIR}/libcudart-native.so
	ln -sf libcudart-native.so ${.TARGET}

all: ${.OBJDIR}/libcudart.so
