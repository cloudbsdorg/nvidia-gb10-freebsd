/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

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
		{ ".version 8.0\n.target sm_120\n.global .u32 g = bogus;\n",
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

/* The "extra" list, each way it can be wrong. */
static void
check_extra_refusals(void)
{
	unsigned char buf[28], padded[32];
	size_t sz = 28;
	void *extra[5], *endless[18];
	unsigned j;
	static const struct {
		size_t size;
		int null_buffer, key2_end, key2_unknown, size_null;
	} cases[] = {
		{ 27, 0, 0, 0, 0 },	/* too small */
		{ 28, 1, 0, 0, 0 },	/* a null buffer */
		{ 28, 0, 1, 0, 0 },	/* a pointer and no size */
		{ 28, 0, 0, 0, 1 },	/* a size that is not there */
		{ 28, 0, 0, 1, 0 }	/* an unknown key */
	};
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		sz = cases[i].size;
		extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
		extra[1] = cases[i].null_buffer ? NULL : buf;
		extra[2] = cases[i].key2_end ? CU_LAUNCH_PARAM_END :
		    cases[i].key2_unknown ? (void *)(uintptr_t)0x77 :
		    CU_LAUNCH_PARAM_BUFFER_SIZE;
		extra[3] = cases[i].size_null ? NULL : &sz;
		extra[4] = CU_LAUNCH_PARAM_END;
		CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
		    CUDA_ERROR_INVALID_VALUE);
	}
	extra[0] = CU_LAUNCH_PARAM_END;	/* nothing given at all */
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_ERROR_INVALID_VALUE);
	/* a buffer padded past the last parameter is a struct's size: fine */
	sz = 32;
	extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
	extra[1] = padded;
	extra[2] = CU_LAUNCH_PARAM_BUFFER_SIZE;
	extra[3] = &sz;
	extra[4] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 28);
	sz = 28;
	for (j = 0; j < 18; j += 2) {
		endless[j] = CU_LAUNCH_PARAM_BUFFER_SIZE;
		endless[j + 1] = &sz;
	}
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, endless),
	    CUDA_ERROR_INVALID_VALUE);	/* no end */
}

static void
check_param_refusals(void)
{
	void *kp[4];

	CHECK_EQ(OK_LAUNCH(fx.f, NULL), CUDA_ERROR_INVALID_VALUE);
	memcpy(kp, fx.kp, sizeof(kp));
	kp[2] = NULL;	/* a null element */
	CHECK_EQ(OK_LAUNCH(fx.f, kp), CUDA_ERROR_INVALID_VALUE);
	/* both forms */
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, fx.kp, kp),
	    CUDA_ERROR_INVALID_VALUE);
	check_extra_refusals();
}

/* Each launch configuration: the function it names and what comes back. */
static void
check_config_table(void)
{
	static const struct {
		unsigned gx, gy, gz, bx, by, bz, shared;
		int noargs;
		CUresult want;
	} t[] = {
		{ 0, 1, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 0, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 0, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 0, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 0, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1, 0, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 0x80000000U, 1, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 65536, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 65536, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1025, 1, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1025, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1, 65, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 64, 64, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 0xffffffffU, 0xffffffffU, 64, 0, 1,
		    CUDA_ERROR_INVALID_VALUE },	/* no overflow */
		{ 1, 1, 1, 257, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 256, 1, 1, 0, 0, CUDA_SUCCESS },	/* .maxntid */
		{ 1, 1, 1, 1024, 1, 1, 0, 1, CUDA_SUCCESS },	/* device's */
		{ 1, 1, 1, 1, 1, 1, 100 * 1024, 1,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES },
		{ 1, 1, 1, 1, 1, 1, 99 * 1024 - 1024 + 1, 0,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES },	/* static counts */
		{ 1, 1, 1, 1, 1, 1, 99 * 1024 - 1024, 0, CUDA_SUCCESS },
		{ 1, 1, 1, 1, 1, 1, 0xffffffffU, 1,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES }
	};
	size_t i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		CUresult r = LAUNCH(t[i].noargs ? fx.fnoargs : fx.f, t[i].gx,
		    t[i].gy, t[i].gz, t[i].bx, t[i].by, t[i].bz, t[i].shared,
		    NULL, t[i].noargs ? NULL : fx.kp, NULL);

		if (r != t[i].want)
			printf("FAIL config row %zu: %d, want %d\n", i, (int)r,
			    (int)t[i].want);
		CHECK_EQ(r, t[i].want);
	}
}

static void
check_config_refusals(void)
{
	unsigned before;
	size_t sz;

	check_config_table();
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 65, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "blockDimZ is 65") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 0, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "gridDimY is zero") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 64, 64, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "more threads than the "
	    "device") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 1, 0,
	    (CUstream)(void *)&sz, NULL, NULL), CUDA_ERROR_INVALID_HANDLE);
	/* a refused launch reaches no executor */
	before = cuda_fake_launch_count();
	CHECK_EQ(LAUNCH(fx.f, 0, 1, 1, 1, 1, 1, 0, NULL, fx.kp, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuda_fake_launch_count(), before);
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

static void
check_module_api(void)
{
	CUmodule many[8];
	int j;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	check_no_context();
	fx_setup();
	check_vecadd();
	check_globals();
	check_initializers();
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
