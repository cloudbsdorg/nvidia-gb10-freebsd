# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libgpudecide: the vendor-free device decision core.  See gpu-decide(8) and
# gpudecide(3).
#
# No provider is built into this library.  A provider is a separate object
# that registers itself in the linker set gpudecide_providers; the installed
# library has none, so it names no chip, no vendor and no family.  The test
# provider of this slice lives in gpudecide_fake.c and is built into the
# test program only.

LIB=		gpudecide
SHLIB_MAJOR=	1
VERSION_MAP=	${.CURDIR}/Version.map
SRCS=		gpudecide_core.c gpudecide_json.c gpudecide_parse.c \
		gpudecide_text.c gpudecide_util.c
INCSDIR=	${INCLUDEDIR}/gpudecide
INCS=		include/gpudecide/gpudecide.h
MAN=		man/gpudecide.3
# The man links come from Version.map, the one list of the exported calls.
GPUDECIDE_FUNCS!=	awk '/^GPUDECIDE_1\.0 /{v=1;next} /^}/{v=0} v && /^\t\tgpudecide_/{sub(";","");print $$1}' ${.CURDIR}/Version.map
.for f in ${GPUDECIDE_FUNCS}
MLINKS+=	gpudecide.3 ${f}.3
.endfor
CFLAGS+=	-I${.CURDIR} -I${.CURDIR}/include -std=gnu11 -Wall -Wextra \
		-Wno-unused-parameter -Werror
WARNS?=		6

.include <bsd.lib.mk>
