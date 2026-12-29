// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cstdio>
#include <cuda_runtime.h>
#include <host_defines.h>

// Run the real kernel bodies for one lane with ordinary memory standing in
// for device memory. The launch wrappers are linked but never called.
static const dim3 blockIdx(0), threadIdx(0), blockDim(1), gridDim(1);

#include "../../lib/libcublas/device/cublas_geam.cu"
#include "../../lib/libcublas/device/cublaslt_transform.cu"
#include "../../lib/libcublas/device/cublas_trmm.cu"
#include "../../lib/libcublas/device/cublas_lu_factor.cu"
#include "../../lib/libcublas/device/cublas_lu_solve.cu"
#include "../../lib/libcublas/device/cublas_gels.cu"
#include "../../lib/libcublas/device/cublas_qr.cu"

static const void *launched;

extern "C" cudaError_t
cudaLaunchKernel(const void *kernel, dim3, dim3, void **, size_t, cudaStream_t)
{
	launched = kernel;
	return (cudaSuccess);
}

static unsigned failures;
static constexpr double host_factor = 2.0, device_factor = 3.0;
static constexpr double input = 4.0;

static void
expect(const char *kernel, double actual, double expected)
{
	if (actual != expected) {
		std::printf("FAIL: %s got %g, expected %g\n", kernel, actual,
		    expected);
		++failures;
	}
}

static void
check_trmm()
{
	const double diagonal = 1.0;
	double rhs = input, result = 0.0;
	cb_trmm_job job = {};
	job.a = &diagonal;
	job.b = &rhs;
	job.c = &result;
	job.m = job.n = job.lda = job.ldb = job.ldc = 1;
	job.type = CUDA_R_64F;
	job.side = CUBLAS_SIDE_LEFT;
	job.uplo = CUBLAS_FILL_MODE_UPPER;
	job.trans = CUBLAS_OP_N;
	job.diag = CUBLAS_DIAG_NON_UNIT;

	const cb_matrix_add_scalar factor = {&device_factor, {host_factor, 0.0}};
	trmm_separate_kernel(job, factor);
	expect("TRMM separate", result, device_factor * input);
	job.c = &rhs;
	trmm_in_place_kernel(job, factor);
	expect("TRMM in place", rhs, device_factor * input);
}

static void
check_matrix_add()
{
	double result = 0.0;
	/* two matrices that differ: with equal ones, swapped factors would give the same sum */
	const double other = 2.5 * input;
	const cb_matrix_add_view view = {&input, 1, 1, 1, 0, 1, CUDA_R_64F, 0};
	cb_matrix_add_job job = {};
	job.a = job.b = job.c = view;
	job.b.data = &other;
	job.output = &result;
	job.scale_type = CUDA_R_64F;

	geam_kernel(job, &device_factor, host_factor, 0.0, nullptr, host_factor, 0.0);
	expect("GEAM device alpha", result, device_factor * input + host_factor * other);
	result = 0.0;
	transform_kernel(job, nullptr, host_factor, 0.0, &device_factor, host_factor, 0.0);
	expect("Lt transform device beta", result, host_factor * input + device_factor * other);
}

static void
expect_kernel(const char *what, const void *want)
{
	if (launched != want) {
		std::printf("FAIL: %s launched another kernel\n", what);
		++failures;
	}
}

/* Every element type launches its own kernel, and an unknown type none. */
static void
check_selectors()
{
	cb_lu_solve solve = {};
	cb_lu_job factor = {};

	solve.batch = solve.nrhs = factor.batch = 1;
	solve.type = CB_TRSM_F32;
	cb_device_lu_solve(&solve);
	expect_kernel("LU solve f32", (const void *)lu_solve_kernel<CB_TRSM_F32>);
	solve.type = CB_TRSM_F64;
	cb_device_lu_solve(&solve);
	expect_kernel("LU solve f64", (const void *)lu_solve_kernel<CB_TRSM_F64>);
	solve.type = CB_TRSM_C32;
	cb_device_lu_solve(&solve);
	expect_kernel("LU solve c32", (const void *)lu_solve_kernel<CB_TRSM_C32>);
	solve.type = CB_TRSM_C64;
	cb_device_lu_solve(&solve);
	expect_kernel("LU solve c64", (const void *)lu_solve_kernel<CB_TRSM_C64>);
	launched = nullptr;
	solve.type = (cb_trsm_type)99;
	if (cb_device_lu_solve(&solve) != CUBLAS_STATUS_NOT_SUPPORTED ||
	    launched != nullptr) {
		std::printf("FAIL: LU solve of an unknown type\n");
		++failures;
	}
	for (int type = CB_LU_FLOAT; type <= CB_LU_COMPLEX_DOUBLE; type++) {
		factor.type = (cb_lu_type)type;
		cb_lu_factor_device(&factor, nullptr);
		expect_kernel("LU factor", type == CB_LU_FLOAT ?
		    (const void *)factor_kernel<CB_LU_FLOAT> :
		    type == CB_LU_DOUBLE ?
		    (const void *)factor_kernel<CB_LU_DOUBLE> :
		    type == CB_LU_COMPLEX ?
		    (const void *)factor_kernel<CB_LU_COMPLEX> :
		    (const void *)factor_kernel<CB_LU_COMPLEX_DOUBLE>);
	}
	launched = nullptr;
	factor.type = (cb_lu_type)99;
	if (cb_lu_factor_device(&factor, nullptr) != CUBLAS_STATUS_NOT_SUPPORTED ||
	    launched != nullptr) {
		std::printf("FAIL: LU factor of an unknown type\n");
		++failures;
	}
}

/* An unknown type launches nothing and is refused. */
static void
check_refusals()
{
	cb_gels_job gels = {};
	cb_qr_job qr = {};

	gels.batch = qr.batch = 1;
	gels.type = qr.type = (cudaDataType_t)99;
	launched = nullptr;
	if (cb_device_gels(&gels, nullptr) != CUBLAS_STATUS_NOT_SUPPORTED ||
	    launched != nullptr) {
		std::printf("FAIL: GELS of an unknown type\n");
		++failures;
	}
	if (cb_qr_device(&qr, nullptr) != CUBLAS_STATUS_NOT_SUPPORTED ||
	    launched != nullptr) {
		std::printf("FAIL: QR of an unknown type\n");
		++failures;
	}
}

int
main()
{
	check_trmm();
	check_matrix_add();
	check_selectors();
	check_refusals();
	std::printf("device_scalar_test: %u failures\n", failures);
	return (failures != 0);
}
