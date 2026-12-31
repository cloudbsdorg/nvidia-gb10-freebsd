# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm.  Needs NVIDIA's open-gpu-kernel-modules headers (MIT), fetched by
# scripts/fetch-sources.sh.  The version of those headers has one source:
# the ogkm_tag line of SOURCES.  The default header path is built from it, and
# the build refuses when NVRM_RM_VERSION in nvrm.h names another version.
#   make OGKM=/path/to/open-gpu-kernel-modules-<tag>
# The default is <repo>/work/sources/open-gpu-kernel-modules-<tag>.

OGKM_TAG!=	awk '$$1 == "ogkm_tag" { print $$2 }' ${.CURDIR}/../../SOURCES
OGKM?=	${GB10_WORK:U${.CURDIR}/../../work}/sources/open-gpu-kernel-modules-${OGKM_TAG}

.if empty(OGKM_TAG)
.error libnvrm: ${.CURDIR}/../../SOURCES has no ogkm_tag line (copy SOURCES with lib/)
.endif

.if !make(clean) && !make(cleandir) && !make(cleandepend)
.BEGIN:
	@have=$$(sed -n 's/^#define NVRM_RM_VERSION[[:space:]]*"\(.*\)".*/\1/p' \
	    ${.CURDIR}/include/nvrm/nvrm.h); \
	[ "$$have" = "${OGKM_TAG}" ] || { echo \
	    "libnvrm: nvrm.h says NVRM_RM_VERSION $$have, SOURCES ogkm_tag says ${OGKM_TAG}: change NVRM_RM_VERSION in include/nvrm/nvrm.h or the ogkm_tag line in SOURCES"; \
	    exit 1; }
.endif

LIB=		nvrm
SHLIB_MAJOR=	1
VERSION_MAP=	${.CURDIR}/Version.map
SRCS=		nvrm.c nvrm_cap.c nvrm_chan.c nvrm_chan_create.c \
		nvrm_chan_state.c nvrm_chan_submit.c nvrm_chip.c \
		nvrm_compat.c nvrm_compute.c nvrm_compute_check.c \
		nvrm_compute_kernel.c nvrm_compute_launch.c nvrm_compute_lmem.c nvrm_cs.c \
		nvrm_event.c nvrm_fake.c nvrm_fake_chan.c \
		nvrm_fake_chan_compute.c nvrm_fake_chan_methods.c \
		nvrm_fake_chan_run.c nvrm_fake_mem_attr.c \
		nvrm_fake_mem_client.c nvrm_fake_mem_ctl.c \
		nvrm_fake_mem_dev.c nvrm_fake_mem_gpu.c nvrm_fake_mem_obj.c \
		nvrm_fake_mem_share.c nvrm_fake_mem_va.c \
		nvrm_fake_fail.c nvrm_fake_monitor.c nvrm_fake_profile.c nvrm_fake_sem.c \
		nvrm_fake_uvm.c nvrm_rm_uvm.c \
		nvrm_family.c nvrm_fields.c nvrm_json.c nvrm_json_schema.c \
		nvrm_mem_attr.c nvrm_mem_client.c nvrm_mem_cmap.c \
		nvrm_mem_gmap.c nvrm_mem_managed.c \
		nvrm_mem_managed_gpu.c nvrm_mem_managed_chan.c nvrm_mem_managed_handover.c \
		nvrm_mem_managed_range.c \
		nvrm_mem_managed_verify.c nvrm_mem_obj.c nvrm_mem_share.c \
		nvrm_mem_va.c nvrm_memory_info.c nvrm_monitor.c nvrm_monitor_json.c \
		nvrm_monitor_schema.c nvrm_names.c nvrm_owner.c \
		nvrm_platform.c nvrm_procname.c nvrm_query.c \
		nvrm_registry.c nvrm_rm.c nvrm_rm_call.c nvrm_rm_chan.c \
		nvrm_rm_chan_alloc.c nvrm_rm_chan_class.c \
		nvrm_rm_chan_client.c nvrm_rm_gpu.c nvrm_rm_mem.c \
		nvrm_rm_mem_client.c nvrm_rm_mem_cpu.c nvrm_rm_mem_obj.c \
		nvrm_rm_mem_share.c nvrm_rm_mem_surface.c nvrm_rm_mem_va.c \
		nvrm_rm_monitor.c nvrm_rm_open.c nvrm_rm_osinfo.c \
		nvrm_rm_prop.c nvrm_sem_pool.c nvrm_sem_slot.c \
		nvrm_sem_wait.c nvrm_va.c nvrm_va_limit.c
# The chip data is one directory per family, chips/<family>/, named once in
# chips/nvrm_chips.def; the main source of each is chips/<family>/<family>.c.
CHIP_DIRS!=	awk -F'[()]' '/^NVRM_CHIP\(/ { print $$2 }' ${.CURDIR:Q}/chips/nvrm_chips.def
.for d in ${CHIP_DIRS}
.PATH:		${.CURDIR}/chips/${d}
SRCS+=		${d}.c
.endfor
# The fake backend's profiles are made-up test data, not part of the library:
# a test build names the file that holds them (make NVRM_FAKE_FIXTURES=<file>,
# tests/libnvrm/fixtures/nvrm_fake_profiles.c); the installed library links
# the empty table of nvrm_fake_profile_none.c.
.if defined(NVRM_FAKE_FIXTURES) && !empty(NVRM_FAKE_FIXTURES)
.if make(install) || make(realinstall) || make(installincludes) || make(beforeinstall)
.error libnvrm: NVRM_FAKE_FIXTURES names test data; an installed library carries no fake profile (build without it to install)
.endif
.PATH:		${NVRM_FAKE_FIXTURES:H}
SRCS+=		${NVRM_FAKE_FIXTURES:T}
.else
SRCS+=		nvrm_fake_profile_none.c
.endif
# What differs by host CPU architecture is one directory per platform,
# platform/<arch>/, named once in platform/nvrm_platforms.def; the source of
# each is platform/<arch>/nvrm_platform_<arch>.c.
PLATFORM_DIRS!=	awk -F'[()]' '/^NVRM_PLATFORM\(/ { print $$2 }' ${.CURDIR:Q}/platform/nvrm_platforms.def
.for d in ${PLATFORM_DIRS}
.PATH:		${.CURDIR}/platform/${d}
SRCS+=		nvrm_platform_${d}.c
.endfor
# What several chips use (the launch row both Blackwell families name) is in
# chips/shared/.
.PATH:		${.CURDIR}/chips/shared
SRCS+=		qmd.c qmd2.c qmd3.c qmd4.c qmd5.c
INCSDIR=	${INCLUDEDIR}/nvrm
INCS=		include/nvrm/nvrm.h include/nvrm/nvrm_info.h \
		include/nvrm/nvrm_device.h include/nvrm/nvrm_mem.h \
		include/nvrm/nvrm_fields.h include/nvrm/nvrm_version.h \
		include/nvrm/nvrm_chan.h include/nvrm/nvrm_compute.h \
		include/nvrm/nvrm_compute_abi.h include/nvrm/nvrm_event.h \
		include/nvrm/nvrm_monitor.h include/nvrm/nvrm_sem.h \
		include/nvrm/nvrm_managed.h
MAN=		man/nvrm.3 man/nvrm_mem.3 man/nvrm_chan.3 man/nvrm_compute.3 \
		man/nvrm_monitor.3 man/nvrm_sem.3 man/nvrm_event.3 \
		man/nvrm_managed.3 man/nvrm.7
# The man links come from Version.map, the one list of the exported calls:
# NVRM_1.0 (discovery), NVRM_1.2 (version numbers) and NVRM_2.0 (the version
# numbers that moved with the major) link to nvrm.3, NVRM_1.1 (memory and VA)
# and the memory calls of NVRM_2.1 to nvrm_mem.3, NVRM_1.3 (channels) to
# nvrm_chan.3, the nvrm_compute_ calls of NVRM_2.1 to nvrm_compute.3, NVRM_2.2
# (monitor) to nvrm_monitor.3 and the nvrm_sem_ and nvrm_event_ calls of
# NVRM_2.3 to nvrm_sem.3 and nvrm_event.3, and the nvrm_managed_ calls of
# NVRM_2.4 to nvrm_managed.3; the rest of NVRM_2.4 (the device memory information and the RM
# instance accessor) links to nvrm.3.
NVRM_FUNCS!=	awk '/^NVRM_(1\.[02]|2\.[04]) /{v=1;next} /^}/{v=0} v && /^\t\tnvrm_/ && !/^\t\tnvrm_managed_/{sub(";","");if (!s[$$1]++) print $$1}' ${.CURDIR}/Version.map
NVRM_MEM_FUNCS!=	awk '/^NVRM_(1\.1|2\.[15]) /{v=1;next} /^}/{v=0} v && /^\t\tnvrm_/ && !/^\t\tnvrm_compute_/{sub(";","");print $$1}' ${.CURDIR}/Version.map
NVRM_CHAN_FUNCS!=	awk '/^NVRM_1\.3 /{v=1;next} /^}/{v=0} v && /^\t\tnvrm_/{sub(";","");print $$1}' ${.CURDIR}/Version.map
NVRM_COMPUTE_FUNCS!=	awk '/^NVRM_2\.1 /{v=1;next} /^}/{v=0} v && /^\t\tnvrm_compute_/{sub(";","");print $$1}' ${.CURDIR}/Version.map
NVRM_MON_FUNCS!=	awk '/^NVRM_2\.2 /{v=1;next} /^}/{v=0} v && /^\t\tnvrm_/{sub(";","");print $$1}' ${.CURDIR}/Version.map
NVRM_SEM_FUNCS!=	awk '/^NVRM_2\.3 /{v=1;next} /^}/{v=0} v && /^\t\tnvrm_sem_/{sub(";","");print $$1}' ${.CURDIR}/Version.map
NVRM_MANAGED_FUNCS!=	awk '/^NVRM_2\.4 /{v=1;next} /^}/{v=0} v && /^\t\tnvrm_managed_/{sub(";","");print $$1}' ${.CURDIR}/Version.map
NVRM_EVENT_FUNCS!=	awk '/^NVRM_2\.3 /{v=1;next} /^}/{v=0} v && /^\t\tnvrm_event_/{sub(";","");print $$1}' ${.CURDIR}/Version.map
.for f in ${NVRM_FUNCS}
MLINKS+=	nvrm.3 ${f}.3
.endfor
.for f in ${NVRM_MEM_FUNCS}
MLINKS+=	nvrm_mem.3 ${f}.3
.endfor
.for f in ${NVRM_CHAN_FUNCS}
MLINKS+=	nvrm_chan.3 ${f}.3
.endfor
.for f in ${NVRM_COMPUTE_FUNCS}
MLINKS+=	nvrm_compute.3 ${f}.3
.endfor
.for f in ${NVRM_MON_FUNCS}
MLINKS+=	nvrm_monitor.3 ${f}.3
.endfor
.for f in ${NVRM_SEM_FUNCS}
MLINKS+=	nvrm_sem.3 ${f}.3
.endfor
.for f in ${NVRM_EVENT_FUNCS}
MLINKS+=	nvrm_event.3 ${f}.3
.endfor
.for f in ${NVRM_MANAGED_FUNCS}
MLINKS+=	nvrm_managed.3 ${f}.3
.endfor
CFLAGS+=	-I${.CURDIR} -I${.CURDIR}/include -std=gnu11 -Wall -Wextra \
		-Wno-unused-parameter -Werror
# The table of names is shared with the fatbin reader: cn_names.h lives in
# lib/cuda-native/fatbin (the fatbin reader is compiled without an include
# path of its own, so the header has to sit next to it) and libnvrm reaches
# it the way lib/libcuda reaches ../cuda-native/sdk/include.
CFLAGS+=	-I${.CURDIR}/../cuda-native/fatbin
CFLAGS+=	-I${OGKM}/src/common/sdk/nvidia/inc \
		-I${OGKM}/src/common/sdk/nvidia/inc/ctrl \
		-I${OGKM}/src/nvidia/arch/nvalloc/unix/include \
		-I${OGKM}/src/common/inc
WARNS?=		3
# pthread_once for the backend registry.  LDADD, not LIBADD: LIBADD is only
# processed by a build inside the FreeBSD source tree (measured: out of tree it
# adds nothing, and libc's own pthread_once is a stub that never calls back).
# Only the PIC objects (the shared library) carry symbol versions; the static
# archive keeps the plain names.
SHARED_CFLAGS+=	-DNVRM_SHLIB
LDADD=		-lthr

.include <bsd.lib.mk>
