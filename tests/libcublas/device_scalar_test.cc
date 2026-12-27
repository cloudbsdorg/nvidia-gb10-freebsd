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

extern "C" cudaError_t
cudaLaunchKernel(const void *, dim3, dim3, void **, size_t, cudaStream_t)
{
	return (cudaErrorNotSupported);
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

int
main()
{
	check_trmm();
	check_matrix_add();
	std::printf("device_scalar_test: %u failures\n", failures);
	return (failures != 0);
}
