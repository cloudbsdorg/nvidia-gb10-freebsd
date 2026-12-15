/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test.c - the runtime launches kernels end to end.  The sources of
 * libcuda and of libcudart are compiled into this one program
 * (CUDA_NATIVE_TESTING), so the test reaches the executor of the fake
 * provider, the part that plays the GPU: it runs the vector add of the
 * kernel "vadd" on the memory the runtime allocated, and the results are
 * compared.  The same executor fails a launch on request, which is how the
 * sticky and the non-sticky errors are driven.
 *
 * Usage: launch_test MODE
 * Each negative case names the error path it drives.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>
#include "cuda_internal.h"
#include "../libcuda/t.h"
#include "../libcuda/fake_vecadd.h"

#define FATBIN_MAGIC "CUDA-NATIVE-STUB-FATBIN 1\n"
#define FATBIN_WRAPPER_MAGIC 0x466243b1

struct fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

/* The module of the vector add: its kernel name is the one a C++ compiler
 * would give it, so the registration's device name and its device function
 * are two different strings. */
static const char vadd_ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    ".visible .entry _Z4vaddPKfS0_Pfi(\n"
    "\t.param .u64 vadd_param_0,\n"
    "\t.param .u64 vadd_param_1,\n"
    "\t.param .u64 vadd_param_2,\n"
    "\t.param .u32 vadd_param_3\n"
    ")\n"
    "{\n\tret;\n}\n"
    ".visible .entry noargs()\n{\n\tret;\n}\n";

/* What the executor does with the next launch. */
static struct {
	atomic_uint calls;
	unsigned grid[3], block[3], shared;
	size_t param_bytes;
	CUresult result;
	int run_vadd;
	/* The name of the entry of the last launch. */
	char entry[64];
} seen;

static CUresult
executor(const cuda_launch_request *r, void *user)
{
	(void)user;
	atomic_fetch_add(&seen.calls, 1);
	snprintf(seen.entry, sizeof(seen.entry), "%s", r->entry->name);
	memcpy(seen.grid, r->grid, sizeof(seen.grid));
	memcpy(seen.block, r->block, sizeof(seen.block));
	seen.shared = r->shared_bytes;
	seen.param_bytes = r->param_bytes;
	if (seen.result != CUDA_SUCCESS)
		return (seen.result);
	if (seen.run_vadd && strcmp(r->entry->name, "_Z4vaddPKfS0_Pfi") == 0)
		/* the grid decides how many elements a launch covers: each
		 * thread of the launch handles one */
		return (fake_vecadd(r, 1));
	return (CUDA_SUCCESS);
}

static dim3
dim3_of(unsigned x, unsigned y, unsigned z)
{
	dim3 value;

	value.x = x;
	value.y = y;
	value.z = z;
	return (value);
}

static const void *
make_fatbin(char *buffer, size_t size, const char *kind, const char *image)
{
	int length;

	length = snprintf(buffer, size, FATBIN_MAGIC
	    "member kind=%s sm=120 size=%zu sha256="
	    "0000000000000000000000000000000000000000000000000000000000000000\n"
	    "---\n", kind, strlen(image));
	memcpy(buffer + length, image, strlen(image) + 1);
	return (buffer);
}

static char fatbin_data[4096];
static struct fatbin_wrapper wrapper;

/* Register the module of the vector add and its two kernels. */
static void **
register_vadd(const char *device_func, const char *device_name)
{
	void **handle;

	make_fatbin(fatbin_data, sizeof(fatbin_data), "ptx", vadd_ptx);
	wrapper.magic = FATBIN_WRAPPER_MAGIC;
	wrapper.version = 1;
	wrapper.data = fatbin_data;
	wrapper.unused = NULL;
	handle = __cudaRegisterFatBinary(&wrapper);
	if (handle == NULL)
		return (NULL);
	CHECK_EQ(__cudaRegisterFunction(handle, (void *)(uintptr_t)0x1000,
	    device_func, device_name, 1024, NULL, NULL, NULL, NULL, NULL), 0);
	CHECK_EQ(__cudaRegisterFunction(handle, (void *)(uintptr_t)0x2000,
	    "noargs", "noargs", 1024, NULL, NULL, NULL, NULL, NULL), 0);
	return (handle);
}

#define VADD_COUNT 1000

/* The reason of the last failure names what the caller must do. */
#define REASON_HAS(text) do {						\
	const char *reason_ = cudaNativeLastFailureReason();		\
	CHECK(reason_ != NULL);						\
	if (reason_ != NULL)						\
		CHECK(strstr(reason_, (text)) != NULL);		\
} while (0)

/* One vector add through the runtime, results compared.  Used on every
 * device, before and after a reset, by every thread. */
static void
vector_add(unsigned block_x)
{
	float *x, *y, *z, *da = NULL, *db = NULL, *dc = NULL;
	int n = VADD_COUNT;
	void *args[4];
	dim3 grid, block;
	size_t shared = 0;
	void *stream = NULL;
	int i, good = 1;

	x = malloc(sizeof(float) * n);
	y = malloc(sizeof(float) * n);
	z = malloc(sizeof(float) * n);
	CHECK(x != NULL && y != NULL && z != NULL);
	for (i = 0; i < n; i++) {
		x[i] = (float)i * 0.5f;
		y[i] = 100.0f - (float)i;
		z[i] = -7.0f;
	}
	CHECK_EQ(cudaMalloc((void **)&da, sizeof(float) * n), cudaSuccess);
	CHECK_EQ(cudaMalloc((void **)&db, sizeof(float) * n), cudaSuccess);
	CHECK_EQ(cudaMalloc((void **)&dc, sizeof(float) * n), cudaSuccess);
	CHECK_EQ(cudaMemcpy(da, x, sizeof(float) * n, cudaMemcpyHostToDevice),
	    cudaSuccess);
	CHECK_EQ(cudaMemcpy(db, y, sizeof(float) * n, cudaMemcpyHostToDevice),
	    cudaSuccess);
	CHECK_EQ(cudaMemset(dc, 0xff, sizeof(float) * n), cudaSuccess);

	args[0] = &da;
	args[1] = &db;
	args[2] = &dc;
	args[3] = &n;
	/* The <<<>>> path of clang: push the configuration, pop it in the
	 * host stub, launch through the stub. */
	CHECK_EQ(__cudaPushCallConfiguration(
	    dim3_of((n + block_x - 1) / block_x, 1, 1), dim3_of(block_x, 1, 1),
	    0, NULL), 0);
	CHECK_EQ(__cudaPopCallConfiguration(&grid, &block, &shared, &stream), 0);
	seen.run_vadd = 1;
	CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x1000, grid, block, args,
	    shared, (cudaStream_t)stream), cudaSuccess);
	CHECK_EQ(cudaDeviceSynchronize(), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	CHECK_EQ(cudaMemcpy(z, dc, sizeof(float) * n, cudaMemcpyDeviceToHost),
	    cudaSuccess);
	for (i = 0; i < n; i++)
		if (z[i] != x[i] + y[i])
			good = 0;
	CHECK_EQ(good, 1);
	/* Every sum is 100 - i / 2: spot-check the arithmetic itself. */
	CHECK(z[0] == 100.0f);
	CHECK(z[10] == 95.0f);
	CHECK(z[999] == 100.0f - 999.0f + 499.5f);
	CHECK_EQ(seen.grid[0], (unsigned)((n + block_x - 1) / block_x));
	CHECK_EQ(seen.block[0], block_x);
	CHECK_EQ(seen.param_bytes, 28);
	CHECK_STR(seen.entry, "_Z4vaddPKfS0_Pfi");
	CHECK_EQ(cudaFree(da), cudaSuccess);
	CHECK_EQ(cudaFree(db), cudaSuccess);
	CHECK_EQ(cudaFree(dc), cudaSuccess);
	free(x);
	free(y);
	free(z);
}

/* A launch the executor sees by the kernel without arguments. */
static void
noargs_launch(void)
{
	CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x2000, dim3_of(3, 2, 1),
	    dim3_of(8, 4, 2), NULL, 128, 0), cudaSuccess);
	CHECK_EQ(seen.grid[0], 3);
	CHECK_EQ(seen.grid[1], 2);
	CHECK_EQ(seen.block[0], 8);
	CHECK_EQ(seen.block[1], 4);
	CHECK_EQ(seen.block[2], 2);
	CHECK_EQ(seen.shared, 128);
	CHECK_EQ(seen.param_bytes, 0);
	CHECK_STR(seen.entry, "noargs");
}

static int
vecadd_mode(int argc, char **argv)
{
	void **handle;
	int devices = 0;
	unsigned before;

	(void)argc;
	(void)argv;
	cuda_fake_set_executor(executor, NULL);
	handle = register_vadd("_Z4vaddPKfS0_Pfi", "vadd");
	CHECK(handle != NULL);
	CHECK_EQ(cudaGetDeviceCount(&devices), cudaSuccess);
	CHECK_EQ(devices, 2);

	/* The vector add, with several block shapes (the grid covers the
	 * elements by its own size). */
	vector_add(256);
	vector_add(128);
	vector_add(1024);
	vector_add(1);
	noargs_launch();

	/* Another device has a module of its own. */
	CHECK_EQ(cudaSetDevice(1), cudaSuccess);
	vector_add(256);
	noargs_launch();
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);

	/* A reset forgets the module; the next launch loads it again. */
	before = cuda_fake_launch_count();
	CHECK_EQ(cudaDeviceReset(), cudaSuccess);
	vector_add(256);
	CHECK(cuda_fake_launch_count() > before);

	/* A kernel registered under a device name the module does not have
	 * is found by its device function. */
	__cudaUnregisterFatBinary(handle);
	handle = register_vadd("_Z4vaddPKfS0_Pfi", "name-the-module-lacks");
	CHECK(handle != NULL);
	vector_add(256);
	__cudaUnregisterFatBinary(handle);
	/* And by the device name when there is no device function. */
	handle = register_vadd(NULL, "_Z4vaddPKfS0_Pfi");
	CHECK(handle != NULL);
	vector_add(256);
	__cudaUnregisterFatBinary(handle);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	return (t_done("vecadd"));
}

/* The error of a failed launch that is not sticky. */
static int
nonsticky_mode(int argc, char **argv)
{
	static const struct {
		CUresult driver;
		cudaError_t runtime;
	} cases[] = {
		{ CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES, cudaErrorLaunchOutOfResources },
		{ CUDA_ERROR_INVALID_VALUE, cudaErrorInvalidValue },
		{ CUDA_ERROR_OUT_OF_MEMORY, cudaErrorMemoryAllocation },
		{ CUDA_ERROR_NOT_SUPPORTED, cudaErrorNotSupported },
		{ CUDA_ERROR_UNKNOWN, cudaErrorUnknown },
		{ CUDA_ERROR_INVALID_HANDLE, cudaErrorInvalidResourceHandle }
	};
	void **handle;
	size_t i;
	void *a = NULL;

	(void)argc;
	(void)argv;
	cuda_fake_set_executor(executor, NULL);
	handle = register_vadd("_Z4vaddPKfS0_Pfi", "vadd");
	CHECK(handle != NULL);
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		seen.result = cases[i].driver;
		CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x2000,
		    dim3_of(1, 1, 1), dim3_of(1, 1, 1), NULL, 0, 0),
		    cases[i].runtime);
		CHECK(cudaNativeLastFailureReason() != NULL);
		/* The error is the error of the thread, and it is read once. */
		CHECK_EQ(cudaPeekAtLastError(), cases[i].runtime);
		CHECK_EQ(cudaGetLastError(), cases[i].runtime);
		CHECK_EQ(cudaGetLastError(), cudaSuccess);
		/* The device is still good: nothing sticks. */
		seen.result = CUDA_SUCCESS;
		CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
		CHECK_EQ(cudaMemset(a, 1, 64), cudaSuccess);
		CHECK_EQ(cudaFree(a), cudaSuccess);
		CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x2000,
		    dim3_of(1, 1, 1), dim3_of(1, 1, 1), NULL, 0, 0),
		    cudaSuccess);
		CHECK_EQ(cudaGetLastError(), cudaSuccess);
	}
	__cudaUnregisterFatBinary(handle);
	return (t_done("nonsticky"));
}

struct heard {
	cudaError_t expected;
	int heard;
};

static void *
other_thread(void *argument)
{
	struct heard *heard = argument;
	void *a = NULL;

	/* The sticky error is the error of the process: this thread never
	 * failed, and still hears it. */
	if (cudaMalloc(&a, 64) == heard->expected &&
	    cudaPeekAtLastError() == heard->expected)
		heard->heard = 1;
	return (NULL);
}

/* The error of a launch that failed on the device leaves the context
 * unusable until the device is reset. */
static int
sticky_mode(int argc, char **argv)
{
	static const CUresult driver[] = {
		CUDA_ERROR_LAUNCH_FAILED, CUDA_ERROR_LAUNCH_TIMEOUT
	};
	static const cudaError_t runtime[] = {
		cudaErrorLaunchFailure, cudaErrorLaunchTimeout
	};
	void **handle;
	void *a = NULL, *pinned = NULL;
	char host[16], other[16];
	size_t i;
	int count = 0, device = -1;
	struct heard heard;
	pthread_t thread;
	void *args[4];

	(void)argc;
	(void)argv;
	cuda_fake_set_executor(executor, NULL);
	handle = register_vadd("_Z4vaddPKfS0_Pfi", "vadd");
	CHECK(handle != NULL);
	memset(host, 1, sizeof(host));
	memset(args, 0, sizeof(args));

	for (i = 0; i < 2; i++) {
		CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
		seen.result = driver[i];
		CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x2000,
		    dim3_of(1, 1, 1), dim3_of(1, 1, 1), NULL, 0, 0),
		    runtime[i]);
		seen.result = CUDA_SUCCESS;
		/* The error is reported, and reading it does not clear it. */
		CHECK_EQ(cudaPeekAtLastError(), runtime[i]);
		CHECK_EQ(cudaGetLastError(), runtime[i]);
		CHECK_EQ(cudaGetLastError(), runtime[i]);
		CHECK_EQ(cudaPeekAtLastError(), runtime[i]);

		/* Every call that needs the device reports it. */
		CHECK_EQ(cudaMalloc(&pinned, 64), runtime[i]);
		REASON_HAS("cudaDeviceReset");
		CHECK_EQ(cudaFree(a), runtime[i]);
		CHECK_EQ(cudaMallocHost(&pinned, 64), runtime[i]);
		CHECK_EQ(cudaFreeHost(host), runtime[i]);
		CHECK_EQ(cudaMemcpy(a, host, 16, cudaMemcpyHostToDevice),
		    runtime[i]);
		CHECK_EQ(cudaMemcpy(other, a, 16, cudaMemcpyDeviceToHost),
		    runtime[i]);
		CHECK_EQ(cudaMemcpy(a, a, 16, cudaMemcpyDeviceToDevice),
		    runtime[i]);
		CHECK_EQ(cudaMemset(a, 0, 16), runtime[i]);
		CHECK_EQ(cudaMemsetAsync(a, 0, 16, 0), runtime[i]);
		CHECK_EQ(cudaMemcpyAsync(a, host, 16, cudaMemcpyHostToDevice, 0),
		    runtime[i]);
		CHECK_EQ(cudaDeviceSynchronize(), runtime[i]);
		CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x2000,
		    dim3_of(1, 1, 1), dim3_of(1, 1, 1), NULL, 0, 0), runtime[i]);
		CHECK_EQ(cudaStreamSynchronize(0), runtime[i]);
		/* What needs no device still works. */
		CHECK_EQ(cudaMemcpy(other, host, 16, cudaMemcpyHostToHost),
		    cudaSuccess);
		CHECK_EQ(memcmp(other, host, 16), 0);
		CHECK_EQ(cudaFree(NULL), cudaSuccess);
		CHECK_EQ(cudaGetDeviceCount(&count), cudaSuccess);
		CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
		CHECK_EQ(cudaRuntimeGetVersion(&count), cudaSuccess);

		/* The error is the process's: another thread hears it. */
		heard.expected = runtime[i];
		heard.heard = 0;
		CHECK_EQ(pthread_create(&thread, NULL, other_thread, &heard), 0);
		CHECK_EQ(pthread_join(thread, NULL), 0);
		CHECK_EQ(heard.heard, 1);

		/* The reset is the way out. */
		CHECK_EQ(cudaDeviceReset(), cudaSuccess);
		CHECK_EQ(cudaPeekAtLastError(), cudaSuccess);
		CHECK_EQ(cudaGetLastError(), cudaSuccess);
		vector_add(256);
		noargs_launch();
		CHECK_EQ(cudaGetLastError(), cudaSuccess);
	}

	/* A reset of a thread that never named a device clears it as well. */
	seen.result = CUDA_ERROR_LAUNCH_FAILED;
	CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x2000, dim3_of(1, 1, 1),
	    dim3_of(1, 1, 1), NULL, 0, 0), cudaErrorLaunchFailure);
	seen.result = CUDA_SUCCESS;
	CHECK_EQ(cudaDeviceReset(), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	__cudaUnregisterFatBinary(handle);
	return (t_done("sticky"));
}

struct thread_launches {
	int device;
	int good;
};

static void *
launcher(void *argument)
{
	struct thread_launches *work = argument;
	int i;

	if (cudaSetDevice(work->device) != cudaSuccess)
		return (NULL);
	for (i = 0; i < 50; i++)
		if (cudaLaunchKernel((void *)(uintptr_t)0x2000,
		    dim3_of(1, 1, 1), dim3_of(1, 1, 1), NULL, 0, 0) != cudaSuccess)
			return (NULL);
	work->good = 1;
	return (NULL);
}

/* Threads launch the same kernel at once: the first launch of a device
 * loads the module, once, and no launch is lost. */
static int
threads_mode(int argc, char **argv)
{
	struct thread_launches work[8];
	pthread_t threads[8];
	void **handle;
	unsigned before;
	int i;

	(void)argc;
	(void)argv;
	cuda_fake_set_executor(executor, NULL);
	handle = register_vadd("_Z4vaddPKfS0_Pfi", "vadd");
	CHECK(handle != NULL);
	before = cuda_fake_launch_count();
	for (i = 0; i < 8; i++) {
		work[i].device = i % 2;
		work[i].good = 0;
		CHECK_EQ(pthread_create(&threads[i], NULL, launcher, &work[i]), 0);
	}
	for (i = 0; i < 8; i++) {
		CHECK_EQ(pthread_join(threads[i], NULL), 0);
		CHECK_EQ(work[i].good, 1);
	}
	CHECK_EQ(cuda_fake_launch_count() - before, 8 * 50);
	__cudaUnregisterFatBinary(handle);
	return (t_done("threads"));
}

/* The attributes of a kernel, its occupancy and the launch with attributes,
 * through the registration the compiler's code makes.  The fake device is a
 * GB206: compute capability 12.0, 36 multiprocessors, 1536 resident threads
 * and 24 resident blocks of each. */
#define SM_THREADS	1536
#define SM_COUNT	36
#define SHARED_OPTIN	(99 * 1024)
#define PTX_VERSION_TEST	80
#define BINARY_VERSION_GB206	120
/* The kernel without arguments, by its host stub. */
#define NOARGS_STUB ((void *)(uintptr_t)0x2000)

static void
kernel_attributes(void)
{
	struct cudaFuncAttributes attributes;
	void *noargs = NOARGS_STUB;

	/* What the kernel says about itself. */
	CHECK_EQ(cudaFuncGetAttributes(&attributes, noargs), cudaSuccess);
	CHECK_EQ(attributes.maxThreadsPerBlock, 1024);
	CHECK_EQ(attributes.sharedSizeBytes, 0);
	CHECK_EQ(attributes.numRegs, 0);
	CHECK_EQ(attributes.ptxVersion, PTX_VERSION_TEST);
	CHECK_EQ(attributes.binaryVersion, BINARY_VERSION_GB206);
	CHECK_EQ(attributes.maxDynamicSharedSizeBytes, 0);
	CHECK_EQ(attributes.preferredSharedMemoryCarveout, -1);
	CHECK_STR(attributes.name, "noargs");
	CHECK_EQ(cudaFuncGetAttributes(&attributes, (void *)(uintptr_t)0x1000),
	    cudaSuccess);
	CHECK_STR(attributes.name, "vadd");
	/* What the caller sets. */
	CHECK_EQ(cudaFuncSetAttribute(noargs,
	    cudaFuncAttributeMaxDynamicSharedMemorySize, 4096), cudaSuccess);
	CHECK_EQ(cudaFuncSetAttribute(noargs,
	    cudaFuncAttributePreferredSharedMemoryCarveout, 50), cudaSuccess);
	CHECK_EQ(cudaFuncGetAttributes(&attributes, noargs), cudaSuccess);
	CHECK_EQ(attributes.maxDynamicSharedSizeBytes, 4096);
	CHECK_EQ(attributes.preferredSharedMemoryCarveout, 50);
	CHECK_EQ(cudaFuncSetAttribute(noargs,
	    cudaFuncAttributeMaxDynamicSharedMemorySize, SHARED_OPTIN + 1),
	    cudaErrorInvalidValue);
	REASON_HAS("shared memory");
	CHECK_EQ(cudaFuncSetAttribute(noargs,
	    cudaFuncAttributePreferredSharedMemoryCarveout, 101),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaFuncSetAttribute(noargs, (enum cudaFuncAttribute)77, 1),
	    cudaErrorInvalidValue);
}

static void
kernel_occupancy(void)
{
	void *noargs = NOARGS_STUB;
	int blocks = -1, grid = -1, block = -1;

	/* The occupancy: the threads of the multiprocessor decide. */
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, noargs,
	    128, 0), cudaSuccess);
	CHECK_EQ(blocks, SM_THREADS / 128);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(&blocks,
	    noargs, 128, 0, 1), cudaSuccess);
	CHECK_EQ(blocks, SM_THREADS / 128);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(&blocks,
	    noargs, 128, 0, 2), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, noargs,
	    0, 0), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, noargs,
	    128, SHARED_OPTIN + 1), cudaSuccess);
	CHECK_EQ(blocks, 0);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSize(&grid, &block, noargs, 0),
	    cudaSuccess);
	CHECK_EQ(block, 768);
	CHECK_EQ(grid, 2 * SM_COUNT);
}

static void
kernel_launch_ex(void)
{
	cudaLaunchAttribute list[2];
	cudaLaunchConfig_t config;
	void *noargs = NOARGS_STUB;
	unsigned before;

	/* The launch with attributes. */
	memset(&config, 0, sizeof(config));
	config.gridDim = dim3_of(3, 2, 1);
	config.blockDim = dim3_of(8, 4, 2);
	config.dynamicSmemBytes = 128;
	config.attrs = list;
	config.numAttrs = 2;
	memset(list, 0, sizeof(list));
	list[0].id = cudaLaunchAttributePriority;
	list[0].val.priority = -1;
	list[1].id = cudaLaunchAttributeClusterDimension;
	list[1].val.clusterDim.x = 1;
	list[1].val.clusterDim.y = 1;
	list[1].val.clusterDim.z = 1;
	before = atomic_load(&seen.calls);
	CHECK_EQ(cudaLaunchKernelExC(&config, noargs, NULL), cudaSuccess);
	CHECK_EQ(atomic_load(&seen.calls), before + 1);
	CHECK_EQ(seen.grid[0], 3);
	CHECK_EQ(seen.block[2], 2);
	CHECK_EQ(seen.shared, 128);
	CHECK_STR(seen.entry, "noargs");
	list[1].val.clusterDim.x = 2;
	CHECK_EQ(cudaLaunchKernelExC(&config, noargs, NULL), cudaErrorNotSupported);
	REASON_HAS("cluster");
	CHECK_EQ(atomic_load(&seen.calls), before + 1);
	config.numAttrs = 3;
	config.attrs = NULL;
	CHECK_EQ(cudaLaunchKernelExC(&config, noargs, NULL), cudaErrorInvalidValue);
	config.attrs = list;
	config.numAttrs = 0;
	config.gridDim = dim3_of(0, 1, 1);
	CHECK_EQ(cudaLaunchKernelExC(&config, noargs, NULL),
	    cudaErrorInvalidConfiguration);
	config.gridDim = dim3_of(1, 1, 1);
	config.stream = (cudaStream_t)(uintptr_t)0x10;
	CHECK_EQ(cudaLaunchKernelExC(&config, noargs, NULL),
	    cudaErrorInvalidResourceHandle);
}

static int
kernel_mode(int argc, char **argv)
{
	void **handle;

	(void)argc;
	(void)argv;
	cuda_fake_set_executor(executor, NULL);
	handle = register_vadd("_Z4vaddPKfS0_Pfi", "vadd");
	CHECK(handle != NULL);
	kernel_attributes();
	kernel_occupancy();
	kernel_launch_ex();
	__cudaUnregisterFatBinary(handle);
	cuda_fake_set_executor(NULL, NULL);
	return (t_done("kernel"));
}

static int
usage(void)
{
	fprintf(stderr, "usage: launch_test vecadd|nonsticky|sticky|threads|kernel\n");
	return (2);
}

int
main(int argc, char **argv)
{
	if (argc < 2)
		return (usage());
	if (strcmp(argv[1], "vecadd") == 0)
		return (vecadd_mode(argc, argv));
	if (strcmp(argv[1], "nonsticky") == 0)
		return (nonsticky_mode(argc, argv));
	if (strcmp(argv[1], "sticky") == 0)
		return (sticky_mode(argc, argv));
	if (strcmp(argv[1], "threads") == 0)
		return (threads_mode(argc, argv));
	if (strcmp(argv[1], "kernel") == 0)
		return (kernel_mode(argc, argv));
	return (usage());
}
