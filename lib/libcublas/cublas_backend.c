/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The choice of the backend.  The device backend runs the kernels of the
 * library on the GPU through the runtime.  The environment variable
 * CUBLAS_NATIVE_BACKEND names another one: host runs the same arithmetic on
 * host memory, for the machines and the tests that have no device.  A value
 * the library does not know is refused, with a line on standard error.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cublas_backend.h"
#include "cublas_internal.h"

#ifdef CB_HAVE_DEVICE
/* The kernels and their launch, in device/cublas_device.cu. */
cublasStatus_t cb_device_gemm(const struct cb_job *job, int sm_count_target);
cublasStatus_t cb_device_gemv(const struct cb_gemv_job *job);

static cublasStatus_t
device_gemm(const struct cb_job *job)
{
	return (cb_device_gemm(job, job->g->h->sm_count_target));
}
#else
/* A library built without the SDK has no kernels: a request answers
 * NOT_SUPPORTED, never a wrong result. */
static cublasStatus_t
device_gemm(const struct cb_job *job)
{
	static int told;

	(void)job;
	if (!told) {
		told = 1;
		fprintf(stderr, "libcublas: built without device kernels; "
		    "rebuild with CUDA_NATIVE_SDK=<dir> or set %s=%s\n",
		    CB_BACKEND_ENV, CB_BACKEND_HOST);
	}
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

static cublasStatus_t
cb_device_gemv(const struct cb_gemv_job *job)
{
	(void)job;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}
#endif

const struct cb_backend cb_backend_device = {
	.name = CB_BACKEND_DEVICE,
	.gemm = device_gemm,
	.gemv = cb_device_gemv
};

const struct cb_backend *
cb_backend_select(void)
{
	const char *name = getenv(CB_BACKEND_ENV);

	if (name == NULL || name[0] == '\0' ||
	    strcmp(name, CB_BACKEND_DEVICE) == 0)
		return (&cb_backend_device);
	if (strcmp(name, CB_BACKEND_HOST) == 0)
		return (&cb_backend_host);
	fprintf(stderr, "libcublas: %s=\"%s\" is not a backend; use \"%s\" or "
	    "\"%s\"\n", CB_BACKEND_ENV, name, CB_BACKEND_DEVICE,
	    CB_BACKEND_HOST);
	return (NULL);
}
