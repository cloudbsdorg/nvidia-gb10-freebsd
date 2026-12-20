/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef CUBLAS_STATUS_TEXT_H
#define CUBLAS_STATUS_TEXT_H

#include <cublas_v2.h>

struct cb_status_text {
	cublasStatus_t status;
	const char *name;
	const char *description;
};

#define CB_STATUS_TEXT(status, description) { status, #status, description }

static inline const struct cb_status_text *
cb_status_lookup(cublasStatus_t status)
{
	static const struct cb_status_text texts[] = {
		CB_STATUS_TEXT(CUBLAS_STATUS_SUCCESS,
		    "The operation completed successfully."),
		CB_STATUS_TEXT(CUBLAS_STATUS_NOT_INITIALIZED,
		    "The cuBLAS library was not initialized."),
		CB_STATUS_TEXT(CUBLAS_STATUS_ALLOC_FAILED,
		    "Resource allocation failed."),
		CB_STATUS_TEXT(CUBLAS_STATUS_INVALID_VALUE,
		    "An argument has an unsupported value."),
		CB_STATUS_TEXT(CUBLAS_STATUS_ARCH_MISMATCH,
		    "The operation requires a feature absent from the device."),
		CB_STATUS_TEXT(CUBLAS_STATUS_MAPPING_ERROR,
		    "Access to GPU memory failed."),
		CB_STATUS_TEXT(CUBLAS_STATUS_EXECUTION_FAILED,
		    "The GPU program failed to execute."),
		CB_STATUS_TEXT(CUBLAS_STATUS_INTERNAL_ERROR,
		    "An internal cuBLAS operation failed."),
		CB_STATUS_TEXT(CUBLAS_STATUS_NOT_SUPPORTED,
		    "The requested functionality is not supported."),
		CB_STATUS_TEXT(CUBLAS_STATUS_LICENSE_ERROR,
		    "The required license could not be verified."),
	};
	static const struct cb_status_text unknown = {
		.name = "unknown cuBLAS status",
		.description = "unknown cuBLAS status",
	};

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		if (texts[i].status == status)
			return (&texts[i]);
	}
	return (&unknown);
}

#undef CB_STATUS_TEXT

#endif
