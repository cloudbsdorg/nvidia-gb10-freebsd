/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_scripted_test.c - the native provider of libcuda against the
 * scripted kernel of libnvrm.  No driver, no hardware: the scripted kernel
 * (tests/libnvrm/scripted_rm.h and scripted_mem.h) answers the escapes of
 * the resource manager, and the provider of libcuda talks to libnvrm the
 * way it talks to the driver.
 *
 * The provider is bound to the copy of libnvrm that is compiled into this
 * program, so the scripted kernel is the one the provider reaches.
 */
#include <sys/param.h>
#include <sys/capsicum.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvtypes.h>
#include <nvstatus.h>
#include <nvmisc.h>
#include <nvos.h>
#include <nvgputypes.h>
#include <nv-ioctl.h>
#include <nv_escape.h>
#include <alloc/alloc_channel.h>
#include <nv-unix-nvos-params-wrappers.h>
#include <class/cl0000.h>
#include <class/cl003e.h>
#include <class/cl0040.h>
#include <class/cl0070.h>
#include <class/cl0071.h>
#include <class/cl0080.h>
#include <class/cl2080_notification.h>
#include <class/cl2080.h>
#include <class/cl50a0.h>
#include <class/cl90f1.h>
#include <ctrl/ctrl0000/ctrl0000client.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl0000/ctrl0000unix.h>
#include <ctrl/ctrl0041.h>
#include <ctrl/ctrl0080/ctrl0080gpu.h>
#include <ctrl/ctrl2080/ctrl2080bios.h>
#include <ctrl/ctrl2080/ctrl2080bus.h>
#include <ctrl/ctrl2080/ctrl2080fb.h>
#include <ctrl/ctrl2080/ctrl2080gpu.h>
#include <ctrl/ctrl2080/ctrl2080gr.h>
#include <ctrl/ctrl2080/ctrl2080gsp.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>
#include <ctrl/ctrlc36f.h>
#include <ctrl/ctrla06c.h>

#include <nvrm/nvrm.h>

#include <cuda.h>

#include "nvrm_rm_priv.h"	/* the escapes of the scripted kernel */
#include "nvrm_rm_sys.h"	/* the seam of the scripted kernel */
#include "cuda_nvrm.h"		/* the calls the provider makes */
#include "cuda_nvrm_sem.h"	/* the semaphore calls of the events */
#include "t.h"

#include "scripted_rm.h"
#include "scripted_mem.h"
#include "nvrm_scripted_attributes.h"
#include "nvrm_scripted_heap.h"

enum pci_report_mode {
	PCI_REPORT_NATIVE,
	PCI_REPORT_MISSING_FUNCTION,
	PCI_REPORT_UNREPRESENTABLE_FUNCTION,
};

static enum pci_report_mode pci_report;

static const nvrm_device_info *
pci_device_info(const nvrm_device *device)
{
	static nvrm_device_info changed;
	const nvrm_device_info *info = nvrm_device_info_get(device);

	if (info == NULL || pci_report == PCI_REPORT_NATIVE)
		return (info);
	changed = *info;
	if (pci_report == PCI_REPORT_MISSING_FUNCTION)
		changed.pci_function.reason = NVRM_R_OS_NOT_REPORTED;
	else
		changed.pci_function.value = UINT64_MAX;
	return (&changed);
}

/* The calls of the copy of libnvrm that is compiled into this program. */
static const cuda_nvrm_api api = {
	.enumerate = nvrm_enumerate,
	.close = nvrm_close,
	.device_count = nvrm_device_count,
	.device_get = nvrm_device_get,
	.device_info_get = pci_device_info,
	.device_memory_info = nvrm_device_memory_info,
	.client_open = nvrm_client_open,
	.client_close = nvrm_client_close,
	.client_errmsg = nvrm_client_errmsg,
	.va_reserve = nvrm_va_reserve,
	.va_release = nvrm_va_release,
	.mem_alloc = nvrm_mem_alloc,
	.mem_free = nvrm_mem_free,
	.mem_info_get = nvrm_mem_info_get,
	.mem_map_gpu = nvrm_mem_map_gpu,
	.mem_unmap_gpu = nvrm_mem_unmap_gpu,
	.mem_map_cpu = nvrm_mem_map_cpu,
	.mem_unmap_cpu = nvrm_mem_unmap_cpu,
	.mem_read = nvrm_mem_read,
	.mem_write = nvrm_mem_write,
	.cap_name = nvrm_cap_name,
	.library_version = nvrm_library_version
};

/* The semaphore calls of the same copy: the events of the provider are
 * slots of its pool. */
static const cuda_nvrm_sem_api sem_api = {
	.pool_create = nvrm_sem_pool_create,
	.pool_destroy = nvrm_sem_pool_destroy,
	.pool_alloc = nvrm_sem_pool_alloc,
	.pool_free = nvrm_sem_pool_free,
	.pool_read = nvrm_sem_pool_read,
	.wait = nvrm_sem_wait,
	.signal = nvrm_sem_signal
};

/* The size of the video memory the scripted kernel reports: 16 GiB. */
#define SCRIPTED_VRAM_BYTES (16ULL * 1024 * 1024 * 1024)
/* The UUID the scripted kernel reports: GPU-11111111-2222-4333-8444-... */
static const unsigned char scripted_uuid[16] = {
	0x11, 0x11, 0x11, 0x11, 0x22, 0x22, 0x43, 0x33,
	0x84, 0x44, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55
};
/* The number of streaming multiprocessors the scripted kernel reports:
 * three GPCs of six TPCs of two multiprocessors. */
#define SCRIPTED_SM_COUNT 36

static void
check_devices(void)
{
	CUdevice device = -1;
	CUuuid uuid;
	char name[128];
	size_t bytes = 0;
	int count = -1, value = 0;

	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, 1);
	CHECK_EQ(cuDeviceGet(&device, 0), CUDA_SUCCESS);
	/* Scripted card at slot zero, with a nonzero PCI function. */
	CHECK_EQ(cuDeviceGetPCIBusId(name, sizeof(name), device), CUDA_SUCCESS);
	CHECK_STR(name, "0000:0d:00.3");
	CHECK_EQ(cuDeviceGetByPCIBusId(&device, "0000:0d:00.3"), CUDA_SUCCESS);
	CHECK_EQ(device, 0);
	CHECK_EQ(cuDeviceGetAttribute(&value, CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID,
	    device), CUDA_SUCCESS);
	CHECK_EQ(value, 0);
	/* Use the generation when the RM cannot report a device name. */
	CHECK_EQ(cuDeviceGetName(name, sizeof(name), device), CUDA_SUCCESS);
	CHECK_STR(name, "NVIDIA GB20x");
	/* The video memory is the one the resource manager reported. */
	CHECK_EQ(cuDeviceTotalMem(&bytes, device), CUDA_SUCCESS);
	CHECK_EQ(bytes, SCRIPTED_VRAM_BYTES);
	/* The UUID is the one the resource manager reported. */
	CHECK_EQ(cuDeviceGetUuid(&uuid, device), CUDA_SUCCESS);
	CHECK_EQ(memcmp(uuid.bytes, scripted_uuid, sizeof(scripted_uuid)), 0);
	/* The number of multiprocessors is the one the resource manager
	 * reported. */
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, device), CUDA_SUCCESS);
	CHECK_EQ(value, SCRIPTED_SM_COUNT);
	check_device_attributes(&api, device);
}

/* The scripted bus driver reports function three at domain zero, decimal
 * bus thirteen and slot zero (the default reset_all() fixture). */
static void
check_pci_location(void)
{
	static const char expected[] = "0000:0d:00.3";
	CUdevice device = -1, matched = -1;
	char pci_id[sizeof(expected)] = { 0 };

	CHECK_EQ(cuDeviceGet(&device, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetPCIBusId(pci_id, sizeof(pci_id), device),
	    CUDA_SUCCESS);
	CHECK_EQ(memcmp(pci_id, expected, sizeof(expected)), 0);
	CHECK_EQ(cuDeviceGetByPCIBusId(&matched, expected), CUDA_SUCCESS);
	CHECK_EQ(matched, device);

	pci_report = PCI_REPORT_MISSING_FUNCTION;
	CHECK_EQ(cuDeviceGetPCIBusId(pci_id, sizeof(pci_id), device),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuDeviceGetByPCIBusId(&matched, expected),
	    CUDA_ERROR_NOT_SUPPORTED);

	pci_report = PCI_REPORT_UNREPRESENTABLE_FUNCTION;
	CHECK_EQ(cuDeviceGetPCIBusId(pci_id, sizeof(pci_id), device),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuDeviceGetByPCIBusId(&matched, expected),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(memcmp(pci_id, expected, sizeof(expected)), 0);

	pci_report = PCI_REPORT_NATIVE;
}

static void
check_memory(void)
{
	CUcontext context = NULL;
	CUdevice device = -1;
	CUdeviceptr pointer = 0;
	unsigned char pattern[4096], readback[4096];
	size_t free_bytes = 0, total_bytes = 0;
	size_t i;

	CHECK_EQ(cuDeviceGet(&device, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, device),
	    CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(context), CUDA_SUCCESS);
	/* The allocation: video memory of the device of the context. */
	CHECK_EQ(cuMemAlloc(&pointer, 1024 * 1024), CUDA_SUCCESS);
	CHECK(pointer != 0);
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_SUCCESS);
	CHECK_EQ(total_bytes, SCRIPTED_VRAM_BYTES);
	CHECK_EQ(free_bytes, K.vram_free * BYTES_PER_KIB);
	check_memory_heap(&api);
	/* The copy in and the copy out. */
	for (i = 0; i < sizeof(pattern); i++)
		pattern[i] = (unsigned char)(i * 7 + 3);
	CHECK_EQ(cuMemcpyHtoD(pointer, pattern, sizeof(pattern)), CUDA_SUCCESS);
	memset(readback, 0, sizeof(readback));
	CHECK_EQ(cuMemcpyDtoH(readback, pointer, sizeof(readback)),
	    CUDA_SUCCESS);
	CHECK_EQ(memcmp(pattern, readback, sizeof(pattern)), 0);
	/* The fills. */
	CHECK_EQ(cuMemsetD8(pointer, 0x5A, sizeof(pattern)), CUDA_SUCCESS);
	memset(readback, 0, sizeof(readback));
	CHECK_EQ(cuMemcpyDtoH(readback, pointer, sizeof(readback)),
	    CUDA_SUCCESS);
	for (i = 0; i < sizeof(pattern); i++)
		CHECK_EQ(readback[i], 0x5A);
	/* The free, and the context that goes with it. */
	CHECK_EQ(cuMemFree(pointer), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(pointer), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxDestroy(context), CUDA_SUCCESS);
}

/* The bytes of one test copy, and the seed of its pattern. */
#define VMM_PAGE 4096
#define VMM_SEED 5

/* Write a pattern into device memory and read it back, by the synchronous
 * copies, and say whether it came back whole. */
static int
roundtrip(CUdeviceptr at, unsigned char seed)
{
	unsigned char pattern[VMM_PAGE], readback[VMM_PAGE];
	size_t i;

	for (i = 0; i < sizeof(pattern); i++)
		pattern[i] = (unsigned char)(i * seed + 1);
	memset(readback, 0, sizeof(readback));
	if (cuMemcpyHtoD(at, pattern, sizeof(pattern)) != CUDA_SUCCESS ||
	    cuMemcpyDtoH(readback, at, sizeof(readback)) != CUDA_SUCCESS)
		return (0);
	return (memcmp(pattern, readback, sizeof(pattern)) == 0);
}

/* Does device memory hold the bytes wanted?  Read through the library. */
static int
holds(CUdeviceptr at, const unsigned char *want, size_t bytes)
{
	unsigned char readback[VMM_PAGE];

	if (bytes > sizeof(readback) ||
	    cuMemcpyDtoH(readback, at, bytes) != CUDA_SUCCESS)
		return (0);
	return (memcmp(want, readback, bytes) == 0);
}

/* Does device memory hold one byte value throughout? */
static int
holds_byte(CUdeviceptr at, unsigned char byte, size_t bytes)
{
	unsigned char want[VMM_PAGE];

	if (bytes > sizeof(want))
		return (0);
	memset(want, byte, bytes);
	return (holds(at, want, bytes));
}

/* The sizes of the virtual memory test: two granules, and the pattern. */
#define VMM_GRANULES 2
#define VMM_PATTERN 0x6C
#define VMM_WORDS 16

/* A mapping of video memory the CPU never mapped is read and written by the
 * copies of the library like any allocation: every copy and fill entry
 * point, the synchronous and the asynchronous, reaches it by its address. */
static void
check_vmm_copies(void)
{
	CUcontext context = NULL;
	CUdevice device = -1;
	CUmemAllocationProp prop;
	CUmemAccessDesc desc;
	CUmemGenericAllocationHandle handle = 0;
	CUdeviceptr va = 0, half;
	unsigned char pattern[VMM_PAGE], readback[VMM_PAGE];
	unsigned int words[VMM_WORDS];
	size_t gran = 0, size, i;

	CHECK_EQ(cuDeviceGet(&device, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, device),
	    CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(context), CUDA_SUCCESS);
	memset(&prop, 0, sizeof(prop));
	prop.type = CU_MEM_ALLOCATION_TYPE_PINNED;
	prop.location.type = CU_MEM_LOCATION_TYPE_DEVICE;
	prop.location.id = device;
	memset(&desc, 0, sizeof(desc));
	desc.location = prop.location;
	desc.flags = CU_MEM_ACCESS_FLAGS_PROT_READWRITE;
	CHECK_EQ(cuMemGetAllocationGranularity(&gran, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_SUCCESS);
	size = VMM_GRANULES * gran;
	CHECK_EQ(cuMemAddressReserve(&va, size, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemCreate(&handle, size, &prop, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(va, size, 0, handle, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemSetAccess(va, size, &desc, 1), CUDA_SUCCESS);
	half = va + gran;
	for (i = 0; i < sizeof(pattern); i++)
		pattern[i] = (unsigned char)(i * VMM_SEED + 1);
	/* The copy in and out, and the async twins on the default stream. */
	CHECK(roundtrip(va, VMM_SEED));
	memset(readback, 0, sizeof(readback));
	CHECK_EQ(cuMemcpyDtoHAsync(readback, va, sizeof(readback), NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(memcmp(pattern, readback, sizeof(pattern)), 0);
	CHECK_EQ(cuMemcpyHtoDAsync(half, pattern, sizeof(pattern), NULL),
	    CUDA_SUCCESS);
	/* A copy inside the mapping, and the generic one: each lands where it
	 * was sent and is read back. */
	CHECK_EQ(cuMemcpyDtoD(va + sizeof(pattern), half, sizeof(pattern)),
	    CUDA_SUCCESS);
	CHECK(holds(va + sizeof(pattern), pattern, sizeof(pattern)));
	CHECK_EQ(cuMemcpyDtoDAsync(va + 2 * sizeof(pattern), va,
	    sizeof(pattern), NULL), CUDA_SUCCESS);
	CHECK(holds(va + 2 * sizeof(pattern), pattern, sizeof(pattern)));
	CHECK_EQ(cuMemcpyAsync(half + sizeof(pattern), va, sizeof(pattern),
	    NULL), CUDA_SUCCESS);
	CHECK(holds(half + sizeof(pattern), pattern, sizeof(pattern)));
	/* The fills, with and without a stream. */
	CHECK_EQ(cuMemsetD8(va, VMM_PATTERN, sizeof(pattern)), CUDA_SUCCESS);
	CHECK(holds_byte(va, VMM_PATTERN, sizeof(pattern)));
	CHECK_EQ(cuMemsetD8Async(half, VMM_PATTERN + 1, sizeof(pattern), NULL),
	    CUDA_SUCCESS);
	CHECK(holds_byte(half, VMM_PATTERN + 1, sizeof(pattern)));
	CHECK_EQ(cuMemsetD32(va, 0xA5A5A5A5U, VMM_WORDS), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD32Async(half, 0x5A5A5A5AU, VMM_WORDS, NULL),
	    CUDA_SUCCESS);
	memset(words, 0, sizeof(words));
	CHECK_EQ(cuMemcpyDtoH(words, va, sizeof(words)), CUDA_SUCCESS);
	for (i = 0; i < VMM_WORDS; i++)
		CHECK_EQ(words[i], 0xA5A5A5A5U);
	CHECK_EQ(cuMemcpyDtoH(words, half, sizeof(words)), CUDA_SUCCESS);
	for (i = 0; i < VMM_WORDS; i++)
		CHECK_EQ(words[i], 0x5A5A5A5AU);
	/* A copy that runs past the mapping is still refused. */
	CHECK_EQ(cuMemcpyDtoH(readback, va + size - 1, 2),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(va, size), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(handle), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(va, size), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(context), CUDA_SUCCESS);
}

/* The events of the provider on the resource manager backend of libnvrm,
 * which has no OS event (a pool there stores a release and cannot wake a
 * waiter): a record releases the slot of the pool and a wait finds it
 * released.  An event that was recorded is reached, and the time between two
 * records is not negative. */
static void
check_events(void)
{
	CUcontext context = NULL;
	CUdevice device = -1;
	CUevent start = NULL, end = NULL;
	float milliseconds = -1;

	CHECK_EQ(cuDeviceGet(&device, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, device),
	    CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(context), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&start, CU_EVENT_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&end, CU_EVENT_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecord(start, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecord(end, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(start), CUDA_SUCCESS);
	CHECK_EQ(cuEventSynchronize(start), CUDA_SUCCESS);
	CHECK_EQ(cuEventSynchronize(end), CUDA_SUCCESS);
	CHECK_EQ(cuEventElapsedTime(&milliseconds, start, end), CUDA_SUCCESS);
	CHECK(milliseconds >= 0);
	/* A second record of the same event releases the slot again. */
	CHECK_EQ(cuEventRecord(start, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuEventSynchronize(start), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(start), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(end), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(context), CUDA_SUCCESS);
}

int
main(int argc, char **argv)
{
	nvrm_rm_sys heap_sys = mem_sys;
	bool system_memory = argc == 2 && strcmp(argv[1], "system-memory") == 0;
	static const char expected[] = "0000:0d:00.3";
	char pci_id[sizeof(expected)];
	CUdevice device;

	CHECK_EQ(cuDeviceGetPCIBusId(pci_id, sizeof(pci_id), 0),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuDeviceGetByPCIBusId(&device, expected),
	    CUDA_ERROR_NOT_INITIALIZED);
	/* The scripted kernel stands in front of the resource manager, and
	 * the provider of libcuda talks to the copy of libnvrm that is
	 * compiled into this program. */
	if (system_memory)
		heap_sys.sysctlbyname = scripted_heap_sysctl;
	nvrm_rm_set_sys(&heap_sys);
	cudaNvrmBindApi(&api);
	cudaNvrmBindSemApi(&sem_api);
	reset_all();
	K.fail_name = 1;
	if (system_memory)
		K.vram_size = 0;
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	if (system_memory) {
		check_system_memory_heap();
		CHECK_EQ(K.bad, 0);
		return (t_done("native provider shared system memory"));
	}
	check_devices();
	check_pci_location();
	check_memory();
	check_vmm_copies();
	check_events();
	/* The scripted kernel refuses nothing: it checks every request it
	 * gets, and it refuses the ones the library sends wrongly. */
	if (K.bad) {
		printf("FAIL the scripted kernel refused %d requests: %s\n",
		    K.bad, K.badmsg);
		t_fails++;
	} else {
		printf("ok the scripted kernel refused no request\n");
	}
	return (t_done("libcuda native provider against the scripted kernel"));
}
