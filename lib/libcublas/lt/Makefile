# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcublasLt.so.13: the cuBLASLt subset.  libcublas links it, so a program
# that links either finds every name.

LIB=		cublasLt
SHLIB_MAJOR=	13
VERSION_MAP=	${.CURDIR}/Version.map
API=		${.CURDIR}/../api
SRCS=		cublaslt_handle.c cublaslt_status.c cublaslt_object.c cublaslt_algo.c \
		cublaslt_matmul.c cublaslt_transform.c \
		cublaslt_api_gen.c
SDKINC?=	${.CURDIR}/../../cuda-native/sdk/include
CFLAGS+=	-I${.OBJDIR} -I${.CURDIR} -I${API} \
		-I${SDKINC} -std=gnu11 -Wall -Wextra -Werror
WARNS?=		3
CLEANFILES+=	cublaslt_api_gen.c cublas_api_args.h
LDFLAGS+=	-Wl,-z,origin -Wl,-rpath,'$$ORIGIN'

# Optional narrow-input CUDA-core kernels built with the native SDK.
CUDA_NATIVE_SDK?=
.if !empty(CUDA_NATIVE_SDK)
CUDA_CXX!=	${CUDA_NATIVE_SDK}/bin/cuda-native-clang
CB_MODE=	plain
# The recipe of the stage is the scalar PTX.  CB_SCALAR_PTX=no builds the kernels as clang wrote them: kernels such as reduce_kernel make
# the native compiler panic then, so that build is only for work on the compiler, and it says so.
CB_SCALAR_PTX?=	yes
.if ${CB_SCALAR_PTX} == "no"
.info CB_SCALAR_PTX=no: this build is NOT the recipe of the stage (the kernels are not lowered to the scalar PTX)
.endif
.if ${CB_SCALAR_PTX} == "yes"
CB_LOWER=	${.CURDIR}/../device/scalar_ptx.py
CUDA_CXX:=	python3 ${CB_LOWER} ${CUDA_CXX}
CB_MODE=	scalar
.endif
# The capabilities the device code is built for: a cubin for each of CUDA_CUBIN_SMS and the PTX of CUDA_PTX_SM, which a
# card with no cubin of its own compiles when the module loads.
CUDA_CUBIN_SMS?=	75 86 120 121
CUDA_PTX_SM?=	75
CUDA_ARCH_FLAGS=	${CUDA_CUBIN_SMS:@sm@--cuda-gpu-arch=sm_${sm}@} --cuda-include-ptx=sm_${CUDA_PTX_SM}
# The lowering is a mode of the build: see the Makefile of libcublas.
CB_MODE_STAMP=	cb-scalar-ptx-${CB_MODE}.stamp
CB_SDK_DEPS!=	ls ${SDKINC}/cublas*.h ${SDKINC}/cuComplex.h ${SDKINC}/library_types.h 2> /dev/null || :
CB_ARCH_STAMP=	cb-archs-${CUDA_CUBIN_SMS:ts_}-ptx${CUDA_PTX_SM}.stamp
CB_LOWER_DEP=	${CB_LOWER} ${CB_MODE_STAMP} ${CB_ARCH_STAMP} ${CB_SDK_DEPS}
${CB_MODE_STAMP}:
	rm -f cb-scalar-ptx-*.stamp
	touch ${.TARGET}
CLEANFILES+=	cb-scalar-ptx-*.stamp
# The capabilities are a dependency too: an object made for other ones is not the one to keep.
${CB_ARCH_STAMP}:
	rm -f cb-archs-*.stamp
	touch ${.TARGET}
CLEANFILES+=	cb-archs-*.stamp
CUDAFLAGS=	-x cuda --cuda-path=${CUDA_NATIVE_SDK} ${CUDA_ARCH_FLAGS} -O2 -Wno-unknown-cuda-version \
		-Wall -Wextra -Werror -I${SDKINC}
CFLAGS+=	-DCB_HAVE_DEVICE
LDFLAGS+=	-L${CUDA_NATIVE_SDK}/lib64
LDADD+=		-lcudart
OBJS+=		cublaslt_narrow.o cublaslt_transform_kernel.o
NARROW_CUDA=	${.CURDIR}/../device/cublaslt_narrow.cu
NARROW_DEPS=	${CB_LOWER_DEP} ${NARROW_CUDA} ${.CURDIR}/cublaslt_narrow.h ${.CURDIR}/../gemm_cell.h ${.CURDIR}/../gemm_math.h
cublaslt_narrow.o: ${NARROW_DEPS}
	PATH=${CUDA_NATIVE_SDK}/bin:${PATH} ${CUDA_CXX} ${CUDAFLAGS} \
	    -c ${NARROW_CUDA} -o ${.TARGET}
cublaslt_narrow.pico: ${NARROW_DEPS}
	PATH=${CUDA_NATIVE_SDK}/bin:${PATH} ${CUDA_CXX} ${CUDAFLAGS} -fPIC \
	    -c ${NARROW_CUDA} -o ${.TARGET}
TRANSFORM_CUDA=	${.CURDIR}/../device/cublaslt_transform.cu
TRANSFORM_DEPS=	${CB_LOWER_DEP} ${TRANSFORM_CUDA} ${.CURDIR}/cublaslt_transform.h \
		${.CURDIR}/../matrix_add_math.h ${.CURDIR}/../vector_value.h \
		${.CURDIR}/../gemm_math.h \
		${SDKINC}/cublasLt.h
cublaslt_transform_kernel.o: ${TRANSFORM_DEPS}
	PATH=${CUDA_NATIVE_SDK}/bin:${PATH} ${CUDA_CXX} ${CUDAFLAGS} \
	    -c ${TRANSFORM_CUDA} -o ${.TARGET}
cublaslt_transform_kernel.pico: ${TRANSFORM_DEPS}
	PATH=${CUDA_NATIVE_SDK}/bin:${PATH} ${CUDA_CXX} ${CUDAFLAGS} -fPIC \
	    -c ${TRANSFORM_CUDA} -o ${.TARGET}
.endif

# The wrappers of the wide entry points and their argument structs are
# written from the signatures of the reference (api/cublas_api.def).
cublas_api_args.h: ${API}/cublas_api.def ${API}/genapi.awk
	awk -v mode=header -v select=lt -f ${API}/genapi.awk \
	    ${API}/cublas_api.def > ${.TARGET}

cublaslt_api_gen.c: ${API}/cublas_api.def ${API}/genapi.awk cublas_api_args.h
	awk -v mode=wrapper -v select=lt -f ${API}/genapi.awk \
	    ${API}/cublas_api.def > ${.TARGET}

cublaslt_matmul.o cublaslt_matmul.pico cublaslt_api_gen.o cublaslt_api_gen.pico \
    cublaslt_transform.o cublaslt_transform.pico: cublas_api_args.h

# A build for another machine than this one (a cross build): CROSS_TARGET names the triple, SYSROOT the files of the target's base
# system (its /usr/include, /usr/lib and /lib), CROSS_LIBDIR the directory of the target's libcudart.so and libcuda.so.  The C, the
# CUDA host side and the link then use that triple and sysroot, with lld; nothing changes when CROSS_TARGET is empty.
# The Makefiles put their objects in the tree (MAKEOBJDIR is not read): run a cross build in a copy.  CROSS_LIBDIR must hold
# libcudart.so and libcuda.so of the target.
CROSS_TARGET?=
SYSROOT?=
CROSS_LIBDIR?=
.if !empty(CROSS_TARGET)
.if empty(SYSROOT)
.error CROSS_TARGET needs SYSROOT, the files of the target base system
.endif
CFLAGS+=	--target=${CROSS_TARGET} --sysroot=${SYSROOT}
LDFLAGS:=	--target=${CROSS_TARGET} --sysroot=${SYSROOT} -fuse-ld=lld ${CROSS_LIBDIR:D-L${CROSS_LIBDIR}} ${LDFLAGS}
.if defined(CUDAFLAGS)
CUDAFLAGS+=	--target=${CROSS_TARGET} --sysroot=${SYSROOT}
.endif
.endif

.include <bsd.lib.mk>
