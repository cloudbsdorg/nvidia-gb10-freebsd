/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <stddef.h>
#include <cublasLt.h>

static void
check_versions(void)
{
	const struct {
		libraryPropertyType type;
		int version;
	} properties[] = {
		{ .type = MAJOR_VERSION, .version = CUBLAS_VER_MAJOR },
		{ .type = MINOR_VERSION, .version = CUBLAS_VER_MINOR },
		{ .type = PATCH_LEVEL, .version = CUBLAS_VER_PATCH },
	};
	const int unset_version = -1;
	const libraryPropertyType unknown_property = (libraryPropertyType)-1;
	int value = unset_version;

	for (size_t i = 0; i < sizeof(properties) / sizeof(properties[0]); i++) {
		assert(cublasGetProperty(properties[i].type, &value) ==
		    CUBLAS_STATUS_SUCCESS);
		assert(value == properties[i].version);
		assert(cublasGetProperty(properties[i].type, NULL) ==
		    CUBLAS_STATUS_INVALID_VALUE);
	}
	value = unset_version;
	assert(cublasGetProperty(unknown_property, &value) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(value == unset_version);
	assert(cublasLtGetVersion() == CUBLAS_VERSION);
}

static void
check_stream(cublasHandle_t handle)
{
	int stream_token;
	const cudaStream_t assigned_stream = (cudaStream_t)&stream_token;
	cudaStream_t actual = assigned_stream;

	assert(cublasGetStream(NULL, &actual) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(actual == assigned_stream);
	assert(cublasGetStream(handle, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasGetStream(handle, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == NULL);
	assert(cublasSetStream(handle, assigned_stream) == CUBLAS_STATUS_SUCCESS);
	assert(cublasGetStream(handle, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == assigned_stream);
	assert(cublasSetStream(handle, NULL) == CUBLAS_STATUS_SUCCESS);
	assert(cublasGetStream(handle, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == NULL);
}

static void
check_math(cublasHandle_t handle)
{
	const cublasMath_t assigned_mode = CUBLAS_TF32_TENSOR_OP_MATH |
	    CUBLAS_MATH_DISALLOW_REDUCED_PRECISION_REDUCTION;
	cublasMath_t actual = assigned_mode;

	assert(cublasGetMathMode(NULL, &actual) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(actual == assigned_mode);
	assert(cublasGetMathMode(handle, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasGetMathMode(handle, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == CUBLAS_DEFAULT_MATH);
	assert(cublasSetMathMode(handle, assigned_mode) == CUBLAS_STATUS_SUCCESS);
	assert(cublasGetMathMode(handle, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == assigned_mode);
}

int
main(void)
{
	cublasHandle_t handle;

	check_versions();
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	check_stream(handle);
	check_math(handle);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (0);
}
