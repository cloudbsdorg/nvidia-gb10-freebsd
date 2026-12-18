# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcublasLt.so.13: the cuBLASLt subset.  libcublas links it, so a program
# that links either finds every name.

LIB=		cublasLt
SHLIB_MAJOR=	13
VERSION_MAP=	${.CURDIR}/Version.map
API=		${.CURDIR}/../api
SRCS=		cublaslt_handle.c cublaslt_object.c cublaslt_refuse.c \
		cublaslt_api_gen.c
SDKINC?=	${.CURDIR}/../../cuda-native/sdk/include
CFLAGS+=	-I${.OBJDIR} -I${.CURDIR} -I${API} -I${.CURDIR}/../include \
		-I${SDKINC} -std=gnu11 -Wall -Wextra -Werror
WARNS?=		3
CLEANFILES+=	cublaslt_api_gen.c cublas_api_args.h
LDFLAGS+=	-Wl,-z,origin -Wl,-rpath,'$$ORIGIN'

# The wrappers of the wide entry points and their argument structs are
# written from the signatures of the reference (api/cublas_api.def).
cublas_api_args.h: ${API}/cublas_api.def ${API}/genapi.awk
	awk -v mode=header -v select=lt -f ${API}/genapi.awk \
	    ${API}/cublas_api.def > ${.TARGET}

cublaslt_api_gen.c: ${API}/cublas_api.def ${API}/genapi.awk cublas_api_args.h
	awk -v mode=wrapper -v select=lt -f ${API}/genapi.awk \
	    ${API}/cublas_api.def > ${.TARGET}

cublaslt_refuse.o cublaslt_refuse.pico cublaslt_api_gen.o cublaslt_api_gen.pico: \
    cublas_api_args.h

.include <bsd.lib.mk>
