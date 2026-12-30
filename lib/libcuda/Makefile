# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

LIB=		cuda
SHLIB_MAJOR=	1
VERSION_MAP=	${.CURDIR}/Version.map
VERSION_MAP_AWK=	${.CURDIR}/version_map.awk
SRCS=		cuda_core.c cuda_device.c cuda_registry.c cuda_registry_provider.c \
		cuda_registry_device.c cuda_registry_context.c cuda_context_stack.c \
		cuda_registry_alloc.c cuda_fake.c cuda_fake_memory.c \
		cuda_fake_launch.c cuda_fake_profiles.c cuda_nvrm.c \
		cuda_nvrm_calls.c cuda_nvrm_device.c cuda_nvrm_memory.c \
		cuda_nvrm_launch.c cuda_mem.c cuda_ctx.c \
		cuda_array.c cuda_array_copy.c \
		cuda_mem_copy.c cuda_mem_pitched.c cuda_errors.c cuda_backend.c \
		cuda_version.c cuda_uuid.c cuda_ptx.c cuda_ptx_lex.c \
		cuda_ptx_decl.c cuda_ptx_entry.c cuda_ptx_module.c \
		cuda_compiler.c cuda_compiler_module.c cuda_compiler_process.c ptx_lower.c ptx_lower_source.c ptx_lower_select.c ptx_lower_bytes.c ptx_lower_fields.c ptx_lower_video.c ptx_lower_half.c ptx_lower_convert.c ptx_lower_warp.c ptx_lower_mma.c ptx_lower_mma_parse.c \
		cuda_module.c cuda_module_file.c cuda_module_image.c cuda_module_cubin.c \
		cuda_module_build.c cuda_module_params.c cuda_module_launch.c cuda_module_legacy.c \
		cuda_sync.c cuda_stream.c cuda_event.c cuda_fake_sync.c \
		cuda_nvrm_sync.c cuda_vmm.c cuda_vmm_map.c cuda_fake_vmm.c \
		cuda_nvrm_vmm.c cuda_pointer.c cuda_mem_async.c \
		cuda_func_attr.c cuda_occupancy.c cuda_launch_ex.c \
		cuda_graph.c cuda_graph_dot.c cuda_graph_kernel.c \
		cuda_graph_actions.c cuda_graph_edges.c cuda_graph_exec.c \
		cuda_module_fatbin.c ${CUBIN_SRCS} ${CONTAINER_SRCS}
# The profiles of the fake provider are test data under test/fixtures.
# The reader of the cuda-native cubin is the one of the SDK tools.
CNFATBIN?=	${.CURDIR}/../cuda-native/fatbin
.PATH.c: ${.CURDIR}/test/fixtures
.PATH:		${CNFATBIN} ${.CURDIR}/../cuda-native/ptxas
CONTAINER_SRCS!=	sh "${CNFATBIN}/../sources.sh" container "${CNFATBIN}"
CUBIN_SRCS!=	sh "${CNFATBIN}/../sources.sh" cubin "${CNFATBIN}"
INCSDIR=	${INCLUDEDIR}
INCS=		${.CURDIR}/../cuda-native/sdk/include/cuda.h
# The calls of cuda.h that need its types are in headers of their own,
# which cuda.h includes by this path.
INCSGROUPS=	INCS NATIVEINCS
NATIVEINCSDIR=	${INCLUDEDIR}/cuda_native
NATIVEINCS=	${.CURDIR}/../cuda-native/sdk/include/cuda_native/cuda_vmm.h \
		${.CURDIR}/../cuda-native/sdk/include/cuda_native/cuda_ptr.h \
		${.CURDIR}/../cuda-native/sdk/include/cuda_native/cuda_kernel.h \
		${.CURDIR}/../cuda-native/sdk/include/cuda_native/cuda_graph.h
MAN=		man/libcuda.3
DPSRCS=		${.OBJDIR}/cuda_exports.inc
CLEANFILES=	cuda_exports.inc
# The man links and the proc-address table share the one exported-name list;
# both come from the one Version.map parser, in its two modes.
CUDA_FUNCS!=	awk -f "${VERSION_MAP_AWK}" -v mode=names "${VERSION_MAP}"
.for f in ${CUDA_FUNCS}
MLINKS+=	libcuda.3 ${f}.3
.endfor
CFLAGS+=	-I${.OBJDIR} -I${.CURDIR} -I${.CURDIR}/../cuda-native/sdk/include \
		-I${CNFATBIN} \
		-I${.CURDIR}/../libnvrm/include \
		-std=gnu11 -Wall -Wextra -Werror
.if ${CUDA_NATIVE_TESTING:Uno} == "yes"
CFLAGS+=	-DCUDA_NATIVE_TESTING
.endif
WARNS?=		3
# Function addresses in the proc table must be the exported implementations.
LDFLAGS+=	-Wl,-Bsymbolic-functions
# pthread_once needs libthr in an out-of-tree build; libc's stub is not enough.
LDADD=		-lthr

# The proc-address table is generated from the exported-name list.  The
# generated file is a prerequisite of every object flavour of cuda_core.c,
# which includes it: the plain object, the shared-object one and the profiled
# ones.  Without those edges a build of one flavour can start before the
# generated file exists.  The generation writes a temporary file and renames
# it only after the parser succeeds.  A failed run removes the temporary file
# and the include it was to replace, so a failed generation leaves no stale
# table behind and the next build regenerates the whole table.  Every path
# the recipe expands is quoted, so a path that carries a shell command stays
# a path and does not become a command.
${.OBJDIR}/cuda_exports.inc: ${VERSION_MAP} ${VERSION_MAP_AWK}
	@test -n "${.OBJDIR}" || { echo "libcuda: the object directory is empty" >&2; exit 1; }
	awk -f "${VERSION_MAP_AWK}" -v mode=include "${VERSION_MAP}" > "${.OBJDIR}/cuda_exports.inc.tmp" && mv -f "${.OBJDIR}/cuda_exports.inc.tmp" "${.TARGET}" || { rm -f "${.OBJDIR}/cuda_exports.inc.tmp" "${.TARGET}"; exit 1; }

cuda_core.o cuda_core.pico cuda_core.po cuda_core.pieo: ${.OBJDIR}/cuda_exports.inc

.include <bsd.lib.mk>
