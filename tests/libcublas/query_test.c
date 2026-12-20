/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Status names, runtime version and the Lt property query.
 */
#include <assert.h>
#include <stddef.h>
#include <string.h>
#include <cublasLt.h>
#include <cublas_v2.h>
#include <cuda_runtime_api.h>

#define UNKNOWN_STATUS_TEXT "unknown cuBLAS status"
#define UNKNOWN_STATUS_VALUE ((cublasStatus_t)9999)

static void
check_names(void)
{
	const struct {
		cublasStatus_t status;
		const char *name;
		const char *description;
	} names[] = {
		{ CUBLAS_STATUS_SUCCESS, "CUBLAS_STATUS_SUCCESS",
		    "The operation completed successfully." },
		{ CUBLAS_STATUS_NOT_INITIALIZED, "CUBLAS_STATUS_NOT_INITIALIZED",
		    "The cuBLAS library was not initialized." },
		{ CUBLAS_STATUS_ALLOC_FAILED, "CUBLAS_STATUS_ALLOC_FAILED",
		    "Resource allocation failed." },
		{ CUBLAS_STATUS_INVALID_VALUE, "CUBLAS_STATUS_INVALID_VALUE",
		    "An argument has an unsupported value." },
		{ CUBLAS_STATUS_ARCH_MISMATCH, "CUBLAS_STATUS_ARCH_MISMATCH",
		    "The operation requires a feature absent from the device." },
		{ CUBLAS_STATUS_MAPPING_ERROR, "CUBLAS_STATUS_MAPPING_ERROR",
		    "Access to GPU memory failed." },
		{ CUBLAS_STATUS_EXECUTION_FAILED, "CUBLAS_STATUS_EXECUTION_FAILED",
		    "The GPU program failed to execute." },
		{ CUBLAS_STATUS_INTERNAL_ERROR, "CUBLAS_STATUS_INTERNAL_ERROR",
		    "An internal cuBLAS operation failed." },
		{ CUBLAS_STATUS_NOT_SUPPORTED, "CUBLAS_STATUS_NOT_SUPPORTED",
		    "The requested functionality is not supported." },
		{ CUBLAS_STATUS_LICENSE_ERROR, "CUBLAS_STATUS_LICENSE_ERROR",
		    "The required license could not be verified." },
	};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		assert(strcmp(cublasGetStatusName(names[i].status),
		    names[i].name) == 0);
		assert(strcmp(cublasLtGetStatusName(names[i].status),
		    names[i].name) == 0);
		assert(strcmp(cublasGetStatusString(names[i].status),
		    names[i].name) == 0);
		assert(strcmp(cublasLtGetStatusString(names[i].status),
		    names[i].description) == 0);
	}
	assert(strcmp(cublasGetStatusName(UNKNOWN_STATUS_VALUE),
	    UNKNOWN_STATUS_TEXT) == 0);
	assert(strcmp(cublasLtGetStatusName(UNKNOWN_STATUS_VALUE),
	    UNKNOWN_STATUS_TEXT) == 0);
	assert(strcmp(cublasGetStatusString(UNKNOWN_STATUS_VALUE),
	    UNKNOWN_STATUS_TEXT) == 0);
	assert(strcmp(cublasLtGetStatusString(UNKNOWN_STATUS_VALUE),
	    UNKNOWN_STATUS_TEXT) == 0);
}

static void
check_runtime_version(void)
{
	assert(cublasGetCudartVersion() == (size_t)CUDART_VERSION);
	assert(cublasLtGetCudartVersion() == (size_t)CUDART_VERSION);
}

static void
check_properties(void)
{
	const struct {
		libraryPropertyType type;
		int version;
	} properties[] = {
		{ MAJOR_VERSION, CUBLAS_VER_MAJOR },
		{ MINOR_VERSION, CUBLAS_VER_MINOR },
		{ PATCH_LEVEL, CUBLAS_VER_PATCH },
	};
	const int unset_value = -1;
	const libraryPropertyType unknown_property = (libraryPropertyType)-1;
	int value = unset_value;
	int classic_value = unset_value;

	for (size_t i = 0; i < sizeof(properties) / sizeof(properties[0]); i++) {
		assert(cublasLtGetProperty(properties[i].type, &value) ==
		    CUBLAS_STATUS_SUCCESS);
		assert(value == properties[i].version);
		assert(cublasGetProperty(properties[i].type, &classic_value) ==
		    CUBLAS_STATUS_SUCCESS);
		assert(classic_value == value);
		assert(cublasGetProperty(properties[i].type, NULL) ==
		    CUBLAS_STATUS_INVALID_VALUE);
		assert(cublasLtGetProperty(properties[i].type, NULL) ==
		    CUBLAS_STATUS_INVALID_VALUE);
	}
	value = unset_value;
	assert(cublasLtGetProperty(unknown_property, &value) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(value == unset_value);
	classic_value = unset_value;
	assert(cublasGetProperty(unknown_property, &classic_value) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(classic_value == unset_value);
}

int
main(void)
{
	check_names();
	check_runtime_version();
	check_properties();
	return (0);
}
