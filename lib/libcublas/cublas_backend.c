/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The choice of the backend.  The device backend runs the kernels of the
 * library on the GPU through the runtime.  The environment variable
 * CUBLAS_NATIVE_BACKEND names another one, for the machines and the tests
 * that have no device.
 */
#include <stdlib.h>
#include <string.h>

#include "cublas_backend.h"
#include "cublas_internal.h"

/* The device backend is not there yet: its kernels come in a later step, and
 * a request answers NOT_SUPPORTED until then, never a wrong result. */
static cublasStatus_t
device_gemm(const struct cb_job *job)
{
	(void)job;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

const struct cb_backend cb_backend_device = {
	CB_BACKEND_DEVICE, device_gemm
};

const struct cb_backend *
cb_backend_select(void)
{
	const char *name = getenv(CB_BACKEND_ENV);

	if (name == NULL || name[0] == '\0' ||
	    strcmp(name, CB_BACKEND_DEVICE) == 0)
		return (&cb_backend_device);
	return (NULL);
}
