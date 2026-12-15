// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// launch_cfg_test.cu - cuda-native SDK test input (Track #2433): the launch
// configuration of the Runtime API, cudaLaunchConfig_t, cudaLaunchAttribute
// and cudaLaunchAttributeID, and the template cudaLaunchKernelEx.
//
// The entry point behind cudaLaunchKernelEx is cudaLaunchKernelExC, which
// libcudart defines (and which a real device runs).  This host program
// defines its own cudaLaunchKernelExC that records what it is called with, so
// the checks are about what the template hands over: the configuration, the
// kernel, and an array of pointers to the arguments in the kernel's own
// parameter types.  The layout checks are static_asserts: the structures have
// the layout of the Driver API's (the runtime passes them on), which the
// Runtime API reference documents.

#include <stddef.h>
#include <stdio.h>

#include <cuda_runtime.h>

#include "check.h"

/* ---- layout, checked at compile time ------------------------------------- */
static_assert(sizeof(cudaLaunchAttributeValue) == 64 &&
    alignof(cudaLaunchAttributeValue) == 8,
    "the value of an attribute is 64 bytes, aligned to 8");
static_assert(sizeof(cudaLaunchAttribute) == 72 &&
    offsetof(cudaLaunchAttribute, val) == 8,
    "an attribute is its id padded to 8 bytes, then the 64-byte value");
static_assert(sizeof(cudaLaunchConfig_t) == 56 &&
    offsetof(cudaLaunchConfig_t, dynamicSmemBytes) == 24 &&
    offsetof(cudaLaunchConfig_t, stream) == 32 &&
    offsetof(cudaLaunchConfig_t, attrs) == 40 &&
    offsetof(cudaLaunchConfig_t, numAttrs) == 48,
    "a configuration is the two dim3, the shared memory, the stream, the "
    "attributes and their count");

/* The numbers of the attribute ids, from the Runtime API reference. */
static_assert(cudaLaunchAttributeIgnore == 0 &&
    cudaLaunchAttributeAccessPolicyWindow == 1 &&
    cudaLaunchAttributeCooperative == 2 &&
    cudaLaunchAttributeSynchronizationPolicy == 3 &&
    cudaLaunchAttributeClusterDimension == 4 &&
    cudaLaunchAttributeClusterSchedulingPolicyPreference == 5 &&
    cudaLaunchAttributeProgrammaticStreamSerialization == 6 &&
    cudaLaunchAttributeProgrammaticEvent == 7 &&
    cudaLaunchAttributePriority == 8 &&
    cudaLaunchAttributeMemSyncDomainMap == 9 &&
    cudaLaunchAttributeMemSyncDomain == 10 &&
    cudaLaunchAttributePreferredClusterDimension == 11 &&
    cudaLaunchAttributeLaunchCompletionEvent == 12 &&
    cudaLaunchAttributeDeviceUpdatableKernelNode == 13 &&
    cudaLaunchAttributePreferredSharedMemoryCarveout == 14,
    "the attribute ids have the numbers of the Runtime API reference");

#if !defined(__CUDA_ARCH__)

/* ---- the entry point, recorded ------------------------------------------- */
struct seen {
	int calls;
	const cudaLaunchConfig_t *config;
	const void *func;
	/* Called with the argument array while the entry point runs: the
	 * pointed-to values live in the template's frame and are gone when
	 * cudaLaunchKernelEx returns. */
	void (*inspect)(void **args);
};

static struct seen seen;

extern "C" cudaError_t cudaLaunchKernelExC(const cudaLaunchConfig_t *config,
    const void *func, void **args)
{
	seen.calls++;
	seen.config = config;
	seen.func = func;
	if (seen.inspect)
		seen.inspect(args);
	return cudaErrorLaunchFailure;	/* a value no real call gives by chance */
}

/* A kernel with an int, a float and a pointer, the shapes ggml-cuda passes. */
__global__ void k_args(int a, float b, int *p)
{
	p[0] = a + (int)b;
}

/* A kernel whose parameter types differ from the arguments the test passes
 * (an int for the float, a float for the double, an int for the long long):
 * each argument must arrive converted to the parameter type, not as passed. */
__global__ void k_float(float v, double w, long long n)
{
	(void)v;
	(void)w;
	(void)n;
}

/* A parameter type that overloads unary &: the array must hold the address
 * of the value, not what the overload returns. */
struct odd_amp {
	int v;
	void *operator&() const { return nullptr; }
};

__global__ void k_odd(odd_amp o)
{
	(void)o;
}

static void layout_values(void)
{
	cudaLaunchAttribute attr = {};

	attr.id = cudaLaunchAttributeProgrammaticStreamSerialization;
	attr.val.programmaticStreamSerializationAllowed = 1;
	truth("an attribute holds an id and a value member (the one ggml-cuda sets)",
	    attr.id == cudaLaunchAttributeProgrammaticStreamSerialization &&
	    attr.val.programmaticStreamSerializationAllowed == 1);

	cudaLaunchAttributeValue v = {};
	v.clusterDim.x = 2;
	v.clusterDim.y = 3;
	v.clusterDim.z = 4;
	bits("a cluster dimension is three unsigned ints from the first byte (x)",
	    ((unsigned int *)&v)[0], 2u);
	bits("a cluster dimension is three unsigned ints (z)",
	    ((unsigned int *)&v)[2], 4u);
}

static int g_x;

static void inspect_args(void **args)
{
	bits("the first argument is an int, 7", *(int *)args[0], 7u);
	bits("the second argument is a float, 2.5",
	    bits_of_float(*(float *)args[1]), bits_of_float(2.5f));
	truth("the third argument is the pointer, by address",
	    *(int **)args[2] == &g_x);
}

static void launch_passes_config(void)
{
	cudaLaunchConfig_t cfg = {};
	cudaLaunchAttribute attr = {};

	attr.id = cudaLaunchAttributeProgrammaticStreamSerialization;
	attr.val.programmaticStreamSerializationAllowed = 1;
	cfg.gridDim = dim3(4, 2, 1);
	cfg.blockDim = dim3(128, 1, 1);
	cfg.dynamicSmemBytes = 256;
	cfg.attrs = &attr;
	cfg.numAttrs = 1;

	seen = {};
	seen.inspect = inspect_args;
	cudaError_t rc = cudaLaunchKernelEx(&cfg, k_args, 7, 2.5f, &g_x);
	bits("cudaLaunchKernelEx returns what the entry point returned",
	    (unsigned int)rc, (unsigned int)cudaErrorLaunchFailure);
	bits("the entry point is called once", (unsigned int)seen.calls, 1u);
	truth("the configuration is passed as it is, by address",
	    seen.config == &cfg);
	truth("the kernel is the one named, as a function address",
	    seen.func == (const void *)k_args);
}

static void inspect_converted(void **args)
{
	bits("an int argument for a float parameter arrives as the float 3.0",
	    bits_of_float(*(float *)args[0]), bits_of_float(3.0f));
	truth("a float argument for a double parameter arrives as the double 1.5",
	    *(double *)args[1] == 1.5);
	truth("an int argument for a long long parameter arrives as the long long 5",
	    *(long long *)args[2] == 5);
}

static void launch_converts_to_parameter_types(void)
{
	cudaLaunchConfig_t cfg = {};

	seen = {};
	seen.inspect = inspect_converted;
	/* An int for the float, a float for the double, an int for the long
	 * long: the array holds the kernel's types. */
	cudaLaunchKernelEx(&cfg, k_float, 3, 1.5f, 5);
	bits("the entry point is called once for the converting launch",
	    (unsigned int)seen.calls, 1u);
}

static void inspect_odd(void **args)
{
	truth("the address of a parameter whose type overloads & is not null",
	    args[0] != nullptr);
	bits("the value behind it is the argument, 42",
	    args[0] ? (unsigned int)((odd_amp *)args[0])->v : 0u, 42u);
}

static void launch_with_overloaded_address(void)
{
	cudaLaunchConfig_t cfg = {};
	odd_amp o;

	o.v = 42;
	seen = {};
	seen.inspect = inspect_odd;
	cudaLaunchKernelEx(&cfg, k_odd, o);
	bits("the entry point is called once for the overloaded-address launch",
	    (unsigned int)seen.calls, 1u);
}

int main(void)
{
	layout_values();
	launch_passes_config();
	launch_converts_to_parameter_types();
	launch_with_overloaded_address();
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* !__CUDA_ARCH__ */
