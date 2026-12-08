/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test_preinit.c - the module calls before the library is
 * initialized: the preinit mode of the program runs them in a process of
 * its own, because a library that was never initialized refuses every one
 * of them.
 */
#include <stddef.h>

#include "t_shared.h"
#include "launch_test_internal.h"

void
check_preinit(void)
{
	CUmodule m = NULL;
	CUfunction f = NULL;
	CUdeviceptr p;
	size_t n;

	LAUNCH_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuModuleLoadData(&m, vecadd_ptx), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuModuleLoadDataEx(&m, vecadd_ptx, 0, NULL, NULL),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuModuleUnload((CUmodule)(void *)&n), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuModuleGetFunction(&f, (CUmodule)(void *)&n, "k"),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuModuleGetGlobal(&p, &n, (CUmodule)(void *)&n, "g"),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(LAUNCH((CUfunction)(void *)&n, 1, 1, 1, 1, 1, 1, 0, NULL, NULL,
	    NULL), CUDA_ERROR_NOT_INITIALIZED);
}
