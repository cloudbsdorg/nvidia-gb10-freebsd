/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Device selection with two visible devices, and without a visible device.
 */
#include <stddef.h>

#include "cudart_driver.h"
#include "stream_waiter.h"

/* The bytes of the LUID of a device in the reference. */
enum { LUID_BYTES = 8 };

enum test_device {
	FIRST_DEVICE,
	SECOND_DEVICE,
	UNWRITTEN_SELECTION,
	NEGATIVE_PROPERTY = -1,
};

static __typeof__(cudart_driver_api.cuDeviceTotalMem) memory_query;

static CUresult
second_device_memory(size_t *bytes, CUdevice device)
{
	if (device == FIRST_DEVICE)
		return (CUDA_ERROR_NOT_SUPPORTED);
	return (memory_query(bytes, device));
}

static CUresult
unknown_device_memory(size_t *bytes, CUdevice device)
{
	(void)bytes;
	(void)device;
	return (CUDA_ERROR_NOT_SUPPORTED);
}

static CUresult
failed_device_memory(size_t *bytes, CUdevice device)
{
	(void)bytes;
	(void)device;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

static CUresult
failed_device_count(int *count)
{
	(void)count;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

static CUresult
failed_device_name(char *name, int length, CUdevice device)
{
	(void)name;
	(void)length;
	(void)device;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

static CUresult
failed_device_attribute(int *value, CUdevice_attribute attribute,
    CUdevice device)
{
	(void)value;
	(void)attribute;
	(void)device;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

static CUresult
unusable_attribute(int *value, CUdevice_attribute attribute, CUdevice device)
{
	(void)attribute;
	(void)device;
	*value = NEGATIVE_PROPERTY;
	return (CUDA_SUCCESS);
}

/* In the two-device fixture, each request has a unique exact match. */
static int
choose_mode(int argc, char **argv)
{
	struct cudaDeviceProp requested, first, second;
	int selected = UNWRITTEN_SELECTION, current = UNWRITTEN_SELECTION;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaSetDevice(FIRST_DEVICE), cudaSuccess);
	CHECK_EQ(cudaGetDeviceProperties(&second, SECOND_DEVICE), cudaSuccess);
	CHECK_EQ(cudaChooseDevice(&selected, &second), cudaSuccess);
	CHECK_EQ(selected, SECOND_DEVICE);
	CHECK_EQ(cudaGetDevice(&current), cudaSuccess);
	CHECK_EQ(current, FIRST_DEVICE);

	CHECK_EQ(cudaGetDeviceProperties(&first, FIRST_DEVICE), cudaSuccess);
	CHECK_EQ(cudaChooseDevice(&selected, &first), cudaSuccess);
	CHECK_EQ(selected, FIRST_DEVICE);

	/* A request for no properties breaks the tie by visible ordinal. */
	requested = (struct cudaDeviceProp){ 0 };
	CHECK_EQ(cudaChooseDevice(&selected, &requested), cudaSuccess);
	CHECK_EQ(selected, FIRST_DEVICE);

	/* A nearby memory size has no exact match. */
	requested.totalGlobalMem = second.totalGlobalMem - 1;
	CHECK_EQ(cudaChooseDevice(&selected, &requested), cudaSuccess);
	CHECK_EQ(selected, SECOND_DEVICE);

	/* Identity is preferred over a conflicting capacity preference. */
	(void)snprintf(requested.name, sizeof(requested.name), "%s", first.name);
	CHECK_EQ(cudaChooseDevice(&selected, &requested), cudaSuccess);
	CHECK_EQ(selected, FIRST_DEVICE);

	FAILS(cudaChooseDevice(NULL, &requested), cudaErrorInvalidValue);
	selected = UNWRITTEN_SELECTION;
	FAILS(cudaChooseDevice(&selected, NULL), cudaErrorInvalidValue);
	memset(requested.name, 'x', sizeof(requested.name));
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorInvalidValue);
	requested = (struct cudaDeviceProp){ .maxThreadsPerBlock = NEGATIVE_PROPERTY };
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorInvalidValue);
	requested = (struct cudaDeviceProp){ .regsPerBlock = 1 };
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorNotSupported);
	CHECK_EQ(selected, UNWRITTEN_SELECTION);
	/* The LUID is the reference's eight bytes and its node mask an unsigned
	 * int: a request for any byte of either is a property the runtime does
	 * not report. */
	requested = (struct cudaDeviceProp){ .luid = { 0, 0, 0, 0, 0, 0, 0, 1 } };
	CHECK_EQ(sizeof(requested.luid), LUID_BYTES);
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorNotSupported);
	requested = (struct cudaDeviceProp){ .luidDeviceNodeMask = 1U };
	CHECK_EQ(_Generic(requested.luidDeviceNodeMask, unsigned int: 1, default: 0), 1);
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorNotSupported);
	/* The mask follows the LUID with no field between them. */
	CHECK_EQ(offsetof(struct cudaDeviceProp, luidDeviceNodeMask),
	    offsetof(struct cudaDeviceProp, luid) + LUID_BYTES);
	return (t_done("choose"));
}

static int
choose_driver_errors(int argc, char **argv)
{
	struct cudaDeviceProp requested;
	struct cudart_driver_table saved;
	int selected = UNWRITTEN_SELECTION;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaGetDeviceProperties(&requested, FIRST_DEVICE), cudaSuccess);
	requested = (struct cudaDeviceProp){
		.totalGlobalMem = requested.totalGlobalMem,
	};
	saved = cudart_driver_api;
	memory_query = saved.cuDeviceTotalMem;
	cudart_driver_api.cuDeviceTotalMem = second_device_memory;
	CHECK_EQ(cudaChooseDevice(&selected, &requested), cudaSuccess);
	CHECK_EQ(selected, SECOND_DEVICE);

	selected = UNWRITTEN_SELECTION;
	cudart_driver_api.cuDeviceTotalMem = unknown_device_memory;
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorNotSupported);
	cudart_driver_api.cuDeviceTotalMem = failed_device_memory;
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorMemoryAllocation);
	cudart_driver_api.cuDeviceGetCount = failed_device_count;
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorMemoryAllocation);
	CHECK_EQ(selected, UNWRITTEN_SELECTION);

	cudart_driver_api = saved;
	cudart_driver_api.cuDeviceGetName = failed_device_name;
	requested = (struct cudaDeviceProp){ .name = "any device" };
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorMemoryAllocation);
	CHECK_EQ(selected, UNWRITTEN_SELECTION);

	cudart_driver_api = saved;
	cudart_driver_api.cuDeviceGetAttribute = failed_device_attribute;
	requested = (struct cudaDeviceProp){ .warpSize = 1 };
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorMemoryAllocation);
	CHECK_EQ(selected, UNWRITTEN_SELECTION);

	cudart_driver_api.cuDeviceGetAttribute = unusable_attribute;
	requested = (struct cudaDeviceProp){ .warpSize = 1 };
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorNotSupported);
	CHECK_EQ(selected, UNWRITTEN_SELECTION);
	cudart_driver_api = saved;
	return (t_done("choose with incomplete or failed driver queries"));
}

static int
choose_reordered(int argc, char **argv)
{
	struct cudaDeviceProp visible, requested;
	int selected = UNWRITTEN_SELECTION;

	(void)argc;
	(void)argv;
	CHECK_EQ(cudaGetDeviceProperties(&visible, SECOND_DEVICE), cudaSuccess);
	requested = (struct cudaDeviceProp){
		.major = visible.major,
		.minor = visible.minor,
	};
	CHECK_EQ(cudaChooseDevice(&selected, &requested), cudaSuccess);
	CHECK_EQ(selected, SECOND_DEVICE);
	return (t_done("choose after visibility reordered the two minor versions"));
}

static int
choose_no_device_mode(int argc, char **argv)
{
	struct cudaDeviceProp requested = { 0 };
	int selected = UNWRITTEN_SELECTION;

	(void)argc;
	(void)argv;
	FAILS(cudaChooseDevice(&selected, &requested), cudaErrorNoDevice);
	CHECK_EQ(selected, UNWRITTEN_SELECTION);
	return (t_done("choose with no visible device"));
}

int
main(int argc, char **argv)
{
	static const struct test_mode modes[] = {
		{ "choose", choose_mode },
		{ "driver-errors", choose_driver_errors },
		{ "reordered", choose_reordered },
		{ "no-device", choose_no_device_mode }
	};

	return (modes_main(argc, argv, modes, sizeof(modes) / sizeof(modes[0]),
	    "choose_test choose|driver-errors|reordered|no-device"));
}
