# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

PROG=		cuda-native-info
BINDIR?=	/usr/bin
SRCS=		cuda-native-info.c cuda-native-info-query.c \
		cuda-native-info-output.c escape.c cuda_version.c cuda_uuid.c
DPSRCS=		${.OBJDIR}/schema.inc
CLEANFILES=	schema.inc
MAN=		cuda-native-info.1
LIBCUDA_OBJ?=	${.OBJDIR}/..
SCHEMA=		${.CURDIR}/../schema/cuda-native-info-1.schema.json

.PATH: ${.CURDIR}/..
CFLAGS+=	-I. -I${.CURDIR} -I${.CURDIR}/.. \
		-I${.CURDIR}/../../cuda-native/sdk/include \
		-std=gnu11 -Wall -Wextra -Werror
.if ${CUDA_NATIVE_TESTING:Uno} == "yes"
CFLAGS+=	-DCUDA_NATIVE_TESTING
.endif
LDFLAGS+=	-L${LIBCUDA_OBJ}
LDADD=		-lcuda -lthr
DPADD=		${LIBCUDA_OBJ}/libcuda.so

FILES=		${SCHEMA}
FILESDIR=	${SHAREDIR}/cuda-native/schema

${.OBJDIR}/schema.inc: ${SCHEMA}
	awk '{ gsub(/\\/, "\\\\"); gsub(/"/, "\\\""); \
	    printf "\t\"%s\\n\"\n", $$0 }' ${SCHEMA} > ${.TARGET}

cuda-native-info-output.o cuda-native-info-output.pieo: ${.OBJDIR}/schema.inc

check: schema-check
schema-check: ${.OBJDIR}/schema.inc ${PROG}
	@LD_LIBRARY_PATH=${LIBCUDA_OBJ} ./${PROG} --schema | cmp -s - ${SCHEMA} || \
	    { echo "cuda-native-info: --schema differs from ${SCHEMA}"; exit 1; }
	@_names=`sed -n 's/.*"schema": { "const": "\([^"]*\)".*/\1/p' ${SCHEMA} | \
	    sort -u`; \
	[ -n "$$_names" ] || \
	    { echo "cuda-native-info: the schema names no schema"; exit 1; }; \
	for n in $$_names; do \
	    grep -q "define NATIVE_INFO_SCHEMA \"$$n\"" \
		${.CURDIR}/cuda-native-info-internal.h || \
		{ echo "cuda-native-info: cuda-native-info-internal.h does not \
define NATIVE_INFO_SCHEMA as $$n"; exit 1; }; \
	done

.include <bsd.prog.mk>
