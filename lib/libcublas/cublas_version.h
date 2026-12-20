/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef CUBLAS_NATIVE_VERSION_H
#define CUBLAS_NATIVE_VERSION_H

#include <cublas_v2.h>

/* The native cuBLAS and cuBLASLt SDK libraries share one release version. */
static inline cublasStatus_t
cb_version_property(libraryPropertyType type, int *value)
{
	if (value == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	switch (type) {
	case MAJOR_VERSION:
		*value = CUBLAS_VER_MAJOR;
		break;
	case MINOR_VERSION:
		*value = CUBLAS_VER_MINOR;
		break;
	case PATCH_LEVEL:
		*value = CUBLAS_VER_PATCH;
		break;
	default:
		return (CUBLAS_STATUS_INVALID_VALUE);
	}
	return (CUBLAS_STATUS_SUCCESS);
}

#endif
