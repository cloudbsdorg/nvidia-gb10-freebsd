/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <cuda_runtime_api.h>

#include "lt_matmul_fixture.h"

enum {
	TILE_WIDTH = 16,
	CELLS = TILE_WIDTH * TILE_WIDTH,
	E4M3_ONE = 0x38,
	E4M3_TWO = 0x40,
	BFLOAT_128 = 0x4300
};

static void *
upload(const void *data, size_t size, cudaStream_t stream)
{
	void *device;

	CHECK(cudaMalloc(&device, size) == cudaSuccess);
	CHECK(cudaMemcpyAsync(device, data, size, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return (device);
}

static void
run_case(const struct lt_fixture *f, cudaDataType_t type, void *result,
    size_t bytes, cudaStream_t stream)
{
	const float alpha = 1.0f, beta = 0.0f;
	cublasLtMatmulHeuristicResult_t heuristic, checked;
	cublasLtMatmulAlgo_t initialized;
	void *device = upload(result, bytes, stream);
	struct lt_call call = {
	    .alpha = &alpha, .beta = &beta, .c = device, .stream = stream
	};
	int found, id;

	CHECK(cublasLtMatrixLayoutCreate(&call.cd, type, TILE_WIDTH, TILE_WIDTH,
	    TILE_WIDTH) == CUBLAS_STATUS_SUCCESS);
	call.dd = call.cd;
	CHECK(lt_fixture_heuristic(f, &call, 1, &heuristic, &found) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(found == 1);
	CHECK(cublasLtMatmulAlgoGetIds(f->handle, CUBLAS_COMPUTE_32F,
	    CUDA_R_32F, CUDA_R_8F_E4M3, CUDA_R_8F_E4M3, type, type, 1,
	    &id, &found) == CUBLAS_STATUS_SUCCESS);
	CHECK(found == 1);
	CHECK(cublasLtMatmulAlgoInit(f->handle, CUBLAS_COMPUTE_32F, CUDA_R_32F,
	    CUDA_R_8F_E4M3, CUDA_R_8F_E4M3, type, type, id, &initialized) ==
	    CUBLAS_STATUS_SUCCESS);
	checked = (cublasLtMatmulHeuristicResult_t){ .algo = initialized };
	CHECK(cublasLtMatmulAlgoCheck(f->handle, f->desc, f->ad, f->bd,
	    call.cd, call.dd, &checked.algo, &checked) == CUBLAS_STATUS_SUCCESS);
	CHECK(checked.state == CUBLAS_STATUS_SUCCESS && checked.workspaceSize == 0);
	CHECK(checked.wavesCount > 0.0f);
	CHECK(memcmp(&checked.algo, &heuristic.algo, sizeof(checked.algo)) == 0);
	call.algo = &checked.algo;
	CHECK(lt_fixture_matmul(f, &call) == CUBLAS_STATUS_INVALID_VALUE);
	call.d = device;
	CHECK(lt_fixture_matmul(f, &call) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaMemcpyAsync(result, device, bytes, cudaMemcpyDeviceToHost,
	    stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
	CHECK(cublasLtMatrixLayoutDestroy(call.cd) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaFree(device) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	const float scale = 2.0f, expected = 128.0f;
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	uint8_t a[CELLS], b[CELLS];
	float result_float[CELLS] = { 0 };
	uint16_t result_bfloat[CELLS] = { 0 };
	cudaStream_t stream;
	void *device_a, *device_b, *device_scale;

	CHECK(cudaStreamCreate(&stream) == cudaSuccess);
	memset(a, E4M3_ONE, sizeof(a));
	memset(b, E4M3_TWO, sizeof(b));
	device_a = upload(a, sizeof(a), stream);
	device_b = upload(b, sizeof(b), stream);
	device_scale = upload(&scale, sizeof(scale), stream);

	struct lt_fixture f = { .a = device_a, .b = device_b };

	fp8_fixture_init(&f, TILE_WIDTH, device_scale, device_scale, NULL);
	run_case(&f, CUDA_R_32F, result_float, sizeof(result_float), stream);
	run_case(&f, CUDA_R_16BF, result_bfloat, sizeof(result_bfloat), stream);
	for (size_t i = 0; i < CELLS; i++) {
		CHECK(result_float[i] == (fake ? 0.0f : expected));
		CHECK(result_bfloat[i] == (fake ? 0 : BFLOAT_128));
	}

	lt_fixture_destroy(&f);
	CHECK(cudaFree(device_scale) == cudaSuccess);
	CHECK(cudaFree(device_b) == cudaSuccess);
	CHECK(cudaFree(device_a) == cudaSuccess);
	CHECK(cudaStreamDestroy(stream) == cudaSuccess);
	return (EXIT_SUCCESS);
}
