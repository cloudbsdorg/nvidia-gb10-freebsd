/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cublas_internal.h - what the files of libcublas share: the handle and the
 * backend a request is run on.
 */
#ifndef CUBLAS_INTERNAL_H_
#define CUBLAS_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

#include <cublas_v2.h>

/* The mark of a live handle: a destroyed handle loses it before it is
 * freed, so a second destroy and a call after destroy are answered with
 * NOT_INITIALIZED as long as the memory has not been reused. */
#define CB_HANDLE_MAGIC 0x43425348u

/* An SM target of zero selects the original unrestricted launch. */
#define CB_SM_TARGET_DEFAULT 0

/* The environment variable that names the backend, and its values. */
#define CB_BACKEND_ENV "CUBLAS_NATIVE_BACKEND"
#define CB_BACKEND_DEVICE "device"
#define CB_BACKEND_HOST "host"

struct cb_backend;

struct cublasContext {
	uint32_t magic;
	cudaStream_t stream;
	cublasMath_t math;
	int sm_count_target;
	cublasPointerMode_t pointer_mode;
	cublasAtomicsMode_t atomics_mode;
	void *workspace;
	size_t workspace_size;
	const struct cb_backend *backend;
};

/* Whether the handle is a live handle of this library. */
int cb_handle_valid(cublasHandle_t h);

/* The math modes the library accepts: the four of the reference, with the
 * reduced-precision-reduction flag allowed on top. */
int cb_math_valid(int mode);

#endif /* CUBLAS_INTERNAL_H_ */
