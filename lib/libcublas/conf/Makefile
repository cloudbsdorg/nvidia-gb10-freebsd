# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cublas-conf: the conformance checker of the cuBLAS subset.  It loads the
# library under test by name, so it links no cuBLAS.

PROG=		cublas-conf
BINDIR?=	/usr/bin
SRCS=		conf_main.c conf_data.c conf_gemm.c conf_ref.c conf_neg.c \
		conf_misc.c conf_lt.c conf_out.c
MAN=		cublas-conf.1
SDKINC?=	${.CURDIR}/../../cuda-native/sdk/include
API=		${.CURDIR}/../api
CFLAGS+=	-I${.OBJDIR} -I${.CURDIR} -I${.CURDIR}/../include -I${SDKINC} \
		-std=gnu11 -Wall -Wextra -Werror
# The calls of the GEMM forms are written from the signatures of the
# reference (cublas_api.def), so the checker calls each with its types.
DPSRCS=		conf_calls.inc
CLEANFILES=	conf_calls.inc
LDADD=		-lm
SCHEMA=		${.CURDIR}/../schema/cublas-conf-1.schema.json
FILES=		${SCHEMA}
FILESDIR=	${SHAREDIR}/cuda-native/schema

conf_calls.inc: ${API}/cublas_api.def ${API}/genapi.awk
	awk -v mode=calls -f ${API}/genapi.awk ${API}/cublas_api.def > ${.TARGET}

conf_data.o: conf_calls.inc

.include <bsd.prog.mk>
