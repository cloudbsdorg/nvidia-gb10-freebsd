# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcublas.so.13: the cuBLAS subset that ggml's CUDA backend calls, on our
# own kernels.  It links libcublasLt (lt/), so a program that links either
# finds every name.

LIB=		cublas
SHLIB_MAJOR=	13
VERSION_MAP=	${.CURDIR}/Version.map
API=		${.CURDIR}/api
SRCS=		cublas_handle.c cublas_status.c cublas_gemm.c \
		cublas_backend.c cublas_check.c cublas_host.c cublas_refuse.c \
		cublas_grouped.c cublas_api_gen.c
SRCS+=		cublas_gemv.c cublas_geam.c
SRCS+=		cublas_transfer.c
SRCS+=		cublas_vector_reduce.c
SRCS+=		cublas_vector_update.c
# The scaled norm only takes square roots of nonnegative values.
CFLAGS.cublas_vector_reduce.c+=	-fno-math-errno
SRCS+=		cublas_trsm.c
SRCS+=		cublas_trmm.c
SRCS+=		cublas_lu_factor.c
SRCS+=		cublas_lu_solve.c
SRCS+=		cublas_getri.c
SRCS+=		cublas_matinv.c
SRCS+=		cublas_gels.c
SRCS+=		cublas_dgmm.c
SRCS+=		cublas_rankk.c
SRCS+=		cublas_ger.c
# The shared QR norm only takes square roots of nonnegative values.
CFLAGS.cublas_gels.c+=	-fno-math-errno
SRCS+=		cublas_qr.c
# The scaled QR norm only takes square roots of nonnegative values.
CFLAGS.cublas_qr.c+=	-fno-math-errno
INCSDIR=	${INCLUDEDIR}
SDK_HEADERS=	${.CURDIR}/../cuda-native/sdk/include
INCS=		${SDK_HEADERS}/cublas_v2.h ${SDK_HEADERS}/cublasLt.h \
		${SDK_HEADERS}/library_types.h ${SDK_HEADERS}/cuComplex.h \
		${SDK_HEADERS}/cublas_gemv_api.h
MAN=		man/libcublas.3
SDKINC?=	${SDK_HEADERS}
LT_OBJ?=	${.OBJDIR}/../lt
CFLAGS+=	-I${.OBJDIR} -I${.CURDIR} -I${API} \
		-I${SDKINC} -std=gnu11 -Wall -Wextra -Werror
WARNS?=		3
CLEANFILES+=	cublas_api_gen.c cublas_api_args.h
INCS+=		${SDK_HEADERS}/cublas_solver_api.h ${SDK_HEADERS}/cublas_transfer.h
INCS+=		${SDK_HEADERS}/cublas_trmm_api.h
INCS+=		${SDK_HEADERS}/cublas_geam_api.h ${SDK_HEADERS}/cublas_vector_update_api.h
INCS+=		${SDK_HEADERS}/cublas_rankk_api.h
INCS+=		${SDK_HEADERS}/cublas_ger_api.h
LDFLAGS+=	-L${LT_OBJ} -Wl,-z,origin -Wl,-rpath,'$$ORIGIN'
LDADD=		-lcublasLt

# The device backend: its kernels are CUDA C++ built by the native toolchain,
# so it needs the cuda-native SDK tree (CUDA_NATIVE_SDK, the directory
# mksdk.sh built).  Without it the library builds with no device kernels and
# a GEMM on the device backend answers CUBLAS_STATUS_NOT_SUPPORTED.
CUDA_NATIVE_SDK?=
.if !empty(CUDA_NATIVE_SDK)
# cuda-native-clang prints the path of the clang++ the SDK uses (cuda-native-clang(1)),
# so the != assignment is the compiler's path.
CUDA_SDK_PATH=	${CUDA_NATIVE_SDK:Q}
CUDA_CXX!=	${CUDA_SDK_PATH}/bin/cuda-native-clang
# CB_SCALAR_PTX=yes lowers each kernel to the scalar PTX subset that the
# native ptxas accepts (device/scalar_ptx.py) before it is assembled.
CB_LOWER=
CB_LOWER_RUN=
CB_MODE=	plain
# The recipe of the stage is the scalar PTX.  CB_SCALAR_PTX=no builds the kernels as clang wrote them: kernels such as reduce_kernel make
# the native compiler panic then, so that build is only for work on the compiler, and it says so.
CB_SCALAR_PTX?=	yes
.if ${CB_SCALAR_PTX} == "no"
.info CB_SCALAR_PTX=no: this build is NOT the recipe of the stage (the kernels are not lowered to the scalar PTX)
.endif
.if ${CB_SCALAR_PTX} == "yes"
CB_LOWER=	${.CURDIR}/device/scalar_ptx.py
CB_LOWER_RUN=	python3 ${CB_LOWER:Q}
CB_MODE=	scalar
.endif
# The capabilities the device code is built for (see the same lines of lt/Makefile): a cubin for each of CUDA_CUBIN_SMS
# and the PTX of CUDA_PTX_SM, which a card with no cubin of its own compiles when the module loads.
CUDA_CUBIN_SMS?=	75 86 120 121
CUDA_PTX_SM?=	75
CUDA_ARCH_FLAGS=	${CUDA_CUBIN_SMS:@sm@--cuda-gpu-arch=sm_${sm}@} --cuda-include-ptx=sm_${CUDA_PTX_SM}
# The lowering is a mode of the build, not only a script: an object made in the other mode is
# not the one to keep.  Every device object depends on a stamp that is named for the mode; a run
# in another mode finds no stamp of that name, makes it (and removes the other one), and the
# objects of the old mode are older than it.
CB_MODE_STAMP=	cb-scalar-ptx-${CB_MODE}.stamp
# The headers of the SDK that belong to the library are read by every device source (through
# cublas_v2.h and the headers it includes): all of them, so that no list has to be kept right by hand.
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
CUDA_COMPILE=	PATH=${CUDA_SDK_PATH}/bin:${PATH:Q} ${CB_LOWER_RUN} ${CUDA_CXX:Q}
CUDAFLAGS=	-x cuda --cuda-path=${CUDA_SDK_PATH} ${CUDA_ARCH_FLAGS} -O2 -Wno-unknown-cuda-version \
		-Wall -Wextra -Werror -I${.CURDIR} -I${API}
CFLAGS+=	-DCB_HAVE_DEVICE
LDFLAGS+=	-L${CUDA_SDK_PATH}/lib64
LDADD+=		-lcudart
OBJS+=		cublas_device.o cublas_gemv_device.o cublas_geam_device.o
# Keep the runtime type switches free of PTX lookup tables.
GEAM_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
GEAM_DEVICE=	${.CURDIR}/device/cublas_geam.cu
GEAM_DEPS=	${GEAM_DEVICE} ${.CURDIR}/cublas_geam.h ${.CURDIR}/matrix_add_math.h \
		${.CURDIR}/vector_value.h ${.CURDIR}/gemm_math.h ${SDKINC}/cublas_geam_api.h
cublas_geam_device.o: ${GEAM_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${GEAM_CUDAFLAGS} \
	    -c ${GEAM_DEVICE} -o ${.TARGET}
cublas_geam_device.pico: ${GEAM_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${GEAM_CUDAFLAGS} -fPIC \
	    -c ${GEAM_DEVICE} -o ${.TARGET}
CUDA_DEPS=	${.CURDIR}/device/cublas_device.cu ${.CURDIR}/gemm_cell.h \
		${.CURDIR}/gemm_math.h \
		${.CURDIR}/cublas_backend.h ${.CURDIR}/cublas_internal.h \
		${API}/cb_gemm.h ${SDKINC}/cublas_v2.h ${SDKINC}/cuComplex.h
cublas_device.o: ${CUDA_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} -I${SDKINC} \
	    -c ${.CURDIR}/device/cublas_device.cu -o ${.TARGET}
cublas_device.pico: ${CUDA_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} -I${SDKINC} -fPIC \
	    -c ${.CURDIR}/device/cublas_device.cu -o ${.TARGET}
GEMV_DEVICE=	${.CURDIR}/device/cublas_gemv_device.cu
GEMV_DEPS=	${.CURDIR}/device/scalar_load.h ${GEMV_DEVICE} ${.CURDIR}/gemv_math.h ${.CURDIR}/cublas_gemv.h \
		${SDKINC}/cublas_v2.h ${SDKINC}/cublas_gemv_api.h \
		${SDKINC}/cuComplex.h \
		${.CURDIR}/cublas_backend.h ${API}/cb_gemm.h ${.CURDIR}/gemm_math.h
cublas_gemv_device.o: ${GEMV_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} \
	    -iquote${SDKINC} -c ${GEMV_DEVICE} -o ${.TARGET}
cublas_gemv_device.pico: ${GEMV_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} \
	    -iquote${SDKINC} -fPIC -c ${GEMV_DEVICE} -o ${.TARGET}
OBJS+=		cublas_vector_update_device.o
VECTOR_UPDATE_DEPS= ${.CURDIR}/device/cublas_vector_update.cu \
		${.CURDIR}/cublas_vector_update.h ${.CURDIR}/vector_value.h \
		${.CURDIR}/gemm_math.h

cublas_vector_update_device.o: ${VECTOR_UPDATE_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} \
	    -c ${.CURDIR}/device/cublas_vector_update.cu -o ${.TARGET}
cublas_vector_update_device.pico: ${VECTOR_UPDATE_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} -fPIC \
	    -c ${.CURDIR}/device/cublas_vector_update.cu -o ${.TARGET}
OBJS+=		cublas_trsm_device.o
TRSM_DEVICE=	${.CURDIR}/device/cublas_trsm_device.cu
TRSM_DEPS=	${.CURDIR}/device/scalar_load.h ${TRSM_DEVICE} ${.CURDIR}/trsm_math.h ${.CURDIR}/cublas_trsm.h \
		${.CURDIR}/trmv_math.h ${.CURDIR}/complex_f64_math.h \
		${.CURDIR}/gemm_math.h ${SDK_HEADERS}/cuComplex.h \
		${.CURDIR}/cublas_backend.h ${API}/cb_gemm.h \
		${SDK_HEADERS}/cublas_solver_api.h
cublas_trsm_device.o: ${TRSM_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} \
	    -c ${TRSM_DEVICE} -o ${.TARGET}
cublas_trsm_device.pico: ${TRSM_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} -fPIC \
	    -c ${TRSM_DEVICE} -o ${.TARGET}
OBJS+=		cublas_lu_solve_device.o
LU_SOLVE_MATH_DEPS=	${.CURDIR}/lu_solve_math.h ${.CURDIR}/device/scalar_load.h \
		${.CURDIR}/trsm_math.h ${.CURDIR}/cublas_trsm.h \
		${.CURDIR}/complex_f64_math.h ${.CURDIR}/gemm_math.h \
		${SDK_HEADERS}/cublas_solver_api.h
LU_SOLVE_DEPS=	${.CURDIR}/device/cublas_lu_solve.cu ${LU_SOLVE_MATH_DEPS}
cublas_lu_solve_device.o: ${LU_SOLVE_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} \
	    -c ${.CURDIR}/device/cublas_lu_solve.cu -o ${.TARGET}
cublas_lu_solve_device.pico: ${LU_SOLVE_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} -fPIC \
	    -c ${.CURDIR}/device/cublas_lu_solve.cu -o ${.TARGET}
.endif

# The absolute reduction kernel shares its arithmetic with the host backend.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_vector_reduce_device.o
REDUCE_CUDA=	${.CURDIR}/device/cublas_vector_reduce.cu
REDUCE_DEPS=	${.CURDIR}/device/norm_root.h ${REDUCE_CUDA} ${.CURDIR}/vector_reduce_math.h \
		${.CURDIR}/vector_value.h ${.CURDIR}/gemm_math.h
cublas_vector_reduce_device.o: ${REDUCE_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} \
	    -c ${REDUCE_CUDA} -o ${.TARGET}
cublas_vector_reduce_device.pico: ${REDUCE_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} -fPIC \
	    -c ${REDUCE_CUDA} -o ${.TARGET}
.endif

# Batched LU factorization uses one native device lane per matrix.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_lu_factor_device.o
LU_FACTOR_CUDA=	${.CURDIR}/device/cublas_lu_factor.cu
LU_FACTOR_MATH_DEPS=	${.CURDIR}/lu_factor_math.h \
		${.CURDIR}/lu_scalar_math.h ${.CURDIR}/complex_f64_math.h \
		${SDK_HEADERS}/cuComplex.h ${SDK_HEADERS}/cublas_solver_api.h
LU_FACTOR_DEPS=	${LU_FACTOR_CUDA} ${LU_FACTOR_MATH_DEPS}
cublas_lu_factor_device.o: ${LU_FACTOR_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} \
	    -c ${LU_FACTOR_CUDA} -o ${.TARGET}
cublas_lu_factor_device.pico: ${LU_FACTOR_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${CUDAFLAGS} -fPIC \
	    -c ${LU_FACTOR_CUDA} -o ${.TARGET}
.endif

# Batched GETRI uses one lane per matrix and solves in caller storage.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_getri_device.o
GETRI_DEVICE=	${.CURDIR}/device/cublas_getri.cu
# Native PTX module loading requires code without initialized lookup tables.
GETRI_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
GETRI_DEPS=	${GETRI_DEVICE} ${.CURDIR}/cublas_getri.h \
		${.CURDIR}/matrix_memory_region.h \
		${.CURDIR}/lu_inverse_math.h ${LU_SOLVE_MATH_DEPS} \
		${.CURDIR}/vector_value.h
cublas_getri_device.o: ${GETRI_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${GETRI_CUDAFLAGS} \
	    -iquote${SDKINC} -c ${GETRI_DEVICE} -o ${.TARGET}
cublas_getri_device.pico: ${GETRI_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${GETRI_CUDAFLAGS} -fPIC \
	    -iquote${SDKINC} -c ${GETRI_DEVICE} -o ${.TARGET}
.endif

# Batched MATINV reuses one typed factor tile per device block.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_matinv_device.o
MATINV_DEVICE=	${.CURDIR}/device/cublas_matinv.cu
# Native PTX module loading requires code without initialized lookup tables.
MATINV_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
MATINV_DEPS=	${MATINV_DEVICE} ${.CURDIR}/cublas_matinv.h \
		${.CURDIR}/lu_inverse_math.h ${LU_SOLVE_MATH_DEPS} \
		${.CURDIR}/vector_value.h ${LU_FACTOR_MATH_DEPS}
cublas_matinv_device.o: ${MATINV_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${MATINV_CUDAFLAGS} \
	    -iquote${SDKINC} -c ${MATINV_DEVICE} -o ${.TARGET}
cublas_matinv_device.pico: ${MATINV_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${MATINV_CUDAFLAGS} -fPIC \
	    -iquote${SDKINC} -c ${MATINV_DEVICE} -o ${.TARGET}
.endif

# Batched QR factors one matrix per native device lane.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_qr_device.o
QR_DEVICE=	${.CURDIR}/device/cublas_qr.cu
# The native PTX module loader does not support initialized lookup tables.
QR_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
QR_DEPS=	${QR_DEVICE} ${.CURDIR}/cublas_qr.h ${.CURDIR}/qr_factor_math.h \
		${.CURDIR}/vector_reduce_math.h ${.CURDIR}/device/norm_root.h \
		${.CURDIR}/vector_value.h \
		${.CURDIR}/gemm_math.h ${SDKINC}/cublas_v2.h \
		${SDKINC}/cublas_solver_api.h
cublas_qr_device.o: ${QR_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${QR_CUDAFLAGS} \
	    -iquote${SDKINC} -c ${QR_DEVICE} -o ${.TARGET}
cublas_qr_device.pico: ${QR_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${QR_CUDAFLAGS} -fPIC \
	    -iquote${SDKINC} -c ${QR_DEVICE} -o ${.TARGET}
.endif

# Batched least squares reuses the QR and triangular-solve arithmetic.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_gels_device.o
GELS_DEVICE=	${.CURDIR}/device/cublas_gels.cu
# The native PTX loader does not accept initialized lookup tables.
GELS_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
GELS_DEPS=	${GELS_DEVICE} ${.CURDIR}/device/scalar_load.h ${.CURDIR}/device/norm_root.h ${.CURDIR}/gels_math.h ${.CURDIR}/cublas_qr.h \
		${.CURDIR}/qr_factor_math.h \
		${.CURDIR}/vector_reduce_math.h ${.CURDIR}/vector_value.h \
		${.CURDIR}/trsm_math.h \
		${.CURDIR}/complex_f64_math.h ${.CURDIR}/cublas_trsm.h \
		${.CURDIR}/gemm_math.h ${SDKINC}/cublas_v2.h \
		${SDKINC}/cublas_solver_api.h
cublas_gels_device.o: ${GELS_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${GELS_CUDAFLAGS} \
	    -c ${GELS_DEVICE} -o ${.TARGET}
cublas_gels_device.pico: ${GELS_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${GELS_CUDAFLAGS} -fPIC \
	    -c ${GELS_DEVICE} -o ${.TARGET}
.endif

# Diagonal scaling reuses the typed vector element arithmetic.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_dgmm_device.o
DGMM_DEVICE=	${.CURDIR}/device/cublas_dgmm.cu
# The native PTX loader does not accept initialized lookup tables.
DGMM_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
DGMM_DEPS=	${DGMM_DEVICE} ${.CURDIR}/cublas_dgmm.h \
		${.CURDIR}/vector_value.h ${.CURDIR}/gemm_math.h \
		${SDKINC}/cublas_v2.h ${SDKINC}/cuComplex.h
cublas_dgmm_device.o: ${DGMM_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${DGMM_CUDAFLAGS} \
	    -c ${DGMM_DEVICE} -o ${.TARGET}
cublas_dgmm_device.pico: ${DGMM_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${DGMM_CUDAFLAGS} -fPIC \
	    -c ${DGMM_DEVICE} -o ${.TARGET}
.endif

# Symmetric rank-k updates use the typed vector element arithmetic.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_rankk_device.o
RANKK_DEVICE=	${.CURDIR}/device/cublas_rankk.cu
RANKK_DEPS=	${RANKK_DEVICE} ${.CURDIR}/cublas_rankk.h \
		${.CURDIR}/vector_value.h ${.CURDIR}/gemm_math.h
RANKK_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
cublas_rankk_device.o: ${RANKK_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${RANKK_CUDAFLAGS} \
	    -c ${RANKK_DEVICE} -o ${.TARGET}
cublas_rankk_device.pico: ${RANKK_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${RANKK_CUDAFLAGS} -fPIC \
	    -c ${RANKK_DEVICE} -o ${.TARGET}

# General rank-one updates use the typed vector element arithmetic.
OBJS+=		cublas_ger_device.o
GER_DEVICE=	${.CURDIR}/device/cublas_ger.cu
# The native PTX loader does not accept initialized lookup tables.
GER_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
GER_DEPS=	${GER_DEVICE} ${.CURDIR}/cublas_ger.h \
		${.CURDIR}/vector_value.h ${.CURDIR}/gemm_math.h \
		${SDKINC}/cublas_v2.h ${SDKINC}/cuComplex.h
cublas_ger_device.o: ${GER_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${GER_CUDAFLAGS} \
	    -c ${GER_DEVICE} -o ${.TARGET}
cublas_ger_device.pico: ${GER_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${GER_CUDAFLAGS} -fPIC \
	    -c ${GER_DEVICE} -o ${.TARGET}
.endif

# Triangular multiplication reuses the typed vector element arithmetic.
.if !empty(CUDA_NATIVE_SDK)
OBJS+=		cublas_trmm_device.o
TRMM_DEVICE=	${.CURDIR}/device/cublas_trmm.cu
# The native PTX loader does not accept initialized lookup tables.
TRMM_CUDAFLAGS=	${CUDAFLAGS} -fno-jump-tables
TRMM_DEPS=	${TRMM_DEVICE} ${.CURDIR}/cublas_trmm.h \
		${.CURDIR}/matrix_add_math.h ${.CURDIR}/vector_value.h \
		${.CURDIR}/gemm_math.h ${SDKINC}/cublas_v2.h ${SDKINC}/cuComplex.h
cublas_trmm_device.o: ${TRMM_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${TRMM_CUDAFLAGS} \
	    -c ${TRMM_DEVICE} -o ${.TARGET}
cublas_trmm_device.pico: ${TRMM_DEPS} ${CB_LOWER_DEP}
	${CUDA_COMPILE} ${TRMM_CUDAFLAGS} -fPIC \
	    -c ${TRMM_DEVICE} -o ${.TARGET}
.endif

# The wrappers of the wide entry points and their argument structs are
# written from the signatures of the reference (api/cublas_api.def).
cublas_api_args.h: ${API}/cublas_api.def ${API}/genapi.awk
	awk -v mode=header -v select=blas -f ${API}/genapi.awk \
	    ${API}/cublas_api.def > ${.TARGET}

cublas_api_gen.c: ${API}/cublas_api.def ${API}/genapi.awk cublas_api_args.h
	awk -v mode=wrapper -v select=blas -f ${API}/genapi.awk \
	    ${API}/cublas_api.def > ${.TARGET}

cublas_grouped.o cublas_grouped.pico cublas_refuse.o cublas_refuse.pico \
    cublas_api_gen.o cublas_api_gen.pico: \
    cublas_api_args.h

cublas_gemv.o cublas_gemv.pico cublas_geam.o cublas_geam.pico: cublas_api_args.h

cublas_vector_reduce.o cublas_vector_reduce.pico \
cublas_vector_update.o cublas_vector_update.pico: cublas_api_args.h

cublas_trsm.o cublas_trsm.pico: cublas_api_args.h

cublas_lu_solve.o cublas_lu_solve.pico \
    cublas_getri.o cublas_getri.pico: cublas_api_args.h

cublas_gels.o cublas_gels.pico: cublas_api_args.h

cublas_trmm.o cublas_trmm.pico: cublas_api_args.h

cublas_dgmm.o cublas_dgmm.pico: cublas_api_args.h

cublas_rankk.o cublas_rankk.pico: cublas_api_args.h

cublas_ger.o cublas_ger.pico: cublas_api_args.h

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
