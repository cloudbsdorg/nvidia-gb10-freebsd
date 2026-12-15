/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_stream_vmm_steps.c - the steps of cuda_stream_vmm_probe: the device,
 * the kernel, the streams part and the virtual memory part.
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_stream_vmm_probe.h"

/* ---- the kernel ----------------------------------------------------- */

static int
launch_saxpy(const char *kernel, const char *name, state *s, CUstream stream,
    CUdeviceptr out, CUdeviceptr in)
{
	float a = SAXPY_A, b = SAXPY_B;
	unsigned n = P.count, blocks = (P.count + BLOCK - 1) / BLOCK;
	void *args[] = { &out, &in, &a, &b, &n };
	double t0 = now_ms();
	CUresult res;

	res = cuLaunchKernel(s->fn, blocks, 1, 1, BLOCK, 1, 1, 0, stream,
	    args, NULL);
	if (res != CUDA_SUCCESS)
		return (cu_fail(kernel, name, res));
	return (PASS(kernel, name, now_ms() - t0, "cuLaunchKernel accepted "
	    "%u blocks of %u threads", blocks, BLOCK));
}

/* Check every element of what the GPU wrote against the host's own saxpy. */
static int
verify(const char *kernel, const char *name, const state *s, CUdeviceptr dev,
    int twice)
{
	unsigned i, bad = 0, first = 0;
	CUresult res;
	float want = 0, got = 0;

	if (P.launch_only)
		return (step(kernel, name, ST_NOT_RUN, -1.0, "this backend "
		    "runs no kernel (--launch-only): the launch was accepted, "
		    "the data was not checked"));
	memset(s->h_out, FILL_BYTE, s->bytes);
	res = cuMemcpyDtoH(s->h_out, dev, s->bytes);
	if (res != CUDA_SUCCESS)
		return (cu_fail(kernel, name, res));
	for (i = 0; i < P.count; i++) {
		float w = fmaf(SAXPY_A, s->h_in[i], SAXPY_B);

		if (twice)
			w = fmaf(SAXPY_A, w, SAXPY_B);
		if (memcmp(&w, &s->h_out[i], sizeof(float)) != 0 &&
		    bad++ == 0) {
			first = i;
			want = w;
			got = s->h_out[i];
		}
	}
	if (bad == 0)
		return (PASS(kernel, name, -1.0, "all %u elements are %s",
		    P.count, twice ? "saxpy of saxpy of the input" :
		    "saxpy of the input"));
	return (FAIL(kernel, name, "%u of %u elements wrong, the first at "
	    "%u: got %g, want %g", bad, P.count, first, got, want));
}

/* ---- the setup and the cleanup -------------------------------------- */

int
open_device(state *s)
{
	CUdevice dev;
	int count = 0;

	CALL("driver", "cuInit", cuInit(0), "cuInit returned CUDA_SUCCESS");
	CALL("driver", "cuDeviceGetCount", cuDeviceGetCount(&count),
	    "%d devices", count);
	CALL("driver", "cuDeviceGet", cuDeviceGet(&dev, (int)P.device_index),
	    "device %u of %d", P.device_index, count);
	CALL("driver", "cuDeviceGetName", cuDeviceGetName(P.gpu, sizeof(P.gpu),
	    dev), "the device is %s", P.gpu);
	CALL("driver", "cuCtxCreate", cuCtxCreate(&s->ctx, CU_CTX_SCHED_AUTO,
	    dev), "a context on %s", P.gpu);
	/* cuCtxCreate of this library does not make the context current */
	CALL("driver", "cuCtxSetCurrent", cuCtxSetCurrent(s->ctx),
	    "the context is current");
	return (1);
}

static int
load_kernel(state *s)
{
	double t0 = now_ms();
	CUresult res = cuModuleLoadData(&s->module, P.ptx);

	if (res != CUDA_SUCCESS)
		return (cu_fail("module", "cuModuleLoadData", res));
	PASS("module", "cuModuleLoadData", now_ms() - t0, "%zu bytes of PTX "
	    "compiled by the compiler of the library", strlen(P.ptx));
	CALL("module", "cuModuleGetFunction", cuModuleGetFunction(&s->fn,
	    s->module, "saxpy"), "found saxpy");
	return (1);
}

static int
make_buffers(state *s)
{
	unsigned i;

	s->bytes = (size_t)P.count * sizeof(float);
	s->h_in = malloc(s->bytes);
	s->h_out = malloc(s->bytes);
	if (s->h_in == NULL || s->h_out == NULL)
		return (FAIL("module", "alloc_host", "malloc of %zu bytes "
		    "failed", s->bytes));
	for (i = 0; i < P.count; i++)
		s->h_in[i] = (float)(i % 4093) * 0.25f - 100.0f;
	memset(s->h_out, FILL_BYTE, s->bytes);
	CALL("module", "cuMemAlloc", cuMemAlloc(&s->d_in, s->bytes),
	    "input %zu bytes", s->bytes);
	CALL("module", "cuMemcpyHtoD", cuMemcpyHtoD(s->d_in, s->h_in,
	    s->bytes), "the input is on the device");
	return (1);
}

/* An output buffer that starts as the fill pattern. */
static int
make_output(state *s, CUdeviceptr *dev, const char *what)
{
	CUresult res = cuMemAlloc(dev, s->bytes);

	if (res == CUDA_SUCCESS)
		res = cuMemcpyHtoD(*dev, s->h_out, s->bytes);
	if (res != CUDA_SUCCESS)
		return (cu_fail("streams", what, res));
	return (1);
}

/* What the cleanup found: the first release that failed. */
typedef struct released {
	const char	*what;
	CUresult	result;
} released;

static void
release(released *rel, const char *what, CUresult res)
{
	if (res != CUDA_SUCCESS && rel->what == NULL) {
		rel->what = what;
		rel->result = res;
	}
}

/* Undo everything the run made, in the reverse order, and say so in one step. */
void
cleanup(state *s)
{
	released rel = { NULL, CUDA_SUCCESS };

	if (s->mapped)
		release(&rel, "cuMemUnmap", cuMemUnmap(s->va, s->va_size));
	if (s->have_phys)
		release(&rel, "cuMemRelease", cuMemRelease(s->phys));
	if (s->va != 0)
		release(&rel, "cuMemAddressFree", cuMemAddressFree(s->va,
		    s->va_size));
	if (s->ev_start != NULL)
		release(&rel, "cuEventDestroy", cuEventDestroy(s->ev_start));
	if (s->ev_done != NULL)
		release(&rel, "cuEventDestroy", cuEventDestroy(s->ev_done));
	if (s->ev_end != NULL)
		release(&rel, "cuEventDestroy", cuEventDestroy(s->ev_end));
	if (s->sa != NULL)
		release(&rel, "cuStreamDestroy", cuStreamDestroy(s->sa));
	if (s->sb != NULL)
		release(&rel, "cuStreamDestroy", cuStreamDestroy(s->sb));
	if (s->d_in != 0)
		release(&rel, "cuMemFree", cuMemFree(s->d_in));
	if (s->d_a != 0)
		release(&rel, "cuMemFree", cuMemFree(s->d_a));
	if (s->d_b != 0)
		release(&rel, "cuMemFree", cuMemFree(s->d_b));
	if (s->d_c != 0)
		release(&rel, "cuMemFree", cuMemFree(s->d_c));
	if (s->module != NULL)
		release(&rel, "cuModuleUnload", cuModuleUnload(s->module));
	if (s->ctx != NULL)
		release(&rel, "cuCtxDestroy", cuCtxDestroy(s->ctx));
	free(s->h_in);
	free(s->h_out);
	if (rel.what != NULL)
		cu_fail("cleanup", rel.what, rel.result);
	else
		PASS("cleanup", "release", -1.0, "every object the run made "
		    "is released");
}

/* ---- the streams part ----------------------------------------------- */

static int
streams_part(state *s)
{
	static const char K[] = "streams";
	float ms = 0;
	CUresult res;
	int ok;

	CALL(K, "cuStreamCreate_a", cuStreamCreate(&s->sa,
	    CU_STREAM_NON_BLOCKING), "stream A");
	CALL(K, "cuStreamCreate_b", cuStreamCreate(&s->sb,
	    CU_STREAM_NON_BLOCKING), "stream B");
	CALL(K, "cuEventCreate_start", cuEventCreate(&s->ev_start,
	    CU_EVENT_DEFAULT), "the first event, with timing");
	CALL(K, "cuEventCreate_done", cuEventCreate(&s->ev_done,
	    CU_EVENT_DEFAULT), "the event A is waited on for, with timing");
	CALL(K, "cuEventCreate_end", cuEventCreate(&s->ev_end,
	    CU_EVENT_DEFAULT), "the last event, with timing");
	if (!make_output(s, &s->d_a, "outA") || !make_output(s, &s->d_b, "outB") ||
	    !make_output(s, &s->d_c, "outC"))
		return (0);
	PASS(K, "outputs", -1.0, "three outputs of %zu bytes, each the fill "
	    "pattern", s->bytes);
	CALL(K, "record_start", cuEventRecord(s->ev_start, s->sa),
	    "start event recorded on A");
	if (!launch_saxpy(K, "launch_a", s, s->sa, s->d_a, s->d_in) ||
	    !launch_saxpy(K, "launch_b", s, s->sb, s->d_b, s->d_in))
		return (0);
	CALL(K, "record_done", cuEventRecord(s->ev_done, s->sa),
	    "an event recorded on A after its launch");
	CALL(K, "wait", cuStreamWaitEvent(s->sb, s->ev_done, 0),
	    "B waits for the event of A");
	if (!launch_saxpy(K, "launch_dependent", s, s->sb, s->d_c, s->d_a))
		return (0);
	CALL(K, "record_end", cuEventRecord(s->ev_end, s->sb),
	    "the last event recorded on B");
	CALL(K, "cuEventSynchronize", cuEventSynchronize(s->ev_end),
	    "the last event was reached");
	if ((res = cuEventElapsedTime(&ms, s->ev_start, s->ev_end)) !=
	    CUDA_SUCCESS)
		return (cu_fail(K, "elapsed", res));
	if (!(ms > 0.0f))
		return (FAIL(K, "elapsed", "cuEventElapsedTime gave %g ms: "
		    "the time from the first to the last event is not above 0", ms));
	PASS(K, "elapsed", -1.0, "cuEventElapsedTime from the first to the "
	    "last event: %g ms (above 0)", ms);
	CALL(K, "cuStreamSynchronize_a", cuStreamSynchronize(s->sa),
	    "stream A is empty");
	CALL(K, "cuStreamSynchronize_b", cuStreamSynchronize(s->sb),
	    "stream B is empty");
	/* all three are checked, so one wrong output does not hide another */
	ok = verify(K, "verify_a", s, s->d_a, 0);
	ok &= verify(K, "verify_b", s, s->d_b, 0);
	ok &= verify(K, "verify_dependent", s, s->d_c, 1);
	return (ok);
}

/* ---- the vmm part --------------------------------------------------- */

static size_t
round_up(size_t n, size_t unit)
{
	return ((n + unit - 1) / unit * unit);
}

static int
vmm_part(state *s)
{
	static const char K[] = "vmm";
	CUmemAllocationProp prop;
	CUmemAccessDesc desc;
	size_t gran = 0;

	memset(&prop, 0, sizeof(prop));
	prop.type = CU_MEM_ALLOCATION_TYPE_PINNED;
	prop.location.type = CU_MEM_LOCATION_TYPE_DEVICE;
	prop.location.id = (int)P.device_index;
	memset(&desc, 0, sizeof(desc));
	desc.location = prop.location;
	desc.flags = CU_MEM_ACCESS_FLAGS_PROT_READWRITE;
	CALL(K, "granularity", cuMemGetAllocationGranularity(&gran, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), "the granularity is %zu bytes",
	    gran);
	if (gran == 0)
		return (FAIL(K, "granularity", "cuMemGetAllocationGranularity "
		    "answered 0: a range cannot be sized"));
	s->va_size = round_up(s->bytes, gran);
	CALL(K, "reserve", cuMemAddressReserve(&s->va, s->va_size, 0, 0, 0),
	    "%zu bytes of address space at %#llx", s->va_size,
	    (unsigned long long)s->va);
	TRY(K, "create", cuMemCreate(&s->phys, s->va_size, &prop, 0));
	s->have_phys = 1;
	PASS(K, "create", -1.0, "%zu bytes of physical memory", s->va_size);
	TRY(K, "map", cuMemMap(s->va, s->va_size, 0, s->phys, 0));
	s->mapped = 1;
	PASS(K, "map", -1.0, "the memory is mapped at the range");
	CALL(K, "access", cuMemSetAccess(s->va, s->va_size, &desc, 1),
	    "read-write access for the device");
	memset(s->h_out, FILL_BYTE, s->bytes);
	CALL(K, "cuMemcpyHtoD", cuMemcpyHtoD(s->va, s->h_out, s->bytes),
	    "the mapped memory takes the fill pattern");
	if (!launch_saxpy(K, "launch", s, NULL, s->va, s->d_in))
		return (0);
	CALL(K, "synchronize", cuCtxSynchronize(), "cuCtxSynchronize returned");
	if (!verify(K, "verify", s, s->va, 0))
		return (0);
	s->mapped = 0;
	CALL(K, "unmap", cuMemUnmap(s->va, s->va_size),
	    "the range is unmapped");
	s->have_phys = 0;
	CALL(K, "release", cuMemRelease(s->phys),
	    "the physical memory is released");
	TRY(K, "free", cuMemAddressFree(s->va, s->va_size));
	s->va = 0;
	return (PASS(K, "free", -1.0, "the address space is freed"));
}

/* The kernel and the buffers, then the two parts: independent, so a failure of the first does not hide the second. */
int
run_parts(state *s)
{
	int streams_ok, vmm_ok;

	if (!load_kernel(s) || !make_buffers(s))
		return (0);
	streams_ok = streams_part(s);
	vmm_ok = vmm_part(s);
	return (streams_ok && vmm_ok);
}
