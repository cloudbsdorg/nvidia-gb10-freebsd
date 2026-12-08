/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test_module.c - the module API on the fake launch backend: the
 * executor that plays the part of the GPU, the module and its functions,
 * the globals it owns, and every way a module call can be refused.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "cuda_internal.h"
#include "t_shared.h"
#include "fake_vecadd.h"
#include "launch_test_internal.h"

/* The recording of the fake executor. */

struct launch_seen seen;

static CUresult
executor(const cuda_launch_request *r, void *user)
{
	(void)user;
	seen.calls++;
	memcpy(seen.grid, r->grid, sizeof(seen.grid));
	memcpy(seen.block, r->block, sizeof(seen.block));
	seen.shared = r->shared_bytes;
	seen.param_bytes = r->param_bytes;
	if (r->param_bytes <= sizeof(seen.params) && r->params != NULL)
		memcpy(seen.params, r->params, r->param_bytes);
	if (seen.run_vecadd && strcmp(r->entry->name, "vecadd") == 0) {
		CUresult result = fake_vecadd(r, 0);

		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (seen.result);
}

CUmodule
load(const char *text)
{
	CUmodule m = NULL;

	CHECK_EQ(cuModuleLoadData(&m, text), CUDA_SUCCESS);
	return (m);
}

/* What the module tests share: a context, a module and its functions. */

struct launch_fx fx;

static void
fx_setup(void)
{
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&fx.ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(fx.ctx), CUDA_SUCCESS);
	cuda_fake_set_executor(executor, NULL);
	fx.m = load(vecadd_ptx);
	CHECK(fx.m != NULL);
	CHECK_EQ(cuModuleGetFunction(&fx.f, fx.m, "vecadd"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&fx.fnoargs, fx.m, "noargs"),
	    CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&fx.fpacked, fx.m, "packed"),
	    CUDA_SUCCESS);
	fx.pn = 300;
	fx.kp[0] = &fx.pa;
	fx.kp[1] = &fx.pb;
	fx.kp[2] = &fx.pc;
	fx.kp[3] = &fx.pn;
}

void
check_names_and_errors(void)
{
	const char *s;
	static const CUresult codes[] = {
		CUDA_ERROR_INVALID_IMAGE, CUDA_ERROR_INVALID_PTX,
		CUDA_ERROR_JIT_COMPILER_NOT_FOUND,
		CUDA_ERROR_INVALID_HANDLE, CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES,
		CUDA_ERROR_LAUNCH_TIMEOUT, CUDA_ERROR_LAUNCH_FAILED
	};
	size_t i;

	CHECK_EQ(CUDA_ERROR_INVALID_IMAGE, 200);
	CHECK_EQ(CUDA_ERROR_INVALID_PTX, 218);
	CHECK_EQ(CUDA_ERROR_JIT_COMPILER_NOT_FOUND, 221);
	CHECK_EQ(CUDA_ERROR_INVALID_HANDLE, 400);
	CHECK_EQ(CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES, 701);
	CHECK_EQ(CUDA_ERROR_LAUNCH_TIMEOUT, 702);
	CHECK_EQ(CUDA_ERROR_LAUNCH_FAILED, 719);
	for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
		CHECK_EQ(cuGetErrorName(codes[i], &s), CUDA_SUCCESS);
		CHECK(s != NULL && strncmp(s, "CUDA_ERROR_", 11) == 0);
		CHECK_EQ(cuGetErrorString(codes[i], &s), CUDA_SUCCESS);
		CHECK(s != NULL && *s != '\0');
	}
}

static void
check_no_context(void)
{
	CUmodule m2 = NULL;
	size_t sz;

	CHECK_EQ(cuModuleLoadData(&m2, vecadd_ptx), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(OK_LAUNCH((CUfunction)(void *)&sz, NULL),
	    CUDA_ERROR_INVALID_CONTEXT);
}

static void
check_argument_refusals(void)
{
	CUmodule m2 = NULL;
	CUfunction f2 = NULL;
	CUdeviceptr g = 0;
	size_t gbytes = 0;

	CHECK_EQ(cuModuleLoadData(NULL, vecadd_ptx), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadData(&m2, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadDataEx(NULL, vecadd_ptx, 0, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetFunction(NULL, fx.m, "vecadd"),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetFunction(&f2, fx.m, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetGlobal(NULL, NULL, fx.m, "counter"),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, NULL),
	    CUDA_ERROR_INVALID_VALUE);
}

static void
check_image_refusals(void)
{
	static const struct {
		const char *image;
		CUresult want;
		const char *reason;
	} cases[] = {
		{ "this is not PTX", CUDA_ERROR_INVALID_PTX, "PTX line" },
		{ "", CUDA_ERROR_INVALID_PTX, "PTX line" },
		{ "\x7f" "ELF.....", CUDA_ERROR_NOT_SUPPORTED, "cubin" },
		{ "\x50\xed\x55\xba....", CUDA_ERROR_NOT_SUPPORTED,
		    "fat binary" },
		{ ".version 8.0\n.target sm_120\n.entry k(.param .u32 a) {\n",
		    CUDA_ERROR_INVALID_PTX, "not closed" },
		{ ".version 8.0\n.target sm_120\n.global .u32 g = 3;\n",
		    CUDA_ERROR_INVALID_PTX, "initializer" }
	};
	CUmodule m2 = NULL;
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		m2 = NULL;
		CHECK_EQ(cuModuleLoadData(&m2, cases[i].image), cases[i].want);
		CHECK(m2 == NULL);
		CHECK(strstr(cudaNativeFailureReason(), cases[i].reason) !=
		    NULL);
	}
}

static void
check_jit_options(void)
{
	char errlog[200];
	CUjit_option opts[2];
	void *vals[2];
	CUmodule m2 = NULL;

	CHECK_EQ(cuModuleLoadDataEx(&m2, vecadd_ptx, 1, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadDataEx(&m2, vecadd_ptx, 1, opts, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadDataEx(&m2, vecadd_ptx, 1000, opts, vals),
	    CUDA_ERROR_INVALID_VALUE);
	errlog[0] = '\0';
	opts[0] = CU_JIT_ERROR_LOG_BUFFER;
	vals[0] = errlog;
	opts[1] = CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES;
	vals[1] = (void *)(uintptr_t)sizeof(errlog);
	CHECK_EQ(cuModuleLoadDataEx(&m2, "garbage", 2, opts, vals),
	    CUDA_ERROR_INVALID_PTX);
	CHECK(strstr(errlog, "PTX line") != NULL);
	/* a log buffer of one byte holds the end only */
	vals[1] = (void *)(uintptr_t)1;
	errlog[0] = 'x';
	CHECK_EQ(cuModuleLoadDataEx(&m2, "garbage", 2, opts, vals),
	    CUDA_ERROR_INVALID_PTX);
	CHECK_EQ(errlog[0], 0);
	/* other options are accepted, and a good module loads */
	opts[0] = CU_JIT_OPTIMIZATION_LEVEL;
	vals[0] = (void *)(uintptr_t)4;
	opts[1] = CU_JIT_TARGET;
	vals[1] = (void *)(uintptr_t)120;
	CHECK_EQ(cuModuleLoadDataEx(&m2, vecadd_ptx, 2, opts, vals),
	    CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m2), CUDA_SUCCESS);
}

static void
check_name_and_handle_refusals(void)
{
	CUfunction f2 = NULL;
	CUdeviceptr g = 0;
	size_t gbytes = 0, sz;
	CUmodule bogus = (CUmodule)(void *)&sz;

	CHECK_EQ(cuModuleGetFunction(&f2, fx.m, "nothing"),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleGetFunction(&f2, fx.m, "vecadd "),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "nothing"),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "elsewhere"),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleGetFunction(&f2, NULL, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, NULL, "counter"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetFunction(&f2, bogus, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, bogus, "counter"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleUnload(NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleUnload(bogus), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(OK_LAUNCH(NULL, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(OK_LAUNCH((CUfunction)(void *)&sz, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
}

static void
check_globals(void)
{
	CUdeviceptr g = 0, g2 = 0;
	size_t gbytes = 0, b2 = 0;
	unsigned char w[16], r[16];

	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "counter"), CUDA_SUCCESS);
	CHECK(g != 0);
	CHECK_EQ(gbytes, 16);
	CHECK_EQ(cuModuleGetGlobal(&g2, NULL, fx.m, "flag"), CUDA_SUCCESS);
	CHECK(g2 != 0 && g2 != g);
	CHECK_EQ(cuModuleGetGlobal(NULL, &b2, fx.m, "flag"), CUDA_SUCCESS);
	CHECK_EQ(b2, 4);
	/* the global is device memory: it can be written and read */
	memset(w, 0x5a, sizeof(w));
	CHECK_EQ(cuMemcpyHtoD(g, w, 16), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(r, g, 16), CUDA_SUCCESS);
	CHECK(memcmp(w, r, 16) == 0);
}

/* A global starts as zeros even when fresh device memory holds garbage, and
 * the caller cannot free it: the module owns it. */
static void
check_global_ownership(void)
{
	CUdeviceptr g = 0;
	size_t gbytes = 0;
	unsigned char r[16], zeros[16];
	CUmodule m2 = NULL;

	cuda_fake_set_poison(1);
	CHECK_EQ(cuModuleLoadData(&m2, vecadd_ptx), CUDA_SUCCESS);
	cuda_fake_set_poison(0);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, m2, "counter"), CUDA_SUCCESS);
	memset(zeros, 0, sizeof(zeros));
	memset(r, 0xee, sizeof(r));
	CHECK_EQ(cuMemcpyDtoH(r, g, 16), CUDA_SUCCESS);
	CHECK(memcmp(r, zeros, 16) == 0);
	CHECK_EQ(cuMemFree(g), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "module frees it") != NULL);
	CHECK_EQ(cuModuleUnload(m2), CUDA_SUCCESS);
}

/* A provider with no launch backend refuses a module and a launch. */
void
check_no_backend(void)
{
	CUcontext ctx = NULL;
	CUmodule m = NULL;
	CUfunction f = NULL;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	cuda_module_test_no_launch(1);
	CHECK_EQ(cuModuleLoadData(&m, vecadd_ptx), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "cannot run kernels") != NULL);
	cuda_module_test_no_launch(0);
	m = load(vecadd_ptx);
	CHECK_EQ(cuModuleGetFunction(&f, m, "noargs"), CUDA_SUCCESS);
	cuda_module_test_no_launch(1);
	CHECK_EQ(LAUNCH(f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	cuda_module_test_no_launch(0);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* Unload, a second unload, and what the handles of a gone module do. */
static void
check_unload(void)
{
	CUfunction f2 = NULL;
	CUdeviceptr g = 0;
	size_t gbytes = 0;
	CUmodule m2;

	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "counter"), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&fx.ctx2, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(fx.ctx2), CUDA_SUCCESS);	/* another context */
	CHECK_EQ(OK_LAUNCH(fx.fnoargs, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(fx.ctx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(fx.m), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(fx.m), CUDA_ERROR_INVALID_HANDLE);	/* twice */
	CHECK_EQ(cuModuleGetFunction(&f2, fx.m, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetGlobal(&g, &gbytes, fx.m, "counter"),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(OK_LAUNCH(fx.f, fx.kp), CUDA_ERROR_INVALID_HANDLE);
	/* the global is freed with the module: its address is gone */
	CHECK(cuMemFree(g) != CUDA_SUCCESS);
	/* destroying the context unloads its modules */
	CHECK_EQ(cuCtxSetCurrent(fx.ctx2), CUDA_SUCCESS);
	m2 = load(vecadd_ptx);
	CHECK_EQ(cuModuleGetFunction(&f2, m2, "noargs"), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(fx.ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m2), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxSetCurrent(fx.ctx), CUDA_SUCCESS);
	CHECK_EQ(OK_LAUNCH(f2, NULL), CUDA_ERROR_INVALID_HANDLE);
}

void
check_module_api(void)
{
	CUmodule many[8];
	int j;

	LAUNCH_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	check_no_context();
	fx_setup();
	check_vecadd();
	check_globals();
	check_global_ownership();
	check_param_layouts();
	check_argument_refusals();
	check_image_refusals();
	check_jit_options();
	check_name_and_handle_refusals();
	check_param_refusals();
	check_config_refusals();
	check_unload();
	/* many modules, then the context goes with them */
	for (j = 0; j < 8; j++)
		many[j] = load(vecadd_ptx);
	CHECK_EQ(cuModuleUnload(many[3]), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(many[7]), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(fx.ctx), CUDA_SUCCESS);
	cuda_fake_set_executor(NULL, NULL);
}
