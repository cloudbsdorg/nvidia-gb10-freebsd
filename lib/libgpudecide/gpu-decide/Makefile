# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# gpu-decide: decide what to do with the display devices of this box.  The
# tool is decide-only in this release: it prints the decision of every
# device and loads nothing.
#
# The tool links the library only.  The library carries no provider in this
# release, so the tool reports every device of the box as unclaimed; the
# provider of the slice is the test provider of the test suite.

PROG=		gpu-decide
BINDIR?=	/usr/sbin
SRCS=		gpu_decide.c
MAN=		gpu-decide.8
LIBGPUDECIDE_OBJ?=	${.CURDIR}/..
CFLAGS+=	-I${.CURDIR}/../include -std=gnu11 -Wall -Wextra -Werror
LDFLAGS+=	-L${LIBGPUDECIDE_OBJ}
LDADD=		-lgpudecide
DPADD=		${LIBGPUDECIDE_OBJ}/libgpudecide.a
WARNS?=		6

.include <bsd.prog.mk>
