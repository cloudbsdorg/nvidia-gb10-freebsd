# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# The native CUDA runtime: the Runtime API on our own libcuda.  The shared
# library is libcudart.so.13, the name the Runtime API documents, and the
# static archive is libcudart_static.a, the name CMake links.  Both are the
# same objects (the archive is the position independent one), and both
# reach the driver through the seam of cudart_driver_seam.c: dlopen of
# libcuda.so.1 on first use, so neither names libcuda in a link line.

LIB=		cudart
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
# The reader of the cuda-native cubin: the runtime reads the magic and the
# architecture of a compiled member to choose the one of the device.
CUBIN_SRCS!=	sh "${CNFATBIN}/../sources.sh" cubin "${CNFATBIN}"
# The sources of the runtime itself.
RUNTIME_SRCS=	cudart_device.c cudart_device_order.c cudart_choose.c cudart_error.c cudart_launch.c \
		cudart_driver_seam.c cudart_driver_entry.c cudart_trace.c \
		cudart_memory.c cudart_register.c cudart_container.c \
		cudart_launch_config.c cudart_kernel.c cudart_stream.c \
		cudart_attribute.c cudart_memcpy2d.c cudart_peer.c cudart_host.c \
		cudart_pointer.c cudart_capture.c cudart_memcpy3d.c cudart_symbol.c \
		cudart_channel.c
SRCS=	${RUNTIME_SRCS} ${CONTAINER_SRCS} ${CUBIN_SRCS}
INCSDIR=	${INCLUDEDIR}
# The headers of the SDK: the runtime API and the driver API.
SDKINC?=	${.CURDIR}/../cuda-native/sdk/include
INCS=		${SDKINC}/cuda.h ${SDKINC}/cuda_runtime_api.h
# The headers cuda.h includes by their path.
INCSGROUPS=	INCS NATIVEINCS
NATIVEINCSDIR=	${INCLUDEDIR}/cuda_native
NATIVEINCS=	${SDKINC}/cuda_native/cuda_vmm.h ${SDKINC}/cuda_native/cuda_ptr.h \
		${SDKINC}/cuda_native/cuda_kernel.h \
		${SDKINC}/cuda_native/cuda_graph.h
MAN=		man/libcudart.3
CFLAGS+=	-I${.CURDIR} -I${SDKINC} -I${CNFATBIN} \
		-std=gnu11 -Wall -Wextra -Werror
WARNS?=		3
# The archive is linked by the program that uses it, possibly without the
# compiler runtime: no atomic of ours may call a helper of it.
.if ${MACHINE_CPUARCH} == "aarch64"
CFLAGS+=	-mno-outline-atomics
.endif
# The runtime needs libthr for its locks; the digest of the container is
# the one of the container reader, so no other library is named.
LDADD=		-lthr
# The driver library is looked for beside the runtime first: the SDK tree
# keeps libcuda.so.1 and libcudart.so.13 in lib64.
LDFLAGS+=	-Wl,-z,origin -Wl,-rpath,'$$ORIGIN'
# The position independent archive: the objects of the shared library.
INSTALL_PIC_ARCHIVE=	yes

.include <bsd.lib.mk>

# The archive CMake links is the position independent one, under the name
# CMake asks for.
libcudart_static.a: libcudart_pic.a
	cp -f ${.ALLSRC} ${.TARGET}

all: libcudart_static.a
CLEANFILES+=	libcudart_static.a

install: installstatic
installstatic:
	${INSTALL} ${TAG_ARGS} -o ${LIBOWN} -g ${LIBGRP} -m ${LIBMODE} \
	    ${.OBJDIR}/libcudart_static.a ${DESTDIR}${LIBDIR}/
