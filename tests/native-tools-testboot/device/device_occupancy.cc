/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Variable shared-memory occupancy using the public C++ Runtime API.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <cuda_native/runtime/templates.h>

#include "device_target.h"

#include <cassert>
#define CHECK(x) assert(x)
#define CHECK_EQ(x, y) assert((x) == (y))

namespace {

enum { KernelLimit = 256, SharedBytesPerThread = 16 };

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

} // namespace

int
main()
{
	device_requires("device_occupancy", DEVICE_BASE_SM, "the text is written for the targets of the chip tables from sm_75 up");
	static char container[FatbinBufferBytes];
	static const char header[] =
	    "CUDA-NATIVE-STUB-FATBIN 1\n"
	    "member kind=ptx sm=%d size=%zu sha256="
	    "0000000000000000000000000000000000000000000000000000000000000000\n"
	    "---\n%s";
	/* the module is built for the target of the card, and the member says which */
	char target[DEVICE_TARGET_TEXT];
	const char *loaded = device_ptx_text(ptx, target, sizeof(target));

	if (loaded == nullptr)
		return (1);
	int length = snprintf(container, sizeof(container), header, device_target_sm(), strlen(loaded), loaded);
	CHECK(length > 0 && static_cast<size_t>(length) < sizeof(container));
	if (length <= 0 || static_cast<size_t>(length) >= sizeof(container))
		return (1);

	FatbinWrapper wrapper = { FatbinMagic, FatbinVersion, container, nullptr };
	void **handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != nullptr);
	if (handle == nullptr)
		return (1);
	CHECK_EQ(__cudaRegisterFunction(handle,
	    reinterpret_cast<const void *>(kernel_stub),
	    "occupancy_kernel", "occupancy_kernel", KernelLimit, nullptr, nullptr,
	    nullptr, nullptr, nullptr), 0);

	int grid = 0, block = 0;
	auto shared = [](int n) { return static_cast<size_t>(n) * SharedBytesPerThread; };
	CHECK_EQ(cudaOccupancyMaxPotentialBlockSizeVariableSMem(&grid, &block,
	    kernel_stub, shared), cudaSuccess);
	CHECK(grid > 0 && block > 0 && block <= KernelLimit);
	__cudaUnregisterFatBinary(handle);
	return (0);
}
