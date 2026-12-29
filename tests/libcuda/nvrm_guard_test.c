/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Two guards of the nvrm provider, driven through the sources compiled into
 * this program:
 *
 *   enumerate  the resource manager reports more devices than the provider
 *              holds: the enumeration is refused and no count is kept, so
 *              no device lookup trusts it.
 *   env        CUDA_NATIVE_NVRM_LIBRARY names a library to load.  A process
 *              that runs with another's privilege (issetugid) ignores it.
 *              This program defines issetugid, so the run is "setuid-style"
 *              without a setuid binary.
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_internal.h"
#include "t.h"

static int privileged;

/* The program decides what the library is told about its privilege. */
int
issetugid(void)
{
	return (privileged);
}

static nvrm_ctx *const fake_ctx = (nvrm_ctx *)(uintptr_t)0x10;
static nvrm_device *const fake_dev = (nvrm_device *)(uintptr_t)0x20;
static nvrm_device_info fake_info, other_info;
static unsigned reported;

static int
scripted_enumerate(nvrm_ctx **ctxp, const nvrm_enum_opts *opts, char *err,
    size_t errlen)
{
	(void)opts;
	(void)err;
	(void)errlen;
	*ctxp = fake_ctx;
	return (NVRM_OK);
}

static unsigned
scripted_count(const nvrm_ctx *ctx)
{
	(void)ctx;
	return (reported);
}

static nvrm_device *
scripted_device(const nvrm_ctx *ctx, unsigned index)
{
	(void)ctx;
	return (index == 0 ? fake_dev : (nvrm_device *)&other_info);
}

static const nvrm_device_info *
scripted_info(const nvrm_device *dev)
{
	return (dev == fake_dev ? &fake_info : &other_info);
}

static void
check_enumerate(void)
{
	static const cuda_nvrm_api api = {
		.enumerate = scripted_enumerate,
		.device_count = scripted_count,
		.device_get = scripted_device,
		.device_info_get = scripted_info
	};
	unsigned count = 0;
	char name[64];
	CUdevice dev = -1;
	int slot = -1;

	cudaNvrmBindApi(&api);
	/* A count at the limit is accepted: the control of the refusal. */
	reported = NVRM_MAX_GPUS;
	CHECK_EQ(cuda_nvrm_provider_enumerate(&count), CUDA_SUCCESS);
	CHECK_EQ(count, NVRM_MAX_GPUS);
	CHECK_EQ(cuda_nvrm_provider_name(NVRM_MAX_GPUS - 1, name,
	    sizeof(name)), CUDA_SUCCESS);
	/* PCI slot and product ID are different fields. */
	enum { pair_count = 2 };
	reported = pair_count;
	other_info.pci_domain.reason = NVRM_R_OS_NOT_REPORTED;
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	fake_info.pci_device.value = UINT16_MAX;
	CHECK_EQ(cuDeviceGetAttribute(&slot, CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID,
	    0), CUDA_SUCCESS);
	CHECK_EQ(slot, 0);
	fake_info.pci_function.reason = NVRM_R_OS_NOT_REPORTED;
	CHECK_EQ(cuDeviceGetPCIBusId(name, sizeof(name), 0), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "00:00"), CUDA_ERROR_NOT_SUPPORTED);
	fake_info.pci_function.reason = NVRM_R_NONE;
	fake_info.pci_slot.value = UINT64_MAX;
	CHECK_EQ(cuDeviceGetPCIBusId(name, sizeof(name), 0), CUDA_ERROR_NOT_SUPPORTED);
	fake_info.pci_slot.value = 0;
	CHECK_EQ(cuDeviceGetPCIBusId(name, sizeof(name), 0), CUDA_SUCCESS);
	CHECK_STR(name, "0000:00:00.0");
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, name), CUDA_SUCCESS);
	CHECK_EQ(dev, 0);
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "02:00"), CUDA_ERROR_INVALID_DEVICE);
	other_info.pci_domain.reason = NVRM_R_NONE;
	fake_info.pci_function.reason = NVRM_R_OS_NOT_REPORTED;
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "02:00"), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, name), CUDA_SUCCESS);
	CHECK_EQ(dev, 1);
	int access = -1;
	CHECK_EQ(cuDeviceCanAccessPeer(&access, 0, 1), CUDA_SUCCESS);
	CHECK_EQ(access, 0);
	CHECK_EQ(cuDeviceGetP2PAttribute(&access,
	    CU_DEVICE_P2P_ATTRIBUTE_ACCESS_SUPPORTED, 1, 0), CUDA_SUCCESS);
	CHECK_EQ(access, 0);
	/* One above the limit is refused, and nothing of it is kept. */
	reported = NVRM_MAX_GPUS + 1;
	count = 0;
	CHECK_EQ(cuda_nvrm_provider_enumerate(&count),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(count, 0);
	CHECK_EQ(cuda_nvrm_state.count, 0);
	CHECK_EQ(cuda_nvrm_provider_name(NVRM_MAX_GPUS, name, sizeof(name)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuda_nvrm_provider_name(0, name, sizeof(name)),
	    CUDA_ERROR_INVALID_VALUE);
}

/* The library named by the environment has a constructor that leaves a
 * marker file; the marker says whether it was loaded. */
static void
check_env(int is_privileged)
{
	privileged = is_privileged;
	/* The binding fails either way (the object has no libnvrm calls) or
	 * the default library is not installed; only the load matters. */
	(void)cuda_nvrm_ready();
}

int
main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "enumerate") == 0)
		check_enumerate();
	else if (argc >= 2 && strcmp(argv[1], "env") == 0)
		check_env(argc >= 3 && strcmp(argv[2], "privileged") == 0);
	else {
		printf("usage: nvrm_guard_test enumerate | env [privileged]\n");
		return (2);
	}
	return (t_done("nvrm guard"));
}
