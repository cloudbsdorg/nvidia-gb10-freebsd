/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cublas_v2.h>
#ifdef FAST_PRECISION_DEVICE
#include <cuda_runtime_api.h>
#endif

enum gemm_form { SINGLE, STRIDED, POINTER_ARRAY };
/* The slots between matrix elements must be left untouched. */
enum { DIM = 1, LD = 1, PADDING_SLOT = 1, STRIDE = 2, BATCH_COUNT = 2,
    STORAGE = STRIDE + DIM };

struct tuple {
	const char *name;
	cudaDataType a, b, c;
};

struct operands {
	const float *a, *b;
	float *c;
	const void *const *a_array, *const *b_array;
	void *const *c_array;
};

static const char *const form_names[] = {
	[SINGLE] = "single",
	[STRIDED] = "strided",
	[POINTER_ARRAY] = "pointer array",
};

static const float left[STORAGE] = { 2.0f, -9.0f, 3.0f };
static const float right[STORAGE] = { 3.0f, -9.0f, -4.0f };
static const float alpha = 2.0f;
static const float beta = -1.0f;
static const float initial = 5.0f;

static cublasStatus_t
invoke(enum gemm_form form, cublasHandle_t handle, cublasComputeType_t mode,
    cudaDataType at, cudaDataType bt, cudaDataType ct, const struct operands *p)
{
	switch (form) {
	case SINGLE:
		return cublasGemmEx(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    DIM, DIM, DIM, &alpha, p->a, at, LD, p->b, bt, LD,
		    &beta, p->c, ct, LD, mode, CUBLAS_GEMM_DEFAULT);
	case STRIDED:
		return cublasGemmStridedBatchedEx(handle, CUBLAS_OP_N,
		    CUBLAS_OP_N, DIM, DIM, DIM, &alpha, p->a, at, LD, STRIDE,
		    p->b, bt, LD, STRIDE, &beta, p->c, ct, LD, STRIDE,
		    BATCH_COUNT, mode, CUBLAS_GEMM_DEFAULT);
	case POINTER_ARRAY:
		return cublasGemmBatchedEx(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    DIM, DIM, DIM, &alpha, p->a_array, at, LD, p->b_array,
		    bt, LD, &beta, p->c_array, ct, LD, BATCH_COUNT, mode,
		    CUBLAS_GEMM_DEFAULT);
	}
	abort();
}

#ifdef FAST_PRECISION_DEVICE
static void *
upload(const void *data, size_t bytes)
{
	void *device;

	assert(cudaMalloc(&device, bytes) == cudaSuccess);
	assert(cudaMemcpy(device, data, bytes, cudaMemcpyHostToDevice) ==
	    cudaSuccess);
	return (device);
}

/* The pointer-array GEMM reads the member addresses from device memory. */
static struct operands
device_operands(float out[STORAGE])
{
	struct operands p = {
	    .a = upload(left, sizeof(left)), .b = upload(right, sizeof(right)),
	    .c = upload(out, sizeof(left)),
	};
	const void *a[] = { p.a, p.a + STRIDE };
	const void *b[] = { p.b, p.b + STRIDE };
	void *c[] = { p.c, p.c + STRIDE };

	p.a_array = upload(a, sizeof(a));
	p.b_array = upload(b, sizeof(b));
	p.c_array = upload(c, sizeof(c));
	return (p);
}

static void
release_operands(const struct operands *p)
{
	assert(cudaFree((void *)p->c_array) == cudaSuccess);
	assert(cudaFree((void *)p->b_array) == cudaSuccess);
	assert(cudaFree((void *)p->a_array) == cudaSuccess);
	assert(cudaFree(p->c) == cudaSuccess);
	assert(cudaFree((void *)p->b) == cudaSuccess);
	assert(cudaFree((void *)p->a) == cudaSuccess);
}
#endif

static void
reset_output(const struct operands *p, float out[STORAGE])
{
	for (size_t i = 0; i < STORAGE; i++)
		out[i] = initial;
#ifdef FAST_PRECISION_DEVICE
	assert(cudaMemcpy(p->c, out, sizeof(left), cudaMemcpyHostToDevice) ==
	    cudaSuccess);
#else
	(void)p;
#endif
}

static void
read_output(const struct operands *p, float out[STORAGE], cudaStream_t stream)
{
#ifdef FAST_PRECISION_DEVICE
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	assert(cudaMemcpy(out, p->c, sizeof(left), cudaMemcpyDeviceToHost) ==
	    cudaSuccess);
#else
	(void)p;
	(void)out;
	(void)stream;
#endif
}

static bool
check_mode(enum gemm_form form, cublasHandle_t handle, cublasComputeType_t mode,
    const char *mode_name, bool fake, cudaStream_t stream)
{
	const struct tuple reject[] = {
	    { .name = "FP16/FP16/FP32", .a = CUDA_R_16F, .b = CUDA_R_16F,
	      .c = CUDA_R_32F },
	    { .name = "BF16/BF16/FP32", .a = CUDA_R_16BF, .b = CUDA_R_16BF,
	      .c = CUDA_R_32F },
	    { .name = "FP32/FP32/FP16", .a = CUDA_R_32F, .b = CUDA_R_32F,
	      .c = CUDA_R_16F },
	    { .name = "FP32/FP32/BF16", .a = CUDA_R_32F, .b = CUDA_R_32F,
	      .c = CUDA_R_16BF },
	};
	float out[STORAGE] = { initial, initial, initial };
#ifdef FAST_PRECISION_DEVICE
	const struct operands p = device_operands(out);
#else
	const void *a[] = { left, left + STRIDE }, *b[] = { right, right + STRIDE };
	void *c[] = { out, out + STRIDE };
	const struct operands p = {
	    .a = left, .b = right, .c = out,
	    .a_array = a, .b_array = b, .c_array = c,
	};
#endif
	bool passed = true;

	/* Exact inputs make the result independent of whether the library narrows. */
	assert(invoke(form, handle, mode, CUDA_R_32F, CUDA_R_32F, CUDA_R_32F,
	    &p) == CUBLAS_STATUS_SUCCESS);
	read_output(&p, out, stream);
	assert(out[0] == (fake ? initial : alpha * left[0] * right[0] + beta * initial));
	assert(out[PADDING_SLOT] == initial);
	assert(out[STRIDE] == (fake || form == SINGLE ? initial :
	    alpha * left[STRIDE] * right[STRIDE] + beta * initial));

	for (size_t i = 0; i < sizeof(reject) / sizeof(reject[0]); i++) {
		cublasStatus_t status;

		reset_output(&p, out);
		status = invoke(form, handle, mode, reject[i].a, reject[i].b,
		    reject[i].c, &p);
		read_output(&p, out, stream);
		if (status != CUBLAS_STATUS_NOT_SUPPORTED ||
		    out[0] != initial || out[PADDING_SLOT] != initial || out[STRIDE] != initial) {
			fprintf(stderr,
			    "%s %s rejected tuple %s incorrectly: returned %s\n",
			    form_names[form], mode_name, reject[i].name,
			    cublasGetStatusString(status));
			passed = false;
		}
	}
#ifdef FAST_PRECISION_DEVICE
	release_operands(&p);
#endif
	return (passed);
}

int
main(int argc, char **argv)
{
	const struct {
		cublasComputeType_t value;
		const char *name;
	} modes[] = {
	    { .value = CUBLAS_COMPUTE_32F_FAST_TF32, .name = "FAST_TF32" },
	    { .value = CUBLAS_COMPUTE_32F_FAST_16F, .name = "FAST_16F" },
	    { .value = CUBLAS_COMPUTE_32F_FAST_16BF, .name = "FAST_16BF" },
	};
	const enum gemm_form forms[] = { SINGLE, STRIDED, POINTER_ARRAY };
	cublasHandle_t handle;
	cudaStream_t stream = NULL;
	bool passed = true;
	bool fake = argc == 2 && strcmp(argv[1], "fake") == 0;

	assert(argc == 1 || fake);
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
#ifdef FAST_PRECISION_DEVICE
	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
#endif
	for (size_t m = 0; m < sizeof(modes) / sizeof(modes[0]); m++)
		for (size_t f = 0; f < sizeof(forms) / sizeof(forms[0]); f++)
			if (!check_mode(forms[f], handle, modes[m].value, modes[m].name,
			    fake, stream))
				passed = false;
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
#ifdef FAST_PRECISION_DEVICE
	assert(cudaStreamDestroy(stream) == cudaSuccess);
#endif
	return (passed ? EXIT_SUCCESS : EXIT_FAILURE);
}
