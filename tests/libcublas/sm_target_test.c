/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <stdbool.h>
#include <string.h>

#include <cublas_v2.h>
#ifdef SM_TARGET_DEVICE
#include <dlfcn.h>
#include <cuda_runtime_api.h>
#endif

enum {
	DEFAULT_TARGET = 0,
	CONCURRENT_TARGET = 2,
	INVALID_TARGET = -1,
};

static void
check_target(cublasHandle_t handle, int expected)
{
	int target = INVALID_TARGET;

	assert(cublasGetSmCountTarget(handle, &target) == CUBLAS_STATUS_SUCCESS);
	assert(target == expected);
}

static void
check_basic(cublasHandle_t handle)
{
	int target = INVALID_TARGET;

	assert(cublasGetSmCountTarget(NULL, &target) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(target == INVALID_TARGET);
	assert(cublasSetSmCountTarget(NULL, DEFAULT_TARGET) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(cublasGetSmCountTarget(handle, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	check_target(handle, DEFAULT_TARGET);
	assert(cublasSetSmCountTarget(handle, INVALID_TARGET) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	check_target(handle, DEFAULT_TARGET);
	assert(cublasSetSmCountTarget(handle, DEFAULT_TARGET) ==
	    CUBLAS_STATUS_SUCCESS);
}

#ifdef SM_TARGET_DEVICE
enum {
	ROWS = 23,
	COLUMNS = 19,
	INNER = 1,
	BATCHES = 2,
	CELLS = ROWS * COLUMNS,
};

enum gemm_form { SINGLE, STRIDED, POINTERS, FORM_COUNT };

struct fixture {
	float a[ROWS * BATCHES], b[COLUMNS * BATCHES], c[CELLS * BATCHES];
	const float *a_table[BATCHES], *b_table[BATCHES];
	float *c_table[BATCHES];
};

struct launch_observation {
	dim3 grid;
	unsigned count;
};

static struct launch_observation launch;

/* Observe the native library's launch shape, then let libcudart and the
 * selected provider validate and execute it normally. */
cudaError_t
cudaLaunchKernel(const void *function, dim3 grid, dim3 block, void **args,
    size_t shared_bytes, cudaStream_t stream)
{
	typedef cudaError_t (*launch_fn)(const void *, dim3, dim3, void **,
	    size_t, cudaStream_t);
	launch_fn forward = (launch_fn)dlsym(RTLD_NEXT, "cudaLaunchKernel");

	assert(forward != NULL);
	launch.grid = grid;
	launch.count++;
	return (forward(function, grid, block, args, shared_bytes, stream));
}

static void
initialize(struct fixture *host, struct fixture *device)
{
	for (size_t i = 0; i < BATCHES; i++) {
		for (size_t row = 0; row < ROWS; row++)
			host->a[i * ROWS + row] = (float)(1 + i + row);
		for (size_t column = 0; column < COLUMNS; column++)
			host->b[i * COLUMNS + column] = (float)(1 + i + column);
		host->a_table[i] = device->a + i * ROWS;
		host->b_table[i] = device->b + i * COLUMNS;
		host->c_table[i] = device->c + i * CELLS;
	}
	assert(cudaMemcpy(device, host, sizeof(*host), cudaMemcpyHostToDevice) ==
	    cudaSuccess);
}

static cublasStatus_t
submit(cublasHandle_t handle, enum gemm_form form, struct fixture *device)
{
	const float alpha = 1, beta = 0;

	switch (form) {
	case SINGLE:
		return (cublasSgemm(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS,
		    COLUMNS, INNER, &alpha, device->a, ROWS, device->b, INNER,
		    &beta, device->c, ROWS));
	case STRIDED:
		return (cublasSgemmStridedBatched(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    ROWS, COLUMNS, INNER, &alpha, device->a, ROWS, ROWS,
		    device->b, INNER, COLUMNS, &beta, device->c, ROWS, CELLS,
		    BATCHES));
	case POINTERS:
		return (cublasSgemmBatched(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS,
		    COLUMNS, INNER, &alpha, device->a_table, ROWS,
		    device->b_table, INNER, &beta, device->c_table, ROWS, BATCHES));
	case FORM_COUNT:
		break;
	}
	assert(false);
	return (CUBLAS_STATUS_INTERNAL_ERROR);
}

static void
verify_cells(const struct fixture *host, const float *actual,
    enum gemm_form form, bool fake)
{
	for (size_t batch = 0; batch < BATCHES; batch++) {
		const bool computed = !fake && (form != SINGLE || batch == 0);

		for (size_t column = 0; column < COLUMNS; column++) {
			for (size_t row = 0; row < ROWS; row++) {
				const float expected = computed ?
				    host->a[batch * ROWS + row] *
				    host->b[batch * COLUMNS + column] : 0;

				assert(actual[batch * CELLS + column * ROWS + row] ==
				    expected);
			}
		}
	}
}

static dim3
run_form(cublasHandle_t handle, enum gemm_form form, const struct fixture *host,
    struct fixture *device, bool fake)
{
	const unsigned before = launch.count;
	float actual[BATCHES * CELLS];

	assert(cudaMemset(device->c, 0, sizeof(actual)) == cudaSuccess);
	assert(submit(handle, form, device) == CUBLAS_STATUS_SUCCESS);
	assert(launch.count == before + 1);
	assert(cudaMemcpy(actual, device->c, sizeof(actual), cudaMemcpyDeviceToHost) ==
	    cudaSuccess);
	verify_cells(host, actual, form, fake);
	return (launch.grid);
}

static void
check_grid(cublasHandle_t handle, enum gemm_form form, const struct fixture *host,
    struct fixture *device, bool fake)
{
	const dim3 initial = run_form(handle, form, host, device, fake);

	assert(initial.x * initial.y * initial.z > CONCURRENT_TARGET);
	assert(cublasSetSmCountTarget(handle, CONCURRENT_TARGET) ==
	    CUBLAS_STATUS_SUCCESS);
	const dim3 limited = run_form(handle, form, host, device, fake);

	assert(limited.x * limited.y * limited.z == CONCURRENT_TARGET);
	assert(cublasSetSmCountTarget(handle, DEFAULT_TARGET) ==
	    CUBLAS_STATUS_SUCCESS);
	const dim3 reset = run_form(handle, form, host, device, fake);

	assert(reset.x == initial.x && reset.y == initial.y && reset.z == initial.z);
}

static void
check_limits(cublasHandle_t handle)
{
	int device, limit;
	cublasHandle_t other;

	assert(cudaGetDevice(&device) == cudaSuccess);
	assert(cudaDeviceGetAttribute(&limit, cudaDevAttrMultiProcessorCount,
	    device) == cudaSuccess);
	assert(cublasCreate(&other) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetSmCountTarget(handle, limit) == CUBLAS_STATUS_SUCCESS);
	check_target(handle, limit);
	assert(cublasSetSmCountTarget(handle, limit + 1) == CUBLAS_STATUS_INVALID_VALUE);
	check_target(handle, limit);
	assert(cublasSetSmCountTarget(handle, INVALID_TARGET) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	check_target(handle, limit);
	check_target(other, DEFAULT_TARGET);
	assert(cublasSetSmCountTarget(handle, DEFAULT_TARGET) == CUBLAS_STATUS_SUCCESS);
	check_target(handle, DEFAULT_TARGET);
	assert(cublasDestroy(other) == CUBLAS_STATUS_SUCCESS);
}

static void
run_device(cublasHandle_t handle, bool fake)
{
	struct fixture host = {0}, *device;
	void *memory;

	check_limits(handle);
	assert(cudaMalloc(&memory, sizeof(host)) == cudaSuccess);
	device = memory;
	initialize(&host, device);
	for (enum gemm_form form = SINGLE; form < FORM_COUNT; form++)
		check_grid(handle, form, &host, device, fake);
	assert(cudaFree(device) == cudaSuccess);
}
#endif

int
main(int argc, char **argv)
{
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	check_basic(handle);
#ifdef SM_TARGET_DEVICE
	assert(argc == 2);
	if (strcmp(argv[1], "unavailable") == 0) {
		assert(cublasSetSmCountTarget(handle, CONCURRENT_TARGET) ==
		    CUBLAS_STATUS_NOT_INITIALIZED);
		check_target(handle, DEFAULT_TARGET);
	} else {
		run_device(handle, strcmp(argv[1], "fake") == 0);
	}
#else
	(void)argc;
	(void)argv;
	assert(cublasSetSmCountTarget(handle, CONCURRENT_TARGET) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	check_target(handle, DEFAULT_TARGET);
#endif
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (0);
}
