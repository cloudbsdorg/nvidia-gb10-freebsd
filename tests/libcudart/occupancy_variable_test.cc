/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Variable shared-memory occupancy using the public C++ Runtime API.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <cuda_native/runtime/templates.h>

#include "../libcuda/t.h"

namespace {

/* GB206 profile occupancy values and the PTX kernel's launch bound. */
enum {
	Multiprocessors = 36,
	ResidentWarps = 48,
	ResidentBlocks = 24,
	KernelLimit = 256,
	WarpThreads = 32,
	SharedMemoryCutoff = 3 * WarpThreads,
	PartialWarpLimit = 2 * WarpThreads + 1,
	SubwarpLimit = WarpThreads / 2,
	SharedBytesPerThread = 16,
	Unwritten = -1,
};

/* Host wrapper of the native test fat binary. */
enum { FatbinMagic = 0x466243b1, FatbinVersion = 1, FatbinBufferBytes = 512 };
static const char ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    ".visible .entry occupancy_kernel()\n"
    ".maxntid 256, 1, 1\n"
    "{\n\tret;\n}\n";

struct FatbinWrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

void
kernel_stub()
{
}

void
unregistered_stub()
{
}

size_t
no_shared_memory(int)
{
	return (0);
}

void
check_valid()
{
	int cutoff = SharedMemoryCutoff;
	int largest = 0, called = 0;
	auto shared = [cutoff, &largest, &called](int candidate) -> size_t {
		if (candidate > largest)
			largest = candidate;
		called++;
		return (candidate <= cutoff ?
		    static_cast<size_t>(candidate) * SharedBytesPerThread : SIZE_MAX);
	};
	int grid = Unwritten, block = Unwritten;

	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    kernel_stub, shared), cudaSuccess);
	CHECK_EQ(largest, KernelLimit);
	CHECK(called > 1);
	CHECK_EQ(block, SharedMemoryCutoff);
	CHECK_EQ(grid, ResidentWarps / (SharedMemoryCutoff / WarpThreads) *
	    Multiprocessors);

	largest = 0;
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    kernel_stub, shared, PartialWarpLimit), cudaSuccess);
	CHECK_EQ(largest, PartialWarpLimit);
	/* 65 and 64 threads both fill 48 resident warps. The 65-thread
	 * candidate needs 16 blocks and the 64-thread candidate needs 24. */
	CHECK_EQ(block, PartialWarpLimit);
	CHECK_EQ(grid, ResidentWarps / ((PartialWarpLimit + WarpThreads - 1) /
	    WarpThreads) * Multiprocessors);

	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    kernel_stub, no_shared_memory, SubwarpLimit), cudaSuccess);
	CHECK_EQ(block, SubwarpLimit);
	CHECK_EQ(grid, ResidentBlocks * Multiprocessors);

	auto oversized = [](int) -> size_t { return (SIZE_MAX); };
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    kernel_stub, oversized), cudaSuccess);
	CHECK_EQ(grid, 0);
	CHECK_EQ(block, 0);
}

void
check_invalid()
{
	size_t (*absent)(int) = nullptr;
	void (*absent_kernel)() = nullptr;
	int grid = Unwritten, block = Unwritten, calls = 0;
	auto shared = [&calls](int) -> size_t { calls++; return (0); };

	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(nullptr, &block,
	    kernel_stub, shared), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, nullptr,
	    kernel_stub, shared), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    kernel_stub, shared, Unwritten), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    absent_kernel, shared), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    kernel_stub, absent), cudaErrorInvalidValue);
	CHECK_EQ(cudaNativeRuntimeOccupancyVariableSMem(&grid, &block,
	    reinterpret_cast<const void *>(kernel_stub), nullptr, nullptr, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaPeekAtLastError(), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    unregistered_stub, shared), cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidDeviceFunction);
	CHECK_EQ(grid, Unwritten);
	CHECK_EQ(block, Unwritten);
	CHECK_EQ(calls, 0);
}

void
check_fixed_flags()
{
	enum { UnknownOccupancyFlag = 1U << 1 };
	void (*absent_kernel)() = nullptr;
	int grid = Unwritten, block = Unwritten, active = Unwritten;

	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeWithFlags(&grid, &block,
	    kernel_stub, 0, SharedMemoryCutoff,
	    cudaOccupancyDisableCachingOverride), cudaSuccess);
	CHECK_EQ(block, SharedMemoryCutoff);
	CHECK_EQ(cudaOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(
	    &active, reinterpret_cast<const void *>(kernel_stub), block, 0,
	    cudaOccupancyDisableCachingOverride), cudaSuccess);
	CHECK_EQ(active, ResidentWarps / (SharedMemoryCutoff / WarpThreads));
	CHECK_EQ(grid, active * Multiprocessors);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSize(&grid, &block, kernel_stub,
	    0, SharedMemoryCutoff), cudaSuccess);
	CHECK_EQ(block, SharedMemoryCutoff);
	CHECK_EQ(grid, active * Multiprocessors);

	grid = Unwritten;
	block = Unwritten;
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeWithFlags(nullptr, &block,
	    kernel_stub), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeWithFlags(&grid, nullptr,
	    kernel_stub), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeWithFlags(&grid, &block,
	    kernel_stub, 0, Unwritten), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeWithFlags(&grid, &block,
	    kernel_stub, 0, 0, UnknownOccupancyFlag), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeWithFlags(&grid, &block,
	    absent_kernel), cudaErrorInvalidValue);
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeWithFlags(&grid, &block,
	    unregistered_stub), cudaErrorInvalidDeviceFunction);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidDeviceFunction);
	CHECK_EQ(grid, Unwritten);
	CHECK_EQ(block, Unwritten);
}

void
check_driver_without_flags()
{
	int grid = Unwritten, block = Unwritten;

	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeWithFlags(&grid, &block,
	    kernel_stub, 0, SharedMemoryCutoff,
	    cudaOccupancyDisableCachingOverride), cudaErrorNotSupported);
	CHECK_EQ(cudaGetLastError(), cudaErrorNotSupported);
	CHECK_EQ(grid, Unwritten);
	CHECK_EQ(block, Unwritten);

	CHECK_EQ(cudaOccupancyMaxPotentialBlockSize(&grid, &block, kernel_stub,
	    0, SharedMemoryCutoff), cudaSuccess);
	CHECK_EQ(block, SharedMemoryCutoff);
	CHECK_EQ(grid, ResidentWarps / (SharedMemoryCutoff / WarpThreads) *
	    Multiprocessors);
}

} // namespace

int
main(int argc, char **argv)
{
	static char container[FatbinBufferBytes];
	static const char header[] =
	    "CUDA-NATIVE-STUB-FATBIN 1\n"
	    "member kind=ptx sm=120 size=%zu sha256="
	    "0000000000000000000000000000000000000000000000000000000000000000\n"
	    "---\n%s";
	int length = snprintf(container, sizeof(container), header,
	    sizeof(ptx) - 1, ptx);
	CHECK(length > 0 && static_cast<size_t>(length) < sizeof(container));
	if (length <= 0 || static_cast<size_t>(length) >= sizeof(container))
		return (t_done("variable shared memory occupancy"));

	FatbinWrapper wrapper = { FatbinMagic, FatbinVersion, container, nullptr };
	void **handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != nullptr);
	if (handle == nullptr)
		return (t_done("variable shared memory occupancy"));
	CHECK_EQ(__cudaRegisterFunction(handle,
	    reinterpret_cast<const void *>(kernel_stub),
	    "occupancy_kernel", "occupancy_kernel", KernelLimit, nullptr, nullptr,
	    nullptr, nullptr, nullptr), 0);

	if (argc == 2 && strcmp(argv[1], "driver-without-flags") == 0)
		check_driver_without_flags();
	else {
		check_valid();
		check_invalid();
		check_fixed_flags();
	}
	__cudaUnregisterFatBinary(handle);
	return (t_done("variable shared memory occupancy"));
}
