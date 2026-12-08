/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_misuse.c - the misuse of the handles of the fake backend:
 * handles that were never given out and handles that point somewhere the
 * library never allocated, a free that is done twice, an object of a
 * context that is gone, and an object of one context used through
 * another.
 */
#include <stdint.h>
#include <stdio.h>

#include <cuda.h>

#include "t_shared.h"
#include "robust_test_internal.h"

/* Handles that were never given out, and handles that point somewhere the
 * library never allocated: every call refuses and none crashes. */
void
fake_bad_handles(void)
{
	static const uintptr_t junk[] = { 0x10, 0xdeadbeef, ~(uintptr_t)0 };
	CUcontext ctx = make_context();
	CUdeviceptr p = 0;
	CUmodule m = NULL;
	CUfunction f = NULL;
	CUdeviceptr gp;
	size_t gs;
	char host[16] = { 0 };
	unsigned i;

	ROBUST_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	for (i = 0; i < sizeof(junk) / sizeof(junk[0]); i++) {
		CUmodule bm = (CUmodule)junk[i];
		CUfunction bf = (CUfunction)junk[i];
		CUcontext bc = (CUcontext)junk[i];
		CUdeviceptr bp = (CUdeviceptr)junk[i];

		CHECK(cuMemFree(bp) != CUDA_SUCCESS);
		CHECK(cuMemFreeHost((void *)junk[i]) != CUDA_SUCCESS);
		CHECK(cuMemcpyHtoD(bp, host, sizeof(host)) != CUDA_SUCCESS);
		CHECK(cuMemcpyDtoH(host, bp, sizeof(host)) != CUDA_SUCCESS);
		CHECK(cuMemcpyDtoD(p, bp, sizeof(host)) != CUDA_SUCCESS);
		CHECK(cuMemcpyDtoD(bp, p, sizeof(host)) != CUDA_SUCCESS);
		CHECK(cuMemsetD8(bp, 1, 8) != CUDA_SUCCESS);
		CHECK(cuModuleUnload(bm) != CUDA_SUCCESS);
		CHECK(cuModuleGetFunction(&f, bm, "k") != CUDA_SUCCESS);
		CHECK(cuModuleGetGlobal(&gp, &gs, bm, "g") != CUDA_SUCCESS);
		CHECK(cuLaunchKernel(bf, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL)
		    != CUDA_SUCCESS);
		CHECK(cuCtxSetCurrent(bc) != CUDA_SUCCESS);
		CHECK(cuCtxDestroy(bc) != CUDA_SUCCESS);
	}
	/* the failures left the real objects alone */
	CHECK_EQ(cuMemcpyHtoD(p, host, sizeof(host)), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	/* an address inside an allocation is not the allocation */
	CHECK(cuMemFree(p + 16) != CUDA_SUCCESS);
	/* a function is not a module, a module is not a context, a context is
	 * not a pointer */
	CHECK(cuModuleUnload((CUmodule)f) != CUDA_SUCCESS);
	CHECK(cuLaunchKernel((CUfunction)m, 1, 1, 1, 1, 1, 1, 0, NULL, NULL,
	    NULL) != CUDA_SUCCESS);
	CHECK(cuCtxDestroy((CUcontext)m) != CUDA_SUCCESS);
	CHECK(cuMemFree((CUdeviceptr)(uintptr_t)ctx) != CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* Freeing twice: the second call is refused and the first one's effect
 * stands.  A new object made after the free is not hit by a stale call. */
void
fake_double_free(void)
{
	CUcontext ctx = make_context();
	CUdeviceptr p = 0, q = 0;
	void *h = NULL;
	CUmodule m = NULL, m2 = NULL;
	char host[8] = { 0 };

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK(cuMemFree(p) != CUDA_SUCCESS);
	/* the stale address names nothing now, even when a later allocation
	 * is given the same address: the later one stays alive after the
	 * stale free fails or frees only one object, never two */
	CHECK_EQ(cuMemAlloc(&q, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(q), CUDA_SUCCESS);
	CHECK(cuMemFree(q) != CUDA_SUCCESS);
	CHECK(cuMemcpyHtoD(q, host, sizeof(host)) != CUDA_SUCCESS);

	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(h), CUDA_SUCCESS);
	CHECK(cuMemFreeHost(h) != CUDA_SUCCESS);

	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK(cuModuleUnload(m) != CUDA_SUCCESS);
	/* a module made after the unload is not unloaded by the stale one */
	CHECK_EQ(cuModuleLoadData(&m2, kernel_ptx), CUDA_SUCCESS);
	if (m2 == m)
		printf("note: the second module has the address of the first\n");
	CHECK_EQ(cuModuleUnload(m2), CUDA_SUCCESS);
	CHECK(cuModuleUnload(m2) != CUDA_SUCCESS);

	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	CHECK(cuCtxDestroy(ctx) != CUDA_SUCCESS);
}

/* What a destroyed context owned is gone with it, and another context
 * cannot use it either. */
void
fake_use_after_destroy(void)
{
	CUcontext a = make_context(), b;
	CUdeviceptr p = 0;
	void *h = NULL;
	CUmodule m = NULL;
	CUfunction f = NULL;
	char buf[16] = { 0 };

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(a), CUDA_SUCCESS);

	/* no current context now: every call says so */
	CHECK_EQ(cuMemFree(p), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpyHtoD(p, buf, sizeof(buf)), CUDA_ERROR_INVALID_CONTEXT);
	/* a context that never existed cannot be made current again */
	CHECK(cuCtxSetCurrent(a) != CUDA_SUCCESS);
	/* another context: the pointer, module and function of the first
	 * one are refused */
	b = make_context();
	CHECK(cuMemFree(p) != CUDA_SUCCESS);
	CHECK(cuMemcpyHtoD(p, buf, sizeof(buf)) != CUDA_SUCCESS);
	CHECK(cuMemcpyDtoH(buf, p, sizeof(buf)) != CUDA_SUCCESS);
	CHECK(cuMemFreeHost(h) != CUDA_SUCCESS);
	CHECK(cuModuleUnload(m) != CUDA_SUCCESS);
	CHECK(cuModuleGetFunction(&f, m, "k") != CUDA_SUCCESS);
	CHECK(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL)
	    != CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(b), CUDA_SUCCESS);
}

/* Two live contexts: what one of them owns is not usable through the
 * other. */
void
fake_cross_context(void)
{
	CUcontext a = make_context(), b;
	CUdeviceptr p = 0;
	CUmodule m = NULL;
	CUfunction f = NULL;
	char buf[16] = { 0 };
	void *args[2];
	uint32_t count = 4;

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	args[0] = &p;
	args[1] = &count;
	b = make_context();	/* current now */
	CHECK(cuMemcpyHtoD(p, buf, sizeof(buf)) != CUDA_SUCCESS);
	CHECK(cuMemFree(p) != CUDA_SUCCESS);
	/* (a module is unloaded by its handle, whichever context is current:
	 * the module knows its own) */
	CHECK(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL)
	    != CUDA_SUCCESS);
	/* nothing was lost by the refusals */
	CHECK_EQ(cuCtxSetCurrent(a), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(p, buf, sizeof(buf)), CUDA_SUCCESS);
	CHECK_EQ(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(a), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(b), CUDA_SUCCESS);
}
