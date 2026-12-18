/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The cases of cublas-conf that are no GEMM and no cuBLASLt: the handle and
 * stream calls and the status strings.
 */
#include <stdint.h>
#include <string.h>

#include "conf.h"

typedef cublasStatus_t (*create_fn)(cublasHandle_t *);
typedef cublasStatus_t (*handle_fn)(cublasHandle_t);

/* The version number is major * 10000 + minor * 100 + patch; a library of
 * the same major version passes, whatever its minor and patch. */
#define CUBLAS_VERSION_MAJOR_UNIT 10000
#define CUBLAS_VERSION_FLOOR (CUBLAS_VER_MAJOR * CUBLAS_VERSION_MAJOR_UNIT)
#define STREAM_VALUE ((cudaStream_t)(uintptr_t)0x1000)
#define NO_SUCH_MATH 99
#define NO_SUCH_STATUS 9999
#define WORKSPACE_BYTES 4096

void
conf_run_handle(conf_ctx *ctx)
{
	cublasHandle_t h = NULL, h2 = NULL;
	cublasStatus_t st;
	int version = 0;
	char space[8];
	cublasMath_t maths[] = { CUBLAS_DEFAULT_MATH, CUBLAS_TENSOR_OP_MATH,
	    CUBLAS_PEDANTIC_MATH, CUBLAS_TF32_TENSOR_OP_MATH };
	unsigned i;

	conf_expect(ctx, E_CREATE, ((create_fn)ctx->fn[E_CREATE])(NULL),
	    CUBLAS_STATUS_INVALID_VALUE, "create with a null result");
	st = ((create_fn)ctx->fn[E_CREATE])(&h);
	conf_record(ctx, E_CREATE, st == CUBLAS_STATUS_SUCCESS && h != NULL,
	    "create: status %d handle %p", (int)st, (void *)h);
	st = ((create_fn)ctx->fn[E_CREATE])(&h2);
	conf_record(ctx, E_CREATE, st == CUBLAS_STATUS_SUCCESS && h2 != NULL &&
	    h2 != h, "a second create gives a second handle");

	conf_expect(ctx, E_DESTROY, ((handle_fn)ctx->fn[E_DESTROY])(NULL),
	    CUBLAS_STATUS_NOT_INITIALIZED, "destroy of a null handle");
	conf_expect(ctx, E_DESTROY, ((handle_fn)ctx->fn[E_DESTROY])(h2),
	    CUBLAS_STATUS_SUCCESS, "destroy");

	conf_expect(ctx, E_GETVERSION, ((cublasStatus_t (*)(cublasHandle_t,
	    int *))ctx->fn[E_GETVERSION])(h, &version), CUBLAS_STATUS_SUCCESS,
	    "version");
	conf_record(ctx, E_GETVERSION, version >= CUBLAS_VERSION_FLOOR &&
	    version / CUBLAS_VERSION_MAJOR_UNIT == CUBLAS_VER_MAJOR,
	    "version %d, want release %d of the major version", version,
	    CUBLAS_VER_MAJOR);
	conf_expect(ctx, E_GETVERSION, ((cublasStatus_t (*)(cublasHandle_t,
	    int *))ctx->fn[E_GETVERSION])(h, NULL), CUBLAS_STATUS_INVALID_VALUE,
	    "version into null");
	conf_expect(ctx, E_GETVERSION, ((cublasStatus_t (*)(cublasHandle_t,
	    int *))ctx->fn[E_GETVERSION])(NULL, &version),
	    CUBLAS_STATUS_NOT_INITIALIZED, "version of a null handle");

	conf_expect(ctx, E_SETSTREAM, ((cublasStatus_t (*)(cublasHandle_t,
	    cudaStream_t))ctx->fn[E_SETSTREAM])(NULL, NULL),
	    CUBLAS_STATUS_NOT_INITIALIZED, "stream of a null handle");
	conf_expect(ctx, E_SETSTREAM, ((cublasStatus_t (*)(cublasHandle_t,
	    cudaStream_t))ctx->fn[E_SETSTREAM])(h, STREAM_VALUE),
	    CUBLAS_STATUS_SUCCESS, "set a stream");
	conf_expect(ctx, E_SETSTREAM, ((cublasStatus_t (*)(cublasHandle_t,
	    cudaStream_t))ctx->fn[E_SETSTREAM])(h, NULL),
	    CUBLAS_STATUS_SUCCESS, "set the default stream");

	for (i = 0; i < sizeof(maths) / sizeof(maths[0]); i++)
		conf_expect(ctx, E_SETMATH, ((cublasStatus_t (*)(cublasHandle_t,
		    cublasMath_t))ctx->fn[E_SETMATH])(h, maths[i]),
		    CUBLAS_STATUS_SUCCESS, "set a math mode");
	conf_expect(ctx, E_SETMATH, ((cublasStatus_t (*)(cublasHandle_t,
	    cublasMath_t))ctx->fn[E_SETMATH])(h, (cublasMath_t)NO_SUCH_MATH),
	    CUBLAS_STATUS_INVALID_VALUE, "an unknown math mode");
	conf_expect(ctx, E_SETMATH, ((cublasStatus_t (*)(cublasHandle_t,
	    cublasMath_t))ctx->fn[E_SETMATH])(NULL, CUBLAS_DEFAULT_MATH),
	    CUBLAS_STATUS_NOT_INITIALIZED, "math mode of a null handle");

	conf_expect(ctx, E_SETWORKSPACE, ((cublasStatus_t (*)(cublasHandle_t,
	    void *, size_t))ctx->fn[E_SETWORKSPACE])(h, space, sizeof(space)),
	    CUBLAS_STATUS_SUCCESS, "set a workspace");
	conf_expect(ctx, E_SETWORKSPACE, ((cublasStatus_t (*)(cublasHandle_t,
	    void *, size_t))ctx->fn[E_SETWORKSPACE])(h, NULL, 0),
	    CUBLAS_STATUS_SUCCESS, "clear the workspace");
	conf_expect(ctx, E_SETWORKSPACE, ((cublasStatus_t (*)(cublasHandle_t,
	    void *, size_t))ctx->fn[E_SETWORKSPACE])(h, NULL, WORKSPACE_BYTES),
	    CUBLAS_STATUS_INVALID_VALUE, "a null workspace with a size");
	conf_expect(ctx, E_SETWORKSPACE, ((cublasStatus_t (*)(cublasHandle_t,
	    void *, size_t))ctx->fn[E_SETWORKSPACE])(NULL, space,
	    sizeof(space)), CUBLAS_STATUS_NOT_INITIALIZED,
	    "workspace of a null handle");
	conf_expect(ctx, E_DESTROY, ((handle_fn)ctx->fn[E_DESTROY])(h),
	    CUBLAS_STATUS_SUCCESS, "destroy the first handle");
}

typedef struct status_name {
	cublasStatus_t status;
	const char *text;
} status_name;
static const status_name status_names[] = {
	{ CUBLAS_STATUS_SUCCESS, "CUBLAS_STATUS_SUCCESS" },
	{ CUBLAS_STATUS_NOT_INITIALIZED, "CUBLAS_STATUS_NOT_INITIALIZED" },
	{ CUBLAS_STATUS_ALLOC_FAILED, "CUBLAS_STATUS_ALLOC_FAILED" },
	{ CUBLAS_STATUS_INVALID_VALUE, "CUBLAS_STATUS_INVALID_VALUE" },
	{ CUBLAS_STATUS_ARCH_MISMATCH, "CUBLAS_STATUS_ARCH_MISMATCH" },
	{ CUBLAS_STATUS_MAPPING_ERROR, "CUBLAS_STATUS_MAPPING_ERROR" },
	{ CUBLAS_STATUS_EXECUTION_FAILED, "CUBLAS_STATUS_EXECUTION_FAILED" },
	{ CUBLAS_STATUS_INTERNAL_ERROR, "CUBLAS_STATUS_INTERNAL_ERROR" },
	{ CUBLAS_STATUS_NOT_SUPPORTED, "CUBLAS_STATUS_NOT_SUPPORTED" },
	{ CUBLAS_STATUS_LICENSE_ERROR, "CUBLAS_STATUS_LICENSE_ERROR" }
};

const char *
conf_status_name(cublasStatus_t status)
{
	unsigned i;

	for (i = 0; i < sizeof(status_names) / sizeof(status_names[0]); i++)
		if (status_names[i].status == status)
			return (status_names[i].text);
	return ("unknown");
}

void
conf_run_status_string(conf_ctx *ctx)
{
	const char *(*fn)(cublasStatus_t) = ctx->fn[E_STATUSSTRING];
	const char *text;
	unsigned i;

	for (i = 0; i < sizeof(status_names) / sizeof(status_names[0]); i++) {
		text = fn(status_names[i].status);
		conf_record(ctx, E_STATUSSTRING, text != NULL &&
		    strcmp(text, status_names[i].text) == 0,
		    "status %d reads \"%s\", want \"%s\"",
		    (int)status_names[i].status, text != NULL ? text : "(null)",
		    status_names[i].text);
	}
	text = fn((cublasStatus_t)NO_SUCH_STATUS);
	conf_record(ctx, E_STATUSSTRING, text != NULL && text[0] != '\0',
	    "an unknown status reads as a non-empty string");
}
