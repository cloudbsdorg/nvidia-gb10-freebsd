/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <string.h>

#include "cudart_driver.h"
#include "stream_waiter.h"

enum {
	FIRST_DEVICE,
	SECOND_DEVICE,
	ABSENT_DEVICE,
	PCI_ID_BYTES = sizeof("dddd:bb:dd.f"),
};

static const char first_address[] = "0000:01:00.0";
static const char second_address[] = "000f:01:00.0";

static int
pci_test(int argc, char **argv)
{
	const char *const canonical[] = { first_address, second_address };
	const char *const malformed[] = {
		"not-a-PCI-address", "0000:01:00.0x", " 0000:01:00.0",
		"0000:01:00.", "01:00", "0000::00.0", "0000:01:00..0",
		"10000:01:00.0", "0000:100:00.0", "0000:01:20.0",
		"0000:01:00.8",
	};
	char id[PCI_ID_BYTES] = { 0 };
	int found = ABSENT_DEVICE, current = ABSENT_DEVICE;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaSetDevice(SECOND_DEVICE), cudaSuccess);
	for (int device = FIRST_DEVICE; device < ABSENT_DEVICE; device++) {
		CHECK_EQ(cudaDeviceGetPCIBusId(id, sizeof(id), device),
		    cudaSuccess);
		CHECK_EQ(memcmp(id, canonical[device], sizeof(id)), 0);
		CHECK(memchr(id, '\0', sizeof(id)) != NULL);
		if (memchr(id, '\0', sizeof(id)) == NULL)
			continue;
		CHECK_EQ(cudaDeviceGetByPCIBusId(&found, id), cudaSuccess);
		CHECK_EQ(found, device);
	}
	CHECK_EQ(cudaDeviceGetByPCIBusId(&found, "000F:01:00"), cudaSuccess);
	CHECK_EQ(found, SECOND_DEVICE);
	CHECK_EQ(cudaDeviceGetByPCIBusId(&found, "01:00.0"), cudaSuccess);
	CHECK_EQ(found, FIRST_DEVICE);
	CHECK_EQ(cudaGetDevice(&current), cudaSuccess);
	CHECK_EQ(current, SECOND_DEVICE);

	FAILS(cudaDeviceGetByPCIBusId(NULL, first_address), cudaErrorInvalidValue);
	found = ABSENT_DEVICE;
	FAILS(cudaDeviceGetByPCIBusId(&found, NULL), cudaErrorInvalidValue);
	for (size_t i = 0; i < sizeof(malformed) / sizeof(malformed[0]); i++)
		FAILS(cudaDeviceGetByPCIBusId(&found, malformed[i]), cudaErrorInvalidValue);
	FAILS(cudaDeviceGetByPCIBusId(&found, "0000:01:00.1"), cudaErrorInvalidDevice);
	FAILS(cudaDeviceGetByPCIBusId(&found, "000e:01:00.0"), cudaErrorInvalidDevice);
	CHECK_EQ(found, ABSENT_DEVICE);

	memset(id, 0, sizeof(id));
	FAILS(cudaDeviceGetPCIBusId(NULL, sizeof(id), FIRST_DEVICE), cudaErrorInvalidValue);
	FAILS(cudaDeviceGetPCIBusId(id, 0, FIRST_DEVICE), cudaErrorInvalidValue);
	FAILS(cudaDeviceGetPCIBusId(id, sizeof(id) - 1, FIRST_DEVICE), cudaErrorInvalidValue);
	FAILS(cudaDeviceGetPCIBusId(id, sizeof(id), FIRST_DEVICE - 1), cudaErrorInvalidDevice);
	FAILS(cudaDeviceGetPCIBusId(id, sizeof(id), ABSENT_DEVICE), cudaErrorInvalidDevice);
	CHECK_EQ(id[0], '\0');
	return (t_done("Runtime PCI bus addresses"));
}

static int
filtered_test(int argc, char **argv)
{
	char id[PCI_ID_BYTES] = { 0 };
	int device = ABSENT_DEVICE;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaDeviceGetPCIBusId(id, sizeof(id), FIRST_DEVICE), cudaSuccess);
	CHECK_EQ(memcmp(id, second_address, sizeof(id)), 0);
	CHECK_EQ(cudaDeviceGetByPCIBusId(&device, second_address), cudaSuccess);
	CHECK_EQ(device, FIRST_DEVICE);
	FAILS(cudaDeviceGetByPCIBusId(&device, first_address), cudaErrorInvalidDevice);
	return (t_done("Runtime PCI addresses with visibility filtering"));
}

static int
driver_without_pci(int argc, char **argv)
{
	struct cudart_driver_table saved;
	char id[PCI_ID_BYTES];
	int count = 0;
	int device;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaGetDeviceCount(&count), cudaSuccess);
	saved = cudart_driver_api;
	cudart_driver_api.cuDeviceGetByPCIBusId = NULL;
	cudart_driver_api.cuDeviceGetPCIBusId = NULL;
	FAILS(cudaDeviceGetByPCIBusId(&device, first_address), cudaErrorNotSupported);
	FAILS(cudaDeviceGetPCIBusId(id, sizeof(id), FIRST_DEVICE), cudaErrorNotSupported);
	CHECK_EQ(cudaGetDeviceCount(&count), cudaSuccess);
	CHECK_EQ(count, 1);
	cudart_driver_api = saved;
	return (t_done("Runtime loaded a Driver without PCI entry points"));
}

int
main(int argc, char **argv)
{
	static const struct test_mode modes[] = {
		{ "pci", pci_test },
		{ "filtered", filtered_test },
		{ "old-driver", driver_without_pci },
	};

	return (modes_main(argc, argv, modes, sizeof(modes) / sizeof(modes[0]),
	    "pci_device_test pci|filtered|old-driver"));
}
