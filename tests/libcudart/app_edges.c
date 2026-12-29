/* SPDX-License-Identifier: BSD-2-Clause */
#include <sys/mman.h>
#include <sys/wait.h>
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cuda_runtime_api.h>
#include "cuda_internal.h"
#include "cuda_registry_internal.h"

/* Count even a registry entry that never became visible. Both the entry
 * and its backing block use calloc. Only trace the synchronous allocation. */
static int tracing, fail_backing;
static int blocks;

void *__real_calloc(size_t, size_t);
void __real_free(void *);

void *
__wrap_calloc(size_t count, size_t size)
{
	void *p;

	if (tracing && fail_backing && blocks == 1)
		return (NULL);
	p = __real_calloc(count, size);
	if (tracing && p != NULL)
		blocks++;
	return (p);
}

void
__wrap_free(void *p)
{
	if (tracing && p != NULL)
		blocks--;
	__real_free(p);
}

static void
names(void)
{
	const char *name, *text;

#define CHECK_TEXT(code, success, prefix) do { \
	name = text = NULL; \
	assert(prefix##GetErrorName(code, &name) == success); \
	assert(name && !strcmp(name, #code)); \
	assert(prefix##GetErrorString(code, &text) == success); \
	assert(text && *text && strcmp(text, name)); \
} while (0)
#define DRIVER(code) CHECK_TEXT(code, CUDA_SUCCESS, cu)
#define RUNTIME(code) do { \
	name = cudaGetErrorName(code); \
	assert(name && !strcmp(name, #code)); \
	text = cudaGetErrorString(code); \
	assert(text && *text && strcmp(text, name)); \
} while (0)
#include "errors.inc"
}

/* Single-threaded snapshot of the driver's live objects. */
static size_t
objects(void)
{
	size_t count = 0;

	for (cuda_allocation *a = registry.allocations; a; a = a->next)
		count++;
	return (count);
}

static size_t
available(void)
{
	size_t bytes, total;

	assert(cuMemGetInfo(&bytes, &total) == CUDA_SUCCESS);
	return (bytes);
}

static void
check_refusal(size_t remaining)
{
	tracing = 0;
	assert(blocks == 0);
	assert(objects() == 1 && available() == remaining);
}

static void
pressure(const char *mode)
{
	CUdeviceptr held, d;
	void *p;
	size_t capacity = available();
	size_t half = capacity / 2;

	assert(cuMemAlloc(&held, half) == CUDA_SUCCESS);
	assert(objects() == 1 && available() == half);
	tracing = 1;
	if (!strcmp(mode, "device")) {
		assert(cuMemAlloc(&d, half + 1) == CUDA_ERROR_OUT_OF_MEMORY);
		check_refusal(half);
		assert(cuMemAlloc(&d, half) == CUDA_SUCCESS);
		assert(d >= held + half);
		assert(cuMemFree(d) == CUDA_SUCCESS);
	} else if (!strcmp(mode, "host")) {
		assert(cuMemAllocHost(&p, half + 1) == CUDA_ERROR_OUT_OF_MEMORY);
		check_refusal(half);
		assert(cuMemAllocHost(&p, half) == CUDA_SUCCESS);
		assert(cuMemFreeHost(p) == CUDA_SUCCESS);
	} else {
		int host = !strcmp(mode, "pinned");
		cudaError_t (*allocate)(void **, size_t) = host ? cudaMallocHost : cudaMalloc;
		cudaError_t (*release)(void *) = host ? cudaFreeHost : cudaFree;

		assert(allocate(&p, half + 1) == cudaErrorMemoryAllocation);
		check_refusal(half);
		assert(allocate(&p, half) == cudaSuccess);
		assert(release(p) == cudaSuccess);
	}
	/* Fail after reserving capacity, before publishing the block. */
	tracing = fail_backing = 1;
	assert(cuMemAlloc(&d, half) == CUDA_ERROR_OUT_OF_MEMORY);
	check_refusal(half);
	fail_backing = 0;
	assert(cuMemAlloc(&d, half) == CUDA_SUCCESS);
	assert(d >= held + half);
	assert(cuMemFree(d) == CUDA_SUCCESS);
	assert(cuMemFree(held) == CUDA_SUCCESS);
	assert(objects() == 0 && available() == capacity);
}

/* Fill one device across contexts. The virtual memory entry points resolve
 * on the fake device, and the full device refuses a request with
 * CUDA_ERROR_OUT_OF_MEMORY instead of crashing the application. */
static void
full_device(void)
{
	static const char *const symbols[] = {
		"cuMemCreate", "cuMemAddressReserve", "cuMemMap", "cuMemSetAccess"
	};
	CUcontext first, other;
	CUdeviceptr d, next;
	size_t capacity = available();

	assert(cuCtxGetCurrent(&first) == CUDA_SUCCESS);
	assert(cuMemAlloc(&d, capacity) == CUDA_SUCCESS);
	assert(cuCtxCreate(&other, 0, 0) == CUDA_SUCCESS);
	assert(available() == 0 && objects() == 1);
	assert(cuMemAlloc(&next, 1) == CUDA_ERROR_OUT_OF_MEMORY);
	for (size_t i = 0; i < sizeof(symbols) / sizeof(*symbols); i++) {
		CUdriverProcAddressQueryResult status;
		void *function = NULL;

		assert(cuGetProcAddress_v2(symbols[i], &function, CUDA_VERSION,
		    0, &status) == CUDA_SUCCESS);
		assert(status == CU_GET_PROC_ADDRESS_SUCCESS && function != NULL);
	}
	assert(available() == 0 && objects() == 1);
	assert(cuCtxDestroy(other) == CUDA_SUCCESS);
	assert(cuCtxSetCurrent(first) == CUDA_SUCCESS);
	assert(cuMemFree(d) == CUDA_SUCCESS);
	assert(cuMemAlloc(&next, 1) == CUDA_SUCCESS);
	assert(cuMemFree(next) == CUDA_SUCCESS);
	assert(available() == capacity && objects() == 0);
}

static void
attributes(int pageable)
{
	int value;
	CUdevice_attribute attrs[] = {
		CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED,
		CU_DEVICE_ATTRIBUTE_PAGEABLE_MEMORY_ACCESS,
		CU_DEVICE_ATTRIBUTE_PAGEABLE_MEMORY_ACCESS_USES_HOST_PAGE_TABLES
	};

	for (size_t i = 0; i < sizeof(attrs) / sizeof(*attrs); i++) {
		value = -1;
		assert(cuDeviceGetAttribute(&value, attrs[i], 0) == CUDA_SUCCESS);
		assert(value == (i == 0 ? 1 : pageable));
	}
}

static void
pointers(void)
{
	struct cudaPointerAttributes a;
	void *p = malloc(1);

	assert(p && cudaPointerGetAttributes(&a, p) == cudaSuccess);
	assert(a.type == cudaMemoryTypeUnregistered && a.hostPointer == p);
	assert(!a.devicePointer);
	free(p);
	assert(cudaMalloc(&p, 2) == cudaSuccess);
	assert(cudaPointerGetAttributes(&a, (char *)p + 1) == cudaSuccess);
	assert(a.type == cudaMemoryTypeDevice && a.device == 0);
	assert(a.devicePointer == (char *)p + 1 && !a.hostPointer);
	assert(cudaFree(p) == cudaSuccess);
	assert(cudaMallocHost(&p, 1) == cudaSuccess);
	assert(cudaPointerGetAttributes(&a, p) == cudaSuccess);
	assert(a.type == cudaMemoryTypeHost && a.hostPointer == p);
	assert(cudaFreeHost(p) == cudaSuccess);
}

/* A fake kernel reads its argument through the device address space. */
static CUresult
read_byte(const cuda_launch_request *r, void *stop)
{
	CUdeviceptr ptr;
	unsigned char byte;

	assert(r->param_bytes == sizeof(ptr));
	memcpy(&ptr, r->params, sizeof(ptr));
	if (stop != NULL)
		assert(raise(SIGSTOP) == 0);
	return (cuMemcpyDtoH(&byte, ptr, sizeof(byte)));
}

static CUfunction
load_reader(CUmodule *module)
{
	static const char ptx[] = ".version 8.0\n.target sm_120\n.address_size 64\n"
	    ".visible .entry reader(.param .u64 address) { ret; }\n";
	CUfunction f;

	assert(cuModuleLoadData(module, ptx) == CUDA_SUCCESS);
	assert(cuModuleGetFunction(&f, *module, "reader") == CUDA_SUCCESS);
	return (f);
}

static CUresult
launch(CUfunction f, CUdeviceptr address)
{
	void *args[] = { &address };

	return (cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL));
}

/* The host-page-table executor can load directly from this process.
 * Only dereference the two test inputs, never an arbitrary launch value. */
struct inputs {
	unsigned char *heap, *map;
	unsigned char observed;
};

static CUresult
host_read(const cuda_launch_request *r, void *user)
{
	struct inputs *inputs = user;
	unsigned char *address;

	assert(r->param_bytes == sizeof(address));
	memcpy(&address, r->params, sizeof(address));
	if (address != inputs->heap && address != inputs->map)
		return (CUDA_ERROR_INVALID_VALUE);
	inputs->observed = *address;
	return (CUDA_SUCCESS);
}

static void
host_pages(CUfunction f, void *heap, void *map)
{
	struct inputs inputs = { heap, map, 0 };

	*inputs.heap = 'h';
	*inputs.map = 'm';
	cuda_fake_set_host_executor(host_read, &inputs);
	attributes(1);
	assert(launch(f, (uintptr_t)heap) == CUDA_SUCCESS);
	assert(inputs.observed == *inputs.heap);
	assert(launch(f, (uintptr_t)map) == CUDA_SUCCESS);
	assert(inputs.observed == *inputs.map);
	cuda_fake_set_executor(NULL, NULL);
	attributes(0);
}

static void
pageable(void)
{
	CUmodule module;
	CUfunction f = load_reader(&module);
	void *heap = malloc(1);
	void *map = mmap(NULL, 1, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	CUdeviceptr device;

	assert(heap && map != MAP_FAILED);
	attributes(0);
	cuda_fake_set_executor(read_byte, NULL);
	assert(launch(f, (uintptr_t)heap) == CUDA_ERROR_INVALID_VALUE);
	assert(launch(f, (uintptr_t)map) == CUDA_ERROR_INVALID_VALUE);
	assert(cuMemAlloc(&device, 1) == CUDA_SUCCESS);
	assert(launch(f, device) == CUDA_SUCCESS);
	assert(cuda_fake_launch_count() == 3);
	assert(cuMemFree(device) == CUDA_SUCCESS);
	host_pages(f, heap, map);
	assert(cuModuleUnload(module) == CUDA_SUCCESS);
	assert(munmap(map, 1) == 0);
	free(heap);
}

static void
worker(int victim)
{
	CUmodule module;
	CUdeviceptr d;
	CUfunction f;
	void *p;
	size_t capacity;

	assert(cudaSetDevice(0) == cudaSuccess);
	assert(objects() == 0);
	capacity = available();
	f = load_reader(&module);
	assert(cuMemAllocHost(&p, capacity / 2) == CUDA_SUCCESS);
	assert(cuMemAlloc(&d, capacity / 2) == CUDA_SUCCESS);
	assert(objects() == 2 && available() == 0);
	cuda_fake_set_executor(read_byte, victim ? p : NULL);
	assert(launch(f, d) == CUDA_SUCCESS);
	assert(cuModuleUnload(module) == CUDA_SUCCESS);
	assert(cudaDeviceReset() == cudaSuccess);
	assert(objects() == 0);
	_exit(0);
}

static void
death(void)
{
	int status;
	pid_t child = fork();

	assert(child >= 0);
	if (!child)
		worker(1);
	assert(waitpid(child, &status, WUNTRACED) == child);
	assert(WIFSTOPPED(status) && WSTOPSIG(status) == SIGSTOP);
	assert(kill(child, SIGKILL) == 0);
	assert(waitpid(child, &status, 0) == child);
	assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
	child = fork();
	assert(child >= 0);
	if (!child)
		worker(0);
	assert(waitpid(child, &status, 0) == child);
	assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

int
main(int argc, char **argv)
{
	assert(argc == 2);
	if (!strcmp(argv[1], "death")) {
		death();
		return (0);
	}
	assert(cudaSetDevice(0) == cudaSuccess);
	if (!strcmp(argv[1], "names"))
		names();
	else if (!strcmp(argv[1], "full"))
		full_device();
	else if (!strcmp(argv[1], "attributes"))
		attributes(0);
	else if (!strcmp(argv[1], "pageable"))
		pageable();
	else if (!strcmp(argv[1], "pointers"))
		pointers();
	else
		pressure(argv[1]);
	return (0);
}
