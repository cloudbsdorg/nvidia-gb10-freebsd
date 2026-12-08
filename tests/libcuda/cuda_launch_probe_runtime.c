/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_launch_probe_runtime.c - the runtime run of the launch probe.
 *
 * The runtime is loaded when asked for (--cudart), so that a stage without
 * it still runs the driver part.  The calls are the ones of
 * cuda_runtime_api.h; the library is dlopen'ed and each name resolved, and
 * a name that is missing is a FAIL that says which.  The kernel is
 * registered the way the generated code of clang's CUDA mode registers it:
 * a fat binary wrapper, then the host stub that stands for the kernel.
 */
#include <dlfcn.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>

#include "cuda_launch_probe_internal.h"

typedef struct rt_api {
	void	*lib;
	void	**(*register_fatbin)(void *);
	void	(*unregister_fatbin)(void **);
	int	(*register_function)(void **, const void *, const char *,
	    const char *, int, void *, void *, void *, void *, int *);
	int	(*cuda_malloc)(void **, size_t);
	int	(*cuda_free)(void *);
	int	(*cuda_memcpy)(void *, const void *, size_t, int);
	int	(*launch)(const void *, dim3, dim3, void **, size_t, void *);
	int	(*sync)(void);
	const char *(*error_name)(int);
} rt_api;

#define RT_HOST_TO_DEVICE	1
#define RT_DEVICE_TO_HOST	2
#define FATBIN_WRAPPER_MAGIC	0x466243b1

struct fatbin_wrapper {
	int		magic;
	int		version;
	const void	*data;
	void		*unused;
};

static int
rt_load(rt_api *rt, const char *path)
{
	static const struct { const char *name; size_t off; } syms[] = {
		{ "__cudaRegisterFatBinary", offsetof(rt_api, register_fatbin) },
		{ "__cudaUnregisterFatBinary", offsetof(rt_api, unregister_fatbin) },
		{ "__cudaRegisterFunction", offsetof(rt_api, register_function) },
		{ "cudaMalloc", offsetof(rt_api, cuda_malloc) },
		{ "cudaFree", offsetof(rt_api, cuda_free) },
		{ "cudaMemcpy", offsetof(rt_api, cuda_memcpy) },
		{ "cudaLaunchKernel", offsetof(rt_api, launch) },
		{ "cudaDeviceSynchronize", offsetof(rt_api, sync) },
		{ "cudaGetErrorName", offsetof(rt_api, error_name) },
	};
	size_t i;

	memset(rt, 0, sizeof(*rt));
	rt->lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (rt->lib == NULL)
		return (FAIL("saxpy-rt", "dlopen", "the runtime %s did not "
		    "load: %s", path, dlerror()));
	for (i = 0; i < sizeof(syms) / sizeof(syms[0]); i++) {
		void *sym = dlsym(rt->lib, syms[i].name);

		if (sym == NULL)
			return (FAIL("saxpy-rt", "dlsym", "the runtime %s has "
			    "no %s", path, syms[i].name));
		memcpy((char *)rt + syms[i].off, &sym, sizeof(sym));
	}
	return (PASS("saxpy-rt", "dlopen", -1.0, "%s loaded", path));
}

static int
rt_fail(const rt_api *rt, const char *what, int err)
{
	return (FAIL("saxpy-rt", what, "%s returned %s (%d)", what,
	    rt->error_name(err), err));
}

/* The container of this SDK (see lib/libcudart): one PTX member. */
static char *
rt_fatbin(const char *ptx)
{
	/* The container lives in the data of the program, a loaded object:
	 * the runtime reads a fat binary only where it knows the end.  One
	 * container at a time: the probe registers one and the kernel is
	 * small, so 16 KiB is the limit of its fixture. */
	static char buf[16384];
	size_t len = sizeof(buf);
	int n;

	if (strlen(ptx) + 512 > len)
		return (NULL);
	n = snprintf(buf, len, "CUDA-NATIVE-STUB-FATBIN 1\n"
	    "member kind=ptx sm=%u size=%zu sha256="
	    "0000000000000000000000000000000000000000000000000000000000000000\n"
	    "---\n", P.sm, strlen(ptx));
	memcpy(buf + n, ptx, strlen(ptx) + 1);
	return (buf);
}

static int
rt_register(rt_api *rt, void ***handle, char **image, struct fatbin_wrapper *w)
{
	static char host_stub;
	int err;

	*image = rt_fatbin(ptx_saxpy());
	if (*image == NULL)
		return (FAIL("saxpy-rt", "register", "malloc failed"));
	w->magic = FATBIN_WRAPPER_MAGIC;
	w->version = 1;
	w->data = *image;
	w->unused = NULL;
	*handle = rt->register_fatbin(w);
	if (*handle == NULL)
		return (FAIL("saxpy-rt", "register", "__cudaRegisterFatBinary "
		    "refused the fat binary (the reason is on standard error)"));
	err = rt->register_function(*handle, &host_stub, "saxpy", "saxpy",
	    -1, NULL, NULL, NULL, NULL, NULL);
	if (err != 0)
		return (rt_fail(rt, "__cudaRegisterFunction", err));
	P.rt_stub = &host_stub;
	return (PASS("saxpy-rt", "register", -1.0, "the fat binary and the "
	    "host stub of saxpy are registered"));
}

static int
rt_copy_in(const rt_api *rt, struct run *r)
{
	int err;

	if ((err = rt->cuda_malloc((void **)&r->d_in, r->bytes)) != 0 ||
	    (err = rt->cuda_malloc((void **)&r->d_out, r->bytes)) != 0)
		return (rt_fail(rt, "cudaMalloc", err));
	err = rt->cuda_memcpy((void *)r->d_in, r->h_in, r->bytes,
	    RT_HOST_TO_DEVICE);
	if (err == 0)
		err = rt->cuda_memcpy((void *)r->d_out, r->h_out, r->bytes,
		    RT_HOST_TO_DEVICE);
	if (err != 0)
		return (rt_fail(rt, "cudaMemcpy", err));
	return (PASS(r->name, "memory", -1.0, "cudaMalloc and cudaMemcpy: 2 x "
	    "%zu bytes", r->bytes));
}

static int
rt_launch(const rt_api *rt, struct run *r)
{
	float a = 1.5f, b = -0.25f;
	unsigned n = P.count;
	void *args[5] = { &r->d_out, &r->d_in, &a, &b, &n };
	dim3 grid = { (P.count + BLOCK - 1) / BLOCK, 1, 1 };
	dim3 block = { BLOCK, 1, 1 };
	double t0 = now_ms();
	int err;

	err = rt->launch(P.rt_stub, grid, block, args, 0, NULL);
	if (err != 0)
		return (rt_fail(rt, "cudaLaunchKernel", err));
	PASS(r->name, "launch", now_ms() - t0, "cudaLaunchKernel accepted %u "
	    "blocks of %u threads", grid.x, BLOCK);
	if ((err = rt->sync()) != 0)
		return (rt_fail(rt, "cudaDeviceSynchronize", err));
	return (PASS(r->name, "synchronize", now_ms() - t0,
	    "cudaDeviceSynchronize returned"));
}

static int
rt_body(rt_api *rt, struct run *r)
{
	void **handle = NULL;
	char *image = NULL;
	struct fatbin_wrapper wrapper;
	int ok, err;

	ok = rt_register(rt, &handle, &image, &wrapper) &&
	    setup_host(r, 1) && rt_copy_in(rt, r) && rt_launch(rt, r);
	if (ok && P.launch_only) {
		step(r->name, "verify", "not-run", -1.0, "this backend runs no "
		    "kernel (--launch-only): the launch was accepted, the data "
		    "was not checked");
	} else if (ok) {
		err = rt->cuda_memcpy(r->h_out, (void *)r->d_out, r->bytes,
		    RT_DEVICE_TO_HOST);
		ok = err != 0 ? rt_fail(rt, "cudaMemcpy", err) :
		    verify_saxpy(r, 1.5f, -0.25f);
	}
	if (r->d_in != 0)
		rt->cuda_free((void *)r->d_in);
	if (r->d_out != 0)
		rt->cuda_free((void *)r->d_out);
	if (handle != NULL)
		rt->unregister_fatbin(handle);
	return (ok);
}

int
cudart_run(void)
{
	rt_api rt;
	struct run r = { .name = "saxpy-rt", .ptx = ptx_saxpy() };
	int ok;

	if (!rt_load(&rt, P.cudart_path))
		return (0);
	ok = rt_body(&rt, &r);
	free(r.h_in);
	free(r.h_out);
	return (ok);
}
