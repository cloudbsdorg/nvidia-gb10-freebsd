/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_launch.c - the_launch_path
 */
#define LAUNCH(stub, grid, block, shared, stream) \
	cudaLaunchKernel((void *)(uintptr_t)(stub), grid, block, args, shared, stream)

/* The launch path on the .so, against modules the fake provider loads. */
static int
launch_errors_mode(int argc, char **argv)
{
	static char fatbin[2048], elf_only[512], bad_ptx[512], other[2048];
	struct fatbin_wrapper wrapper, wrapper2, wrapper3, wrapper4;
	void **handle, **elf_handle, **bad_handle, **other_handle;
	void *a = NULL;
	int n = 4;
	void *args[4];
	dim3 one = dim3_of(1, 1, 1);
	dim3 four = dim3_of(4, 1, 1);

	(void)argc;
	(void)argv;

	make_fatbin(fatbin, sizeof(fatbin), "ptx", vadd_ptx);
	make_fatbin(elf_only, sizeof(elf_only), "elf", "ELFIMAGE");
	make_fatbin(bad_ptx, sizeof(bad_ptx), "ptx", "this is not ptx at all");
	make_fatbin(other, sizeof(other), "ptx", vadd_ptx);
	handle = register_module(&wrapper, fatbin, (void *)(uintptr_t)0x1000,
	    "_Z4vaddPfS_Pfi", "vadd");
	CHECK(handle != NULL);
	elf_handle = register_module(&wrapper2, elf_only,
	    (void *)(uintptr_t)0x2000, "elfkernel", "elfkernel");
	CHECK(elf_handle != NULL);
	bad_handle = register_module(&wrapper3, bad_ptx,
	    (void *)(uintptr_t)0x3000, "badkernel", "badkernel");
	CHECK(bad_handle != NULL);
	other_handle = register_module(&wrapper4, other,
	    (void *)(uintptr_t)0x4000, "nosuchentry", "nosuchentry");
	CHECK(other_handle != NULL);
	CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
	args[0] = &a;
	args[1] = &a;
	args[2] = &a;
	args[3] = &n;

	/* A launch through the registered kernel reaches the driver. */
	CHECK_EQ(LAUNCH(0x1000, one, four, 0, 0), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	CHECK_EQ(cudaDeviceSynchronize(), cudaSuccess);

	/* The fat binary holds no PTX: nothing the driver loads. */
	CHECK_EQ(LAUNCH(0x2000, one, four, 0, 0), cudaErrorNoKernelImageForDevice);
	REASON_NAMES("--cuda-include-ptx");
	LAST_IS(cudaErrorNoKernelImageForDevice);
	/* The PTX is not PTX. */
	CHECK_EQ(LAUNCH(0x3000, one, four, 0, 0), cudaErrorInvalidPtx);
	REASON_NAMES("module");
	LAST_IS(cudaErrorInvalidPtx);
	/* The module has no entry of the name the registration gave. */
	CHECK_EQ(LAUNCH(0x4000, one, four, 0, 0), cudaErrorSymbolNotFound);
	REASON_NAMES("function");
	LAST_IS(cudaErrorSymbolNotFound);
	/* A stub nobody registered. */
	FAILS(LAUNCH(0x5000, one, four, 0, 0), cudaErrorInvalidDeviceFunction);

	/* The launch configuration: every axis at zero, over its limit, the
	 * block over the threads of the device, the shared memory over any
	 * device. */
	FAILS(LAUNCH(0x1000, dim3_of(0, 1, 1), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(1, 0, 1), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(1, 1, 0), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(0, 1, 1), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1, 0, 1), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1, 1, 0), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(0x80000000u, 1, 1), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(1, 65536, 1), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, dim3_of(1, 1, 65536), four, 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1025, 1, 1), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1, 1025, 1), 0, 0), cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, dim3_of(1, 1, 65), 0, 0), cudaErrorInvalidConfiguration);
	CHECK_EQ(LAUNCH(0x1000, one, dim3_of(1024, 2, 1), 0, 0),
	    cudaErrorInvalidConfiguration);
	REASON_NAMES("threads");
	LAST_IS(cudaErrorInvalidConfiguration);
	FAILS(LAUNCH(0x1000, one, four, (size_t)1 << 40, 0), cudaErrorInvalidConfiguration);
	/* Shared memory the device cannot give is a lack of resources, not
	 * a bad configuration. */
	FAILS(LAUNCH(0x1000, one, four, 1u << 30, 0), cudaErrorLaunchOutOfResources);
	/* The kernel's own limit on the threads of a block (.maxntid). */
	FAILS(LAUNCH(0x1000, one, dim3_of(512, 1, 1), 0, 0), cudaErrorInvalidValue);
	/* A launch with the arguments missing: the kernel takes four. */
	FAILS(cudaLaunchKernel((void *)(uintptr_t)0x1000, one, four, NULL, 0, 0), cudaErrorInvalidValue);
	/* Only the default stream exists. */
	FAILS(LAUNCH(0x1000, one, four, 0, (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);

	/* None of these is sticky: the next launch is good. */
	CHECK_EQ(LAUNCH(0x1000, one, four, 0, 0), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	/* The fat binary goes: its kernel is no longer a kernel. */
	__cudaUnregisterFatBinary(handle);
	FAILS(LAUNCH(0x1000, one, four, 0, 0), cudaErrorInvalidDeviceFunction);
	__cudaUnregisterFatBinary(elf_handle);
	__cudaUnregisterFatBinary(bad_handle);
	__cudaUnregisterFatBinary(other_handle);
	CHECK_EQ(cudaFree(a), cudaSuccess);

	return (t_done("launch-errors"));
}
