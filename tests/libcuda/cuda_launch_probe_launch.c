/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_launch_probe_launch.c - the driver run of the launch probe.
 *
 * The device, the buffers, the module, the launch and the check of the
 * data: the steps of one kernel through the driver API (cuInit,
 * cuDeviceGet, cuCtxCreate, cuModuleLoadData, cuModuleGetFunction,
 * cuMemAlloc, cuMemcpyHtoD, cuLaunchKernel, cuCtxSynchronize,
 * cuMemcpyDtoH).  The runtime run uses the buffers and the check of saxpy
 * from here too.
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_launch_probe_internal.h"

static const char *
result_name(CUresult r)
{
	const char *name = NULL;

	if (cuGetErrorName(r, &name) != CUDA_SUCCESS || name == NULL)
		return ("CUDA_ERROR_UNKNOWN");
	return (name);
}

/* A driver call that failed, as one FAIL record. */
static int
cu_fail(const char *kernel, const char *what, CUresult r)
{
	const char *text = NULL;

	if (cuGetErrorString(r, &text) != CUDA_SUCCESS || text == NULL)
		text = "no text";
	return (FAIL(kernel, what, "%s returned %s (%d): %s", what,
	    result_name(r), (int)r, text));
}

int
verify_saxpy(const struct run *r, float a, float b)
{
	const float *in = r->h_in, *out = r->h_out;
	unsigned i, bad = 0, first = 0;

	for (i = 0; i < P.count; i++) {
		float want = fmaf(a, in[i], b);

		if (memcmp(&want, &out[i], sizeof(float)) != 0) {
			if (bad++ == 0)
				first = i;
		}
	}
	if (bad == 0)
		return (PASS(r->name, "verify", -1.0, "all %u elements equal "
		    "fmaf(%g, in[i], %g)", P.count, a, b));
	return (FAIL(r->name, "verify", "%u of %u elements wrong, the first "
	    "at %u: got %g, want %g", bad, P.count, first, out[first],
	    fmaf(a, in[first], b)));
}

static int
verify_rev(const struct run *r)
{
	const uint32_t *in = r->h_in, *out = r->h_out;
	unsigned i, bad = 0, first = 0;

	for (i = 0; i < P.count; i++) {
		unsigned blk = i & ~(BLOCK - 1), t = i & (BLOCK - 1);

		if (out[i] != in[blk + (BLOCK - 1 - t)]) {
			if (bad++ == 0)
				first = i;
		}
	}
	if (bad == 0)
		return (PASS(r->name, "verify", -1.0, "all %u elements are "
		    "their block reversed through shared memory", P.count));
	return (FAIL(r->name, "verify", "%u of %u elements wrong, the first "
	    "at %u: got %#x, want %#x", bad, P.count, first, out[first],
	    in[(first & ~(BLOCK - 1)) + (BLOCK - 1 - (first & (BLOCK - 1)))]));
}

static void
fill_inputs(struct run *r, int is_float)
{
	unsigned i;

	for (i = 0; i < P.count; i++) {
		if (is_float)
			((float *)r->h_in)[i] = (float)(i % 4093) * 0.25f - 100.0f;
		else
			((uint32_t *)r->h_in)[i] = i * 2654435761u + 12345u;
	}
	memset(r->h_out, 0xa5, r->bytes);
}

static int
launch(struct run *r, int is_float)
{
	float a = 1.5f, b = -0.25f;
	unsigned n = P.count, blocks = (P.count + BLOCK - 1) / BLOCK;
	void *args_s[5] = { &r->d_out, &r->d_in, &a, &b, &n };
	void *args_r[2] = { &r->d_out, &r->d_in };
	double t0 = now_ms(), t1;
	CUresult res;

	res = cuLaunchKernel(r->fn, blocks, 1, 1, BLOCK, 1, 1, 0, NULL,
	    is_float ? args_s : args_r, NULL);
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "launch", res));
	t1 = now_ms();
	PASS(r->name, "launch", t1 - t0, "cuLaunchKernel accepted %u blocks "
	    "of %u threads", blocks, BLOCK);
	res = cuCtxSynchronize();
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "synchronize", res));
	return (PASS(r->name, "synchronize", now_ms() - t0,
	    "cuCtxSynchronize returned (time: from the launch call)"));
}

/* The host side of a run: the buffers, the input and the 0xa5 output. */
int
setup_host(struct run *r, int is_float)
{
	r->bytes = (size_t)P.count * 4;
	r->h_in = malloc(r->bytes);
	r->h_out = malloc(r->bytes);
	if (r->h_in == NULL || r->h_out == NULL)
		return (FAIL(r->name, "alloc_host", "malloc of %zu bytes "
		    "failed", r->bytes));
	fill_inputs(r, is_float);
	return (1);
}

static int
setup_buffers(struct run *r, int is_float)
{
	CUresult res;

	if (!setup_host(r, is_float))
		return (0);
	if ((res = cuMemAlloc(&r->d_in, r->bytes)) != CUDA_SUCCESS ||
	    (res = cuMemAlloc(&r->d_out, r->bytes)) != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuMemAlloc", res));
	if ((res = cuMemcpyHtoD(r->d_in, r->h_in, r->bytes)) != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuMemcpyHtoD", res));
	/* the output starts as the 0xa5 pattern, so an unwritten element shows */
	if ((res = cuMemcpyHtoD(r->d_out, r->h_out, r->bytes)) != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuMemcpyHtoD", res));
	return (PASS(r->name, "memory", -1.0, "2 x %zu bytes of video memory "
	    "allocated and the input copied in", r->bytes));
}

static int
load_function(struct run *r, const char *entry)
{
	CUresult res;
	double t0 = now_ms();

	res = cuModuleLoadData(&r->module, r->ptx);
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuModuleLoadData", res));
	PASS(r->name, "module", now_ms() - t0, "cuModuleLoadData took %zu "
	    "bytes of PTX", strlen(r->ptx));
	res = cuModuleGetFunction(&r->fn, r->module, entry);
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuModuleGetFunction", res));
	return (PASS(r->name, "function", -1.0, "cuModuleGetFunction found %s",
	    entry));
}

static void
run_cleanup(struct run *r)
{
	if (r->d_in != 0)
		cuMemFree(r->d_in);
	if (r->d_out != 0)
		cuMemFree(r->d_out);
	if (r->module != NULL)
		cuModuleUnload(r->module);
	free(r->h_in);
	free(r->h_out);
}

int
run_kernel(struct run *r, const char *entry, int is_float)
{
	CUresult res;
	int ok;

	ok = run_compiler(r->name, r->ptx) && load_function(r, entry) &&
	    setup_buffers(r, is_float) && launch(r, is_float);
	if (ok && P.launch_only) {
		step(r->name, "verify", "not-run", -1.0, "this backend runs no "
		    "kernel (--launch-only): the launch was accepted, the data "
		    "was not checked");
	} else if (ok) {
		res = cuMemcpyDtoH(r->h_out, r->d_out, r->bytes);
		if (res != CUDA_SUCCESS)
			ok = cu_fail(r->name, "cuMemcpyDtoH", res);
		else
			ok = is_float ? verify_saxpy(r, 1.5f, -0.25f) :
			    verify_rev(r);
	}
	run_cleanup(r);
	return (ok);
}

int
open_device(CUcontext *ctx)
{
	CUdevice dev;
	CUresult res;
	int count = 0;

	if ((res = cuInit(0)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuInit", res));
	PASS("driver", "cuInit", -1.0, "cuInit returned CUDA_SUCCESS");
	if ((res = cuDeviceGetCount(&count)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuDeviceGetCount", res));
	if ((res = cuDeviceGet(&dev, P.device_index)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuDeviceGet", res));
	if ((res = cuDeviceGetName(P.gpu, sizeof(P.gpu), dev)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuDeviceGetName", res));
	PASS("driver", "cuDeviceGet", -1.0, "device %d of %d is %s",
	    P.device_index, count, P.gpu);
	if ((res = cuCtxCreate(ctx, CU_CTX_SCHED_AUTO, dev)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuCtxCreate", res));
	/* cuCtxCreate of this library does not make the context current */
	if ((res = cuCtxSetCurrent(*ctx)) != CUDA_SUCCESS) {
		cuCtxDestroy(*ctx);
		*ctx = NULL;
		return (cu_fail("driver", "cuCtxSetCurrent", res));
	}
	return (PASS("driver", "cuCtxCreate", -1.0, "a context on %s, made "
	    "current", P.gpu));
}
