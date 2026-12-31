/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <cuda.h>

#define CHECK(call) do { \
	CUresult error = (call); \
	const char *name = "unknown"; \
	cuGetErrorName(error, &name); \
	printf("%s: %s\n", #call, name); \
	if (error != CUDA_SUCCESS) { \
		printf("  reason: %s\n", cudaNativeFailureReason()); \
		return (1); \
	} \
} while (0)

static int
mapping(CUdevice dev)
{
	CUmemAllocationProp prop = { .type = CU_MEM_ALLOCATION_TYPE_PINNED,
	    .location = { .type = CU_MEM_LOCATION_TYPE_DEVICE, .id = dev } };
	CUmemAccessDesc access = { .location = prop.location,
	    .flags = CU_MEM_ACCESS_FLAGS_PROT_READWRITE };
	CUmemAllocationProp actual;
	CUmemGenericAllocationHandle original, held;
	CUdeviceptr addr;
	size_t page;
	unsigned sent = 1, received = 0;
	int vmm_supported = 0;

	CHECK(cuDeviceGetAttribute(&vmm_supported,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, dev));
	if (!vmm_supported)
		return (1);
	CHECK(cuMemGetAllocationGranularity(&page, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM));
	CHECK(cuMemAddressReserve(&addr, page, 0, 0, 0));
	CHECK(cuMemCreate(&original, page, &prop, 0));
	CHECK(cuMemMap(addr, page, 0, original, 0));
	CHECK(cuMemSetAccess(addr, page, &access, 1));
	CHECK(cuMemRetainAllocationHandle(&held, (void *)(uintptr_t)addr));
	CHECK(cuMemRelease(original));
	CHECK(cuMemGetAllocationPropertiesFromHandle(&actual, held));
	if (actual.location.id != dev || actual.type != prop.type)
		return (1);
	CHECK(cuMemcpyHtoD(addr, &sent, sizeof(sent)));
	CHECK(cuMemcpyDtoH(&received, addr, sizeof(received)));
	CHECK(cuMemUnmap(addr, page));
	CHECK(cuMemRelease(held));
	CHECK(cuMemAddressFree(addr, page));
	return (sent != received);
}

static int
transfers(CUstream stream)
{
	/* Two planes, each with a pair of rows of distinct words. */
	enum { WIDTH = 4, HEIGHT = 2, DEPTH = 2, WORDS = WIDTH * HEIGHT * DEPTH };
	uint32_t input[WORDS], *output;
	void *host;
	CUdeviceptr first, second, base, alias;
	size_t size;
	const size_t pitch = WIDTH * sizeof(*input);

	CHECK(cuMemHostAlloc(&host, sizeof(input), CU_MEMHOSTALLOC_DEVICEMAP));
	output = host;
	CHECK(cuMemHostGetDevicePointer(&alias, host, 0));
	if (alias == 0)
		return (1);
	CHECK(cuMemHostRegister(input, sizeof(input), 0));
	CHECK(cuMemAlloc(&first, sizeof(input)));
	CHECK(cuMemAlloc(&second, sizeof(input)));
	CHECK(cuMemGetAddressRange(&base, &size, first + 1));
	if (base != first || size != sizeof(input))
		return (1);
	for (unsigned i = 0; i < WORDS; i++)
		input[i] = i + 1;
	CHECK(cuMemcpyHtoDAsync(first, input, sizeof(input), stream));
	CHECK(cuMemcpyDtoDAsync(second, first, sizeof(input), stream));
	CHECK(cuMemcpyDtoHAsync(output, second, sizeof(input), stream));
	CHECK(cuStreamSynchronize(stream));
	if (memcmp(output, input, sizeof(input)) != 0)
		return (1);
	CHECK(cuMemsetD8Async(second, 1, sizeof(input), stream));
	CHECK(cuMemsetD16Async(second, 1, WORDS * (sizeof(*input) / sizeof(uint16_t)), stream));
	CHECK(cuMemsetD32Async(second, 0, WORDS, stream));
	CUDA_MEMCPY3D volume = {
	    .srcMemoryType = CU_MEMORYTYPE_DEVICE, .srcDevice = first,
	    .srcPitch = pitch, .srcHeight = HEIGHT,
	    .dstMemoryType = CU_MEMORYTYPE_DEVICE, .dstDevice = second,
	    .dstPitch = pitch, .dstHeight = HEIGHT,
	    .WidthInBytes = pitch, .Height = HEIGHT, .Depth = DEPTH };
	CHECK(cuMemcpy3DAsync(&volume, stream));
	memset(output, 0, sizeof(input));
	CUDA_MEMCPY2D flat = {
	    .srcMemoryType = CU_MEMORYTYPE_DEVICE, .srcDevice = second,
	    .srcPitch = pitch, .dstMemoryType = CU_MEMORYTYPE_HOST,
	    .dstHost = output, .dstPitch = pitch,
	    .WidthInBytes = pitch, .Height = HEIGHT * DEPTH };
	CHECK(cuMemcpy2DAsync(&flat, stream));
	CHECK(cuStreamSynchronize(stream));
	if (memcmp(input, output, sizeof(input)) != 0)
		return (1);
	CHECK(cuMemFree(second));
	CHECK(cuMemFree(first));
	CHECK(cuMemHostUnregister(input));
	CHECK(cuMemFreeHost(host));
	return (0);
}

int
main(void)
{
	CUdevice dev, matched;
	CUcontext ctx;
	CUstream first, second;
	CUevent event;
	char pci[sizeof("0000:00:00.0")];

	CHECK(cuInit(0));
	CHECK(cuDeviceGet(&dev, 0));
	CHECK(cuDeviceGetPCIBusId(pci, sizeof(pci), dev));
	CHECK(cuDeviceGetByPCIBusId(&matched, pci));
	if (matched != dev)
		return (1);
	CHECK(cuCtxCreate(&ctx, 0, dev));
	CHECK(cuStreamCreate(&first, CU_STREAM_DEFAULT));
	CHECK(cuStreamCreateWithPriority(&second, CU_STREAM_NON_BLOCKING, 0));
	CHECK(cuEventCreate(&event, CU_EVENT_DEFAULT));
	CHECK(cuEventRecord(event, first));
	CHECK(cuStreamWaitEvent(second, event, 0));
	CHECK(cuStreamSynchronize(second));
	CHECK(cuEventDestroy(event));
	int failed = transfers(second);
	failed |= mapping(dev);
	CHECK(cuStreamDestroy(second));
	CHECK(cuStreamDestroy(first));
	CHECK(cuCtxDestroy(ctx));
	return (failed);
}
