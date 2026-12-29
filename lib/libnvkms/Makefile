# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvkms.  The NVKMS interface of the NVIDIA display driver, over
# /dev/nvidia-modeset, with a fake backend for the tests.  Needs NVIDIA's
# open-gpu-kernel-modules headers (MIT), fetched by scripts/fetch-sources.sh.
# The version of those headers has one source: the ogkm_tag line of SOURCES.
# The default header path is built from it, and the build refuses when
# NVKMS_BUILT_FOR_VERSION in nvkms.h names another version.
#   make OGKM=/path/to/open-gpu-kernel-modules-<tag>
# The default is <repo>/work/sources/open-gpu-kernel-modules-<tag>.

OGKM_TAG!=	awk '$$1 == "ogkm_tag" { print $$2 }' ${.CURDIR}/../../SOURCES
OGKM?=	${GB10_WORK:U${.CURDIR}/../../work}/sources/open-gpu-kernel-modules-${OGKM_TAG}

.if empty(OGKM_TAG)
.error libnvkms: ${.CURDIR}/../../SOURCES has no ogkm_tag line (copy SOURCES with lib/)
.endif

.if !make(clean) && !make(cleandir) && !make(cleandepend)
.BEGIN:
	@have=$$(sed -n 's/^#define NVKMS_BUILT_FOR_VERSION[[:space:]]*"\(.*\)".*/\1/p' \
	    ${.CURDIR}/include/nvkms/nvkms.h); \
	[ "$$have" = "${OGKM_TAG}" ] || { echo \
	    "libnvkms: nvkms.h says NVKMS_BUILT_FOR_VERSION $$have, SOURCES ogkm_tag says ${OGKM_TAG}: change NVKMS_BUILT_FOR_VERSION in include/nvkms/nvkms.h or the ogkm_tag line in SOURCES"; \
	    exit 1; }
.endif

LIB=		nvkms
SHLIB_MAJOR=	1
VERSION_MAP=	${.CURDIR}/Version.map
SRCS=		nvkms.c nvkms_edid.c nvkms_json.c nvkms_json_schema.c \
		nvkms_names.c nvkms_query.c nvkms_registry.c
# Read the provider paths once. The generated header supplies archive
# references from the same basenames that make adds to SRCS.
PROVIDER_LIST=	${.CURDIR}/nvkms_providers.def
NVKMS_PROVIDERS!=	awk 'NF && $$1 !~ /^\#/ { print $$1 }' ${PROVIDER_LIST:Q}
.for provider in ${NVKMS_PROVIDERS}
.PATH:		${.CURDIR}/${provider:H}
SRCS+=		${provider:T}
.endfor
SRCS+=		nvkms_provider_table.h
CLEANFILES+=	nvkms_provider_table.h nvkms_provider_table.h.tmp

nvkms_provider_table.h: .NOTMAIN ${PROVIDER_LIST} ${.CURDIR}/Makefile
	: > ${.TARGET}.tmp
.for provider in ${NVKMS_PROVIDERS}
	@printf 'NVKMS_PROVIDER(%s)\n' ${provider:T:R} >> ${.TARGET}.tmp
.endfor
	mv ${.TARGET}.tmp ${.TARGET}

# Embed the installed JSON Schema verbatim.
SCHEMA=		${.CURDIR}/schema/nvkms-info-2.schema.json
SRCS+=		nvkms_schema.h
CLEANFILES+=	nvkms_schema.h nvkms_schema.h.tmp
CFLAGS+=	-I${.OBJDIR}

nvkms_schema.h: .NOTMAIN ${SCHEMA}
	/usr/bin/file2c 'static const unsigned char nvkms_schema[] = {' '};' \
	    < ${SCHEMA} > ${.TARGET}.tmp
	mv ${.TARGET}.tmp ${.TARGET}

# The fake backend's fixtures are made-up test data, not part of the library:
# a test build names the file that holds them (make NVKMS_FAKE_FIXTURES=<file>,
# tests/libnvkms/fixtures/nvkms_fake_profiles.c); the installed library links
# the empty table of nvkms_fake_profile_none.c.
.if defined(NVKMS_FAKE_FIXTURES) && !empty(NVKMS_FAKE_FIXTURES)
.if make(install) || make(realinstall) || make(installincludes) || make(beforeinstall)
.error libnvkms: NVKMS_FAKE_FIXTURES names test data; an installed library carries no fixture (build without it to install)
.endif
.PATH:		${NVKMS_FAKE_FIXTURES:H}
SRCS+=		${NVKMS_FAKE_FIXTURES:T}
.else
SRCS+=		nvkms_fake_profile_none.c
.endif
INCSDIR=	${INCLUDEDIR}/nvkms
INCS=		include/nvkms/nvkms.h include/nvkms/nvkms_info.h \
		include/nvkms/nvkms_device.h include/nvkms/nvkms_json.h
MAN=		man/nvkms.3 man/nvkms.7
# The man links come from Version.map, the one list of the exported calls:
# every call of NVKMS_1.0 links to nvkms.3.
NVKMS_FUNCS!=	awk -f ${.CURDIR:Q}/manual_aliases.awk ${VERSION_MAP:Q}
.for f in ${NVKMS_FUNCS}
MLINKS+=	nvkms.3 ${f}.3
.endfor
CFLAGS+=	-I${.CURDIR} -I${.CURDIR}/include -std=gnu11 -Wall -Wextra \
		-Wno-unused-parameter -Werror
# The public headers of libnvrm: the version type and the GPU discovery.
CFLAGS+=	-I${.CURDIR}/../libnvrm/include
# The directory the built libnvrm is in (its objects, when the build of
# libnvrm kept them out of the tree).
LIBNVRM_OBJ?=	${.CURDIR}/../libnvrm
LDFLAGS+=	-L${LIBNVRM_OBJ}
# The NVIDIA headers of the NVKMS interface (MIT) and the ones they include.
CFLAGS+=	-I${OGKM}/src/nvidia-modeset/interface \
		-I${OGKM}/src/common/sdk/nvidia/inc \
		-I${OGKM}/src/common/sdk/nvidia/inc/ctrl \
		-I${OGKM}/src/common/unix/common/inc \
		-I${OGKM}/src/common/inc
WARNS?=		3
# Only the PIC objects (the shared library) carry symbol versions; the static
# archive keeps the plain names.
SHARED_CFLAGS+=	-DNVKMS_SHLIB
LDADD=		-lnvrm

.include <bsd.lib.mk>
