/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "cnfatbin.h"
#include "cncubin.h"
#include "t.h"

enum { BASE_SM = 80, FUTURE_SM = 999 };
static const uint8_t image[] = ".version 7.8\n.target sm_80\n.address_size 64\n"
    ".visible .entry kernel()\n{\n ret;\n}\n";
enum { EMBEDDED_CAPACITY = 4096, DEVICE_SM = 120, PTX_MAJOR = 7, PTX_MINOR = 8 };
static uint8_t embedded[EMBEDDED_CAPACITY];

static void
check_member(struct cnfatbin_input input, CUresult expected)
{
	uint8_t *blob = NULL;
	size_t size = 0;
	CUmodule module = NULL;

	CHECK_EQ(cnfatbin_write(&input, 1, &blob, &size), CNFATBIN_OK);
	if (blob == NULL)
		return;
	CHECK(size <= sizeof(embedded));
	if (size <= sizeof(embedded)) {
		memcpy(embedded, blob, size);
		CHECK_EQ(cuModuleLoadFatBinary(&module, embedded), expected);
		if (module != NULL)
			CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	}
	cnfatbin_buffer_free(blob, size);
}

static void
check_images(void)
{
	static const uint8_t binary[] = "invalid\0ptx";
	static const uint8_t disguised[] = CNCUBIN_MAGIC_LINE;
	struct cnfatbin_input input = {
		CNFATBIN_KIND_PTX, BASE_SM, 0, binary, sizeof(binary)
	};
	struct cncubin_info info = {
		.arch = "sm_120", .compiler = "nvptx-compile",
		.ptx_major = PTX_MAJOR, .ptx_minor = PTX_MINOR
	};
	uint8_t *cubin = NULL;
	size_t length = 0;

	check_member(input, CUDA_ERROR_INVALID_IMAGE);
	input.data = disguised;
	input.size = sizeof(disguised);
	check_member(input, CUDA_ERROR_INVALID_IMAGE);
	input.kind = CNFATBIN_KIND_CUBIN;
	input.sm = DEVICE_SM;
	check_member(input, CUDA_ERROR_INVALID_IMAGE);
	CHECK_EQ(cncubin_write(&info, NULL, 0, image, sizeof(image) - 1,
	    &cubin, &length), CNCUBIN_OK);
	if (cubin == NULL)
		return;
	input.data = cubin;
	input.size = length;
	check_member(input, CUDA_SUCCESS);
	input.suffix = 'a';
	check_member(input, CUDA_ERROR_INVALID_IMAGE);
	free(cubin);
}

static void
check_container(void)
{
	uint8_t *blob = NULL;
	size_t size = 0;
	CUmodule module = NULL;
	CUfunction function = NULL;
	struct cnfatbin_input members[] = {
		{ CNFATBIN_KIND_PTX, FUTURE_SM, 0, image, sizeof(image) - 1 },
		{ CNFATBIN_KIND_PTX, BASE_SM, 0, image, sizeof(image) - 1 }
	};

	check_member(members[0], CUDA_ERROR_NO_BINARY_FOR_GPU);
	CHECK_EQ(cnfatbin_write(members, sizeof(members) / sizeof(members[0]),
	    &blob, &size), CNFATBIN_OK);
	if (blob == NULL)
		return;
	CHECK(size <= sizeof(embedded));
	if (size <= sizeof(embedded)) {
		memcpy(embedded, blob, size);
		CHECK_EQ(cuModuleLoadFatBinary(&module, embedded), CUDA_SUCCESS);
		CHECK_EQ(cuModuleGetFunction(&function, module, "kernel"),
		    CUDA_SUCCESS);
		CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
		embedded[0] = 0;
		CHECK_EQ(cuModuleLoadFatBinary(&module, embedded),
		    CUDA_ERROR_INVALID_IMAGE);
	}
	cnfatbin_buffer_free(blob, size);
}

int
main(void)
{
	CUcontext context;
	CUmodule module = NULL;
	uint8_t unbounded[CNFATBIN_HEADER_SIZE] = { 0 };

	CHECK_EQ(cuModuleLoadFatBinary(&module, embedded),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadFatBinary(&module, embedded),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadFatBinary(NULL, embedded), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadFatBinary(&module, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadFatBinary(&module, unbounded),
	    CUDA_ERROR_INVALID_IMAGE);
	check_container();
	check_images();
	CHECK_EQ(cuCtxDestroy(context), CUDA_SUCCESS);
	return (t_done("native fat binary modules"));
}
