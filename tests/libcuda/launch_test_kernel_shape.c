/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test_kernel_shape.c - the shape of a kernel: .reqntid is the exact
 * block, .maxntid is the most it allows, and the shared memory of the
 * module counts toward every kernel.
 */
#include <stddef.h>
#include <string.h>

#include "cuda_internal.h"
#include "t_shared.h"
#include "launch_test_internal.h"

/* .reqntid is the exact block; a module-scope .shared counts toward every
 * kernel. */
static const char shape_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n"
    ".shared .align 4 .b8 big[65536];\n"
    ".visible .entry reqk() .reqntid 64, 2, 1 { ret; }\n"
    ".visible .entry maxk() .maxntid 8 { ret; }\n";

void
check_kernel_shape(void)
{
	CUcontext ctx = NULL;
	CUmodule m;
	CUfunction req = NULL, max = NULL;
	cuda_ptx_info info;

	LAUNCH_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuda_ptx_scan(shape_ptx, sizeof(shape_ptx) - 1, &info), 0);
	CHECK_EQ(info.entries[0].static_shared, 65536);
	CHECK_EQ(info.entries[1].static_shared, 65536);
	CHECK(info.entries[0].have_req && !info.entries[1].have_req);
	CHECK_EQ(info.entries[0].req_block[0], 64);
	CHECK_EQ(info.entries[0].req_block[1], 2);
	CHECK_EQ(info.entries[0].req_block[2], 1);
	cuda_ptx_free(&info);
	m = load(shape_ptx);
	CHECK_EQ(cuModuleGetFunction(&req, m, "reqk"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&max, m, "maxk"), CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 64, 2, 1, 0, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);	/* fewer threads is not the shape */
	CHECK(strstr(cudaNativeFailureReason(), ".reqntid is 64, 2, 1") != NULL);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 16, 8, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);	/* the same count, another shape */
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 8, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 9, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "block has 9 threads") != NULL);
	CHECK(strstr(cudaNativeFailureReason(), "allows 8") != NULL);
	/* the module's 64 KiB plus the dynamic memory is over the device's */
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 1, 1, 1, 40000, NULL, NULL, NULL),
	    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES);
	CHECK(strstr(cudaNativeFailureReason(), "105536 bytes") != NULL);
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 1, 1, 1, 30000, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}
