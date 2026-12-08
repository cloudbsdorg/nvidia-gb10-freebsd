/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_devices.c - the_devices_and_the_refusals
 */
static int
devices_mode(int argc, char **argv)
{
	int count = 0;
	int device = 0;
	struct cudaDeviceProp properties;

	(void)argc;
	(void)argv;

	CHECK_EQ(cudaGetDeviceCount(&count), cudaSuccess);
	CHECK_EQ(count, 2);

	/* The first device is the default device of a thread. */
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 0);

	/* A device out of range is an invalid device. */
	CHECK_EQ(cudaSetDevice(-1), cudaErrorInvalidDevice);
	CHECK_EQ(cudaSetDevice(2), cudaErrorInvalidDevice);
	CHECK_EQ(cudaGetDeviceProperties(&properties, 2), cudaErrorInvalidDevice);

	/* The properties of the second device come from the driver. */
	memset(&properties, 0, sizeof(properties));
	CHECK_EQ(cudaGetDeviceProperties(&properties, 1), cudaSuccess);
	CHECK_STR(properties.name, "cuda-native fake GB10");
	CHECK_EQ(properties.totalGlobalMem, (size_t)128 * 1024 * 1024 * 1024);
	CHECK_EQ(properties.major, 12);
	CHECK_EQ(properties.minor, 1);
	CHECK_EQ(properties.multiProcessorCount, 48);
	CHECK_EQ(properties.integrated, 1);
	CHECK_EQ(properties.maxThreadsPerBlock, 1024);
	CHECK_EQ(properties.warpSize, 32);
	CHECK_EQ(properties.sharedMemPerBlock, (size_t)48 * 1024);
	CHECK_EQ(properties.pciBusID, 1);
	CHECK_EQ(properties.pciDeviceID, 0);
	CHECK_EQ(properties.pciDomainID, 15);

	/* The first device is the other profile. */
	memset(&properties, 0, sizeof(properties));
	CHECK_EQ(cudaGetDeviceProperties(&properties, 0), cudaSuccess);
	CHECK_STR(properties.name, "cuda-native fake GB206");
	CHECK_EQ(properties.major, 12);
	CHECK_EQ(properties.minor, 0);
	CHECK_EQ(properties.multiProcessorCount, 36);
	CHECK_EQ(properties.integrated, 0);

	/* Setting a device makes it the device of the thread. */
	CHECK_EQ(cudaSetDevice(1), cudaSuccess);
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 1);

	/* The reset releases the primary context of the device. */
	CHECK_EQ(cudaDeviceReset(), cudaSuccess);
	CHECK_EQ(cudaGetDevice(&device), cudaSuccess);
	CHECK_EQ(device, 0);

	return (t_done("devices"));
}

static int
not_supported_mode(int argc, char **argv)
{
	cudaStream_t stream = NULL;
	cudaEvent_t event = NULL;
	float elapsed = 0.0f;
	int blocks = 0;
	int grid = 0;
	struct cudaFuncAttributes attributes;

	(void)argc;
	(void)argv;

	/* Memory is wired to the driver: see the memory modes.  The
	 * asynchronous calls refuse every stream but the default one. */
	CHECK_EQ(cudaMemcpyAsync((void *)(uintptr_t)0x1000,
	    (void *)(uintptr_t)0x2000, 16, cudaMemcpyHostToDevice,
	    (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaMemsetAsync((void *)(uintptr_t)0x1000, 0, 16,
	    (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);

	/* The streams and the events. */
	CHECK_EQ(cudaStreamCreate(NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaStreamCreate(&stream), cudaErrorNotSupported);
	REASON_NAMES("cuStreamCreate");
	CHECK_EQ(cudaStreamCreateWithFlags(&stream, cudaStreamNonBlocking),
	    cudaErrorNotSupported);
	CHECK_EQ(cudaStreamSynchronize(0), cudaErrorNotSupported);
	REASON_NAMES("cuStreamSynchronize");
	CHECK_EQ(cudaStreamQuery(0), cudaErrorNotSupported);
	CHECK_EQ(cudaStreamDestroy(0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaStreamDestroy((void *)(uintptr_t)0x1000),
	    cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventCreate(NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaEventCreate(&event), cudaErrorNotSupported);
	REASON_NAMES("cuEventCreate");
	CHECK_EQ(cudaEventCreateWithFlags(&event, cudaEventDisableTiming),
	    cudaErrorNotSupported);
	CHECK_EQ(cudaEventRecord(0, 0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventSynchronize(0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventQuery(0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventDestroy(0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaEventElapsedTime(&elapsed, 0, 0), cudaErrorInvalidResourceHandle);
	CHECK_EQ(cudaDeviceSynchronize(), cudaSuccess);

	/* The kernels. */
	CHECK_EQ(cudaFuncGetAttributes(&attributes, NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaFuncGetAttributes(&attributes, (void *)(uintptr_t)0x1000),
	    cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaFuncSetAttribute((void *)(uintptr_t)0x1000,
	    cudaFuncAttributeMaxDynamicSharedMemorySize, 4096),
	    cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks,
	    (void *)(uintptr_t)0x1000, 32, 0), cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSize(&grid, &blocks,
	    (void *)(uintptr_t)0x1000, 0), cudaErrorInvalidDeviceFunction);

	/* A launch of a kernel the runtime never registered. */
	CHECK_EQ(cudaLaunchKernel(NULL, dim3_of(1, 1, 1), dim3_of(1, 1, 1), NULL, 0, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x1000, dim3_of(1, 1, 1), dim3_of(1, 1, 1),
	    NULL, 0, 0), cudaErrorInvalidDeviceFunction);
	REASON_NAMES("registered");
	CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x1000, dim3_of(1, 1, 1), dim3_of(1, 1, 1),
	    NULL, 0, (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);

	return (t_done("not-supported"));
}
