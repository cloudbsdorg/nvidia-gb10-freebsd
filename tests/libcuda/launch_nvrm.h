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
