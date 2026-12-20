# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# nvkms-info and the consistency check for the linked library schema.

PROG=		nvkms-info
BINDIR?=	/usr/sbin
MAN=		nvkms-info.8
SRCS=		nvkms-info.c
CFLAGS+=	-I${.CURDIR}/../include -I${.CURDIR}/../../libnvrm/include -std=gnu11 -Wall -Wextra -Werror
LDFLAGS+=	-L${LIBNVKMS_OBJ} -L${LIBNVRM_OBJ}
LDADD=		-lnvkms -lnvrm
DPADD=		${LIBNVKMS_OBJ}/libnvkms.a ${LIBNVRM_OBJ}/libnvrm.a
SCHEMA=		${.CURDIR}/../schema/nvkms-info-2.schema.json

FILES=		${SCHEMA} ${.CURDIR}/../schema/nvkms-info-1.schema.json
FILESDIR=	${SHAREDIR}/nvkms/schema

all: schema-check
schema-check: ${PROG}
	@LD_LIBRARY_PATH=${LIBNVKMS_OBJ}:${LIBNVRM_OBJ} ./${PROG} --schema | cmp -s - ${SCHEMA} || \
	    { echo "nvkms-info: rebuild libnvkms with the current ${SCHEMA}"; exit 1; }

.include <bsd.prog.mk>
