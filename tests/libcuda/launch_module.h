/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/* ---- the module API on the fake backend ---------------------------------- */

static void
check_preinit(void)
{
	CUmodule m = NULL;
	CUfunction f = NULL;
	CUdeviceptr p;
	size_t n;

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

static void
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

static CUmodule
load(const char *text)
{
	CUmodule m = NULL;

	CHECK_EQ(cuModuleLoadData(&m, text), CUDA_SUCCESS);
	return (m);
}

/* What the module tests share: a context, a module and its functions. */
static struct {
	CUcontext ctx, ctx2;
	CUmodule m;
	CUfunction f, fnoargs, fpacked;
	CUdeviceptr da, db, dc;
	uint64_t pa, pb, pc;
	uint32_t pn;
	void *kp[4];
} fx;

#define OK_LAUNCH(f, kp) LAUNCH(f, 1, 1, 1, 1, 1, 1, 0, NULL, kp, NULL)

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

static unsigned
vecadd_mismatches(const float *a, const float *b, const float *c)
{
	unsigned i, bad = 0;

	for (i = 0; i < 300; i++)
		if (c[i] != a[i] + b[i])
			bad++;
	return (bad);
}

/* Vector add through the whole path, in both forms of the parameters. */
static void
check_vecadd(void)
{
	float ha[300], hb[300], hc[300];
	unsigned char buf[28];
	void *extra[5];
	size_t sz = sizeof(buf);
	unsigned i, before = cuda_fake_launch_count();

	CHECK_EQ(cuMemAlloc(&fx.da, sizeof(ha)), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&fx.db, sizeof(hb)), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&fx.dc, sizeof(hc)), CUDA_SUCCESS);
	for (i = 0; i < 300; i++) {
		ha[i] = (float)i;
		hb[i] = (float)(2 * i + 1);
		hc[i] = -1.0f;
	}
	CHECK_EQ(cuMemcpyHtoD(fx.da, ha, sizeof(ha)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(fx.db, hb, sizeof(hb)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(fx.dc, hc, sizeof(hc)), CUDA_SUCCESS);
	fx.pa = fx.da; fx.pb = fx.db; fx.pc = fx.dc;
	seen.run_vecadd = 1;
	CHECK_EQ(LAUNCH(fx.f, 2, 1, 1, 256, 1, 1, 0, NULL, fx.kp, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	CHECK_EQ(seen.grid[0], 2);
	CHECK_EQ(seen.block[0], 256);
	CHECK_EQ(seen.param_bytes, 28);
	CHECK_EQ(cuMemcpyDtoH(hc, fx.dc, sizeof(hc)), CUDA_SUCCESS);
	CHECK_EQ(vecadd_mismatches(ha, hb, hc), 0);
	/* the same launch through the packed buffer ("extra") */
	memset(hc, 0, sizeof(hc));
	CHECK_EQ(cuMemcpyHtoD(fx.dc, hc, sizeof(hc)), CUDA_SUCCESS);
	memcpy(buf + 0, &fx.pa, 8);
	memcpy(buf + 8, &fx.pb, 8);
	memcpy(buf + 16, &fx.pc, 8);
	memcpy(buf + 24, &fx.pn, 4);
	extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
	extra[1] = buf;
	extra[2] = CU_LAUNCH_PARAM_BUFFER_SIZE;
	extra[3] = &sz;
	extra[4] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.f, 2, 1, 1, 256, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(hc, fx.dc, sizeof(hc)), CUDA_SUCCESS);
	CHECK_EQ(vecadd_mismatches(ha, hb, hc), 0);
	seen.run_vecadd = 0;
	CHECK_EQ(cuMemFree(fx.da), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(fx.db), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(fx.dc), CUDA_SUCCESS);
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

/* The no-argument and the packed kernels: what reaches the executor. */
static void
check_param_layouts(void)
{
	unsigned char pack[24], flag = 0xee;
	uint64_t ptr = 0x1122334455667788ULL;
	void *pk[3], *extra[1];

	CHECK_EQ(OK_LAUNCH(fx.fnoargs, NULL), CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 0);
	CHECK_EQ(OK_LAUNCH(fx.fnoargs, fx.kp), CUDA_SUCCESS);
	extra[0] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	memset(pack, 0xab, sizeof(pack));
	pk[0] = pack; pk[1] = &flag; pk[2] = &ptr;
	CHECK_EQ(LAUNCH(fx.fpacked, 1, 1, 1, 32, 1, 1, 128, NULL, pk, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 40);
	CHECK_EQ(seen.params[0], 0xab);
	CHECK_EQ(seen.params[23], 0xab);
	CHECK_EQ(seen.params[24], 0xee);
	CHECK_EQ(seen.params[25], 0);
	CHECK(memcmp(seen.params + 32, &ptr, 8) == 0);
	CHECK_EQ(seen.shared, 128);
	/* the executor's failure is the launch's failure */
	seen.result = CUDA_ERROR_LAUNCH_FAILED;
	CHECK_EQ(OK_LAUNCH(fx.fnoargs, NULL), CUDA_ERROR_LAUNCH_FAILED);
	seen.result = CUDA_SUCCESS;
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
