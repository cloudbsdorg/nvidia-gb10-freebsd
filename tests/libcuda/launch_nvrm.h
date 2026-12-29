/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/* ---- the scripted compute interface of libnvrm ------------------------------ */

static struct {
	int fail_open, fail_kernel, fail_launch, fail_wait;
	int fail_close, fail_destroy;
	uint64_t last_wait_ns;
	uint32_t last_kernel_size, last_launch_size;
	unsigned opens, closes, kernels, destroyed, launches, waits;
	nvrm_compute_launch_params last;
	unsigned char param_copy[64];
	char kernel_names[4][64];
	uint32_t last_param_bytes;
	uint32_t last_shared;
	char const_seen[8];		/* the constant data the kernel got */
	size_t const_bytes;
	const char *msg;
} script;

static int
s_open(nvrm_client *cl, const nvrm_device *dev, nvrm_compute **cp)
{
	(void)cl;
	(void)dev;
	script.opens++;
	if (script.fail_open != 0)
		return (script.fail_open);
	*cp = (nvrm_compute *)&script;
	return (NVRM_OK);
}

static int
s_close(nvrm_compute *c)
{
	(void)c;
	script.closes++;
	return (script.fail_close);
}

static int
s_kernel_create(nvrm_compute *c, const nvrm_compute_kernel_params *p,
    nvrm_compute_kernel **kp)
{
	(void)c;
	if (script.fail_kernel != 0 && p->code_bytes > 0 &&
	    strcmp(p->name, "noargs") == 0)
		return (script.fail_kernel);
	if (script.kernels < 4)
		snprintf(script.kernel_names[script.kernels], 64, "%s", p->name);
	script.kernels++;
	script.last_kernel_size = p->size;
	script.last_param_bytes = p->param_bytes;
	script.last_shared = p->shared_bytes;
	if (strcmp(p->name, "vecadd") == 0) {
		script.const_bytes = p->const_bytes;
		memset(script.const_seen, 0, sizeof(script.const_seen));
		if (p->const_data != NULL &&
		    p->const_bytes < sizeof(script.const_seen))
			memcpy(script.const_seen, p->const_data,
			    p->const_bytes);
	}
	*kp = (nvrm_compute_kernel *)(uintptr_t)(0x1000 + script.kernels);
	return (NVRM_OK);
}

static int
s_kernel_destroy(nvrm_compute_kernel *k)
{
	(void)k;
	script.destroyed++;
	return (script.fail_destroy);
}

static int
s_launch(nvrm_compute *c, nvrm_compute_kernel *k,
    const nvrm_compute_launch_params *p)
{
	(void)c;
	(void)k;
	script.launches++;
	script.last_launch_size = p->size;
	script.last = *p;
	if (p->param_bytes <= sizeof(script.param_copy))
		memcpy(script.param_copy, p->params, p->param_bytes);
	return (script.fail_launch);
}

static int
s_wait(nvrm_compute *c, uint64_t timeout_ns)
{
	(void)c;
	script.last_wait_ns = timeout_ns;
	script.waits++;
	return (script.fail_wait);
}

static const char *
s_errmsg(const nvrm_compute *c)
{
	(void)c;
	return (script.msg);
}

static const cuda_nvrm_compute_api scripted = {
	.open = s_open, .close = s_close, .kernel_create = s_kernel_create,
	.kernel_destroy = s_kernel_destroy, .launch = s_launch,
	.wait = s_wait, .errmsg = s_errmsg
};

/* The nvrm launch ops against the scripted interface: what each test needs. */
static struct {
	const cuda_launch_ops *ops;
	cuda_ptx_info info;
	cuda_code code;
	cuda_module_image image;
	void *ctx;
} nv;

static const char nv_answer[] = "NVPTXIMG 1\nentry vecadd 4 8 16 0\nABCD\n"
    "entry noargs 2 4 0 0\nXY\nentry packed 2 4 0 0\nZZ\nend\n";

static void
nv_setup(void)
{
	nv.ops = cuda_nvrm_test_launch_ops();
	CHECK(nv.ops != NULL && nv.ops->needs_code == 1);
	nv_image_make(&nv.info, &nv.code, &nv.image, vecadd_ptx, nv_answer);
	CHECK_EQ(cuda_nvrm_test_context(&nv.ctx), CUDA_SUCCESS);
}

static void
nv_fresh_context(void)
{
	free(nv.ctx);
	nv.ctx = NULL;
	CHECK_EQ(cuda_nvrm_test_context(&nv.ctx), CUDA_SUCCESS);
}

static void
nv_teardown(void)
{
	free(nv.ctx);	/* null after a destroy */
	cuda_ptx_free(&nv.info);
	cuda_code_free(&nv.code);
}

/* A load that must fail with a result; the module stays null. */
static void
nv_load_fails(CUresult want)
{
	void *mod = NULL;

	CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, &mod), want);
	CHECK(mod == NULL);
}

static void
check_nvrm_no_interface(void)
{
	/* No compute interface: the library has none and none is bound. */
	setenv("CUDA_NATIVE_NVRM_LIBRARY", "/nonexistent/libnvrm.so.1", 1);
	nv_load_fails(CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "/nonexistent/libnvrm.so.1") !=
	    NULL);
	CHECK_EQ(nv.ops->ready(), CUDA_ERROR_NOT_SUPPORTED);
	/* A libnvrm without the calls: libc has no nvrm_compute_open. */
	setenv("CUDA_NATIVE_NVRM_LIBRARY", "libc.so.7", 1);
	nv_load_fails(CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "nvrm_compute_*") != NULL);
	unsetenv("CUDA_NATIVE_NVRM_LIBRARY");
}

static void
check_nvrm_arguments(void)
{
	cuda_launch_request req;
	void *mod = NULL;

	CHECK_EQ(nv.ops->module_load(NULL, &nv.image, &mod),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(nv.ops->module_load(nv.ctx, NULL, &mod),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	nv.image.code = NULL;
	nv_load_fails(CUDA_ERROR_INVALID_VALUE);
	nv.image.code = &nv.code;
	CHECK_EQ(nv.ops->module_unload(NULL), CUDA_ERROR_INVALID_VALUE);
	memset(&req, 0, sizeof(req));
	CHECK_EQ(nv.ops->launch(nv.ctx, NULL, &req), CUDA_ERROR_INVALID_VALUE);
}

/* Each RM status the queue can answer with, and the result it becomes. */
static void
check_nvrm_open_failures(void)
{
	static const struct {
		int status;
		CUresult want;
	} cases[] = {
		{ NVRM_E_NOMEM, CUDA_ERROR_OUT_OF_MEMORY },
		{ NVRM_E_INVAL, CUDA_ERROR_INVALID_VALUE },
		{ NVRM_E_NOTSUP, CUDA_ERROR_NOT_SUPPORTED },
		{ NVRM_E_IO, CUDA_ERROR_LAUNCH_FAILED },
		{ NVRM_E_TIMEOUT, CUDA_ERROR_LAUNCH_TIMEOUT }
	};
	size_t i;

	script.msg = "scripted refusal";
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		script.fail_open = cases[i].status;
		nv_load_fails(cases[i].want);
		CHECK(strstr(cudaNativeFailureReason(),
		    "refused the compute call") != NULL);
	}
	script.fail_open = 0;
}

static void
check_nvrm_kernel_failures(void)
{
	char diag[128];

	/* a kernel cannot be created: the ones made before are destroyed */
	script.fail_kernel = NVRM_E_RANGE;
	script.kernels = script.destroyed = 0;
	nv_load_fails(CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(script.kernels, script.destroyed);
	CHECK_STR(cudaNativeFailureReason(), "scripted refusal");
	script.fail_kernel = 0;
	/* a kernel of the module has no code */
	free(nv.code.entries[1].code);
	nv.code.entries[1].code = NULL;
	snprintf(nv.code.entries[1].name, sizeof(nv.code.entries[1].name),
	    "zzz");
	script.kernels = script.destroyed = 0;
	nv_load_fails(CUDA_ERROR_INVALID_IMAGE);
	CHECK_EQ(script.kernels, script.destroyed);
	cuda_code_free(&nv.code);
	CHECK_EQ(cuda_code_parse((const unsigned char *)nv_answer,
	    sizeof(nv_answer) - 1, &nv.code, diag, sizeof(diag)), 0);
	nv.image.code = &nv.code;
}

static void
check_nvrm_launch_failures(void *mod, cuda_launch_request *req)
{
	static const struct {
		int launch, wait;
		CUresult want;
	} cases[] = {
		{ NVRM_E_IO, 0, CUDA_ERROR_LAUNCH_FAILED },
		{ NVRM_E_NOMEM, 0, CUDA_ERROR_OUT_OF_MEMORY },
		{ 0, NVRM_E_TIMEOUT, CUDA_ERROR_LAUNCH_TIMEOUT },
		{ 0, NVRM_E_LOST, CUDA_ERROR_LAUNCH_FAILED }
	};
	cuda_ptx_entry stranger;
	size_t i;

	/* a launch of an entry the module does not hold */
	memset(&stranger, 0, sizeof(stranger));
	req->entry = &stranger;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, req), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &(cuda_launch_request){ 0 }),
	    CUDA_ERROR_INVALID_VALUE);
	req->entry = &nv.info.entries[0];
	/* the launch fails, or the wait fails */
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		script.fail_launch = cases[i].launch;
		script.fail_wait = cases[i].wait;
		CHECK_EQ(nv.ops->launch(nv.ctx, mod, req), cases[i].want);
	}
	script.fail_launch = script.fail_wait = 0;
}

/*
 * The queue and the kernels are gone whatever libnvrm answers on the way out
 * (nvrm_compute_close and nvrm_compute_kernel_destroy report that the work
 * may not have run): the answer reaches the caller, and nothing leaks.
 */
static void
check_nvrm_teardown_errors(void)
{
	void *mod = NULL;
	static const struct {
		int rc;
		CUresult want;
	} cases[] = {
		{ NVRM_E_TIMEOUT, CUDA_ERROR_LAUNCH_TIMEOUT },
		{ NVRM_E_LOST, CUDA_ERROR_LAUNCH_FAILED }
	};
	unsigned i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		nv_fresh_context();
		script.kernels = script.destroyed = script.closes = 0;
		CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, &mod),
		    CUDA_SUCCESS);
		script.fail_destroy = cases[i].rc;
		CHECK_EQ(nv.ops->module_unload(mod), cases[i].want);
		/* all the kernels were destroyed, not only up to the first */
		CHECK_EQ(script.destroyed, script.kernels);
		script.fail_destroy = 0;
		script.fail_close = cases[i].rc;
		CHECK_EQ(cuda_nvrm_test_destroy(nv.ctx), cases[i].want);
		CHECK_EQ(script.closes, 1);
		script.fail_close = 0;
		nv.ctx = NULL;
	}
}

static void
check_nvrm_good_path(void)
{
	cuda_launch_request req;
	unsigned char params[28];
	void *mod = NULL, *mod2 = NULL;

	nv_fresh_context();	/* its queue is not open yet */
	script.kernels = script.destroyed = script.opens = 0;
	CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, &mod), CUDA_SUCCESS);
	CHECK(mod != NULL);
	CHECK_EQ(script.opens, 1);
	CHECK_EQ(script.kernels, 3);
	CHECK_STR(script.kernel_names[0], "vecadd");
	/* the second module uses the queue of the first */
	CHECK_EQ(nv.ops->module_load(nv.ctx, &nv.image, &mod2), CUDA_SUCCESS);
	CHECK_EQ(script.opens, 1);
	CHECK_EQ(nv.ops->module_unload(mod2), CUDA_SUCCESS);
	memset(&req, 0, sizeof(req));
	memset(params, 7, sizeof(params));
	req.entry = &nv.info.entries[0];
	req.grid[0] = 4; req.grid[1] = 2; req.grid[2] = 1;
	req.block[0] = 128; req.block[1] = 1; req.block[2] = 1;
	req.shared_bytes = 64;
	req.params = params;
	req.param_bytes = sizeof(params);
	script.launches = script.waits = 0;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_SUCCESS);
	CHECK_EQ(script.launches, 1);
	CHECK_EQ(script.waits, 1);
	/* libnvrm's structures carry their size; the wait has no deadline of
	 * ours (0 would be the library's default of two seconds) */
	CHECK_EQ(script.last_launch_size, sizeof(nvrm_compute_launch_params));
	CHECK_EQ(script.last_kernel_size, sizeof(nvrm_compute_kernel_params));
	CHECK(script.last_wait_ns == UINT64_MAX);
	CHECK_EQ(script.last.grid[0], 4);
	CHECK_EQ(script.last.grid[1], 2);
	CHECK_EQ(script.last.block[0], 128);
	CHECK_EQ(script.last.shared_bytes, 64);
	CHECK_EQ(script.last.param_bytes, sizeof(params));
	CHECK(memcmp(script.param_copy, params, sizeof(params)) == 0);
	check_nvrm_launch_failures(mod, &req);
	CHECK_EQ(nv.ops->module_unload(mod), CUDA_SUCCESS);
	/* destroying the context closes its queue */
	CHECK_EQ(nv.ops->ready(), CUDA_SUCCESS);
	script.closes = 0;
	CHECK_EQ(cuda_nvrm_test_destroy(nv.ctx), CUDA_SUCCESS);
	CHECK_EQ(script.closes, 1);
	nv.ctx = NULL;
	CHECK_EQ(cuda_nvrm_test_destroy(NULL), CUDA_ERROR_INVALID_VALUE);
	check_nvrm_teardown_errors();
}

/* The module data region and the constant data of a version 2 answer reach
 * libnvrm: the kernel gets the constant data, a launch gets the address of
 * the region, and a launch without one is refused. */
static void
check_nvrm_module_data(void)
{
	static const char answer[] = "NVPTXIMG 2\nmodule 16 8 1\n"
	    "var t 0 16 0\nentry vecadd 4 8 16 0 3\nABCD\nXYZ\n"
	    "entry noargs 2 4 0 0 0\nXY\n\n"
	    "entry packed 2 4 0 0 0\nZZ\n\nend\n";
	cuda_ptx_info info;
	cuda_code code;
	cuda_module_image image;
	cuda_launch_request req;
	unsigned char params[28];
	void *mod = NULL;

	nv_image_make(&info, &code, &image, vecadd_ptx, answer);
	nv_fresh_context();
	script.kernels = script.destroyed = 0;
	CHECK_EQ(nv.ops->module_load(nv.ctx, &image, &mod), CUDA_SUCCESS);
	CHECK_EQ(script.kernels, 3);
	/* the kernel with constant data was given it */
	CHECK_EQ(script.const_bytes, 3);
	CHECK_STR(script.const_seen, "XYZ");
	memset(&req, 0, sizeof(req));
	memset(params, 1, sizeof(params));
	req.entry = &info.entries[0];
	req.grid[0] = req.grid[1] = req.grid[2] = 1;
	req.block[0] = req.block[1] = req.block[2] = 1;
	req.params = params;
	req.param_bytes = sizeof(params);
	/* no address for the region: refused, nothing launched */
	script.launches = 0;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "data region") != NULL);
	CHECK_EQ(script.launches, 0);
	/* the other kernel of the module is refused the same way */
	req.entry = &info.entries[1];
	req.params = NULL;
	req.param_bytes = 0;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(script.launches, 0);
	req.module_data = 0x7000cafe000ULL;
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_SUCCESS);
	script.launches = 0;
	req.entry = &info.entries[0];
	req.params = params;
	req.param_bytes = sizeof(params);
	CHECK_EQ(nv.ops->launch(nv.ctx, mod, &req), CUDA_SUCCESS);
	CHECK_EQ(script.launches, 1);
	CHECK(script.last.module_data_va == 0x7000cafe000ULL);
	CHECK_EQ(nv.ops->module_unload(mod), CUDA_SUCCESS);
	cuda_ptx_free(&info);
	cuda_code_free(&code);
}

static void
check_nvrm_launch(void)
{
	nv_setup();
	check_nvrm_no_interface();
	cudaNvrmBindComputeApi(NULL);	/* a null table binds nothing */
	cudaNvrmBindComputeApi(&scripted);
	check_nvrm_arguments();
	check_nvrm_open_failures();
	check_nvrm_kernel_failures();
	check_nvrm_good_path();
	check_nvrm_module_data();
	nv_teardown();
}
