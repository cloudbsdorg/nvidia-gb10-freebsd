/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Runtime automatic device selection through the native Driver.
 */
#include <stdbool.h>

#include "cudart_driver.h"
#include "stream_waiter.h"

enum { FIRST_DEVICE, SECOND_DEVICE, DEVICE_COUNT, UNKNOWN_DEVICE = -1 };

static __typeof__(cuDevicePrimaryCtxRetain) *real_retain;
static __typeof__(cuCtxSetCurrent) *real_bind;
static bool refuse_next_bind;
static int refused_device = UNKNOWN_DEVICE;
static unsigned int refused_attempts;
static bool refuse_all;

static CUresult
retain_fixture(CUcontext *context, CUdevice device)
{
	if (!refuse_all && device != refused_device)
		return (real_retain(context, device));
	refused_attempts++;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

static CUresult
bind_fixture(CUcontext context)
{
	if (!refuse_next_bind)
		return (real_bind(context));
	refuse_next_bind = false;
	return (CUDA_ERROR_INVALID_CONTEXT);
}

struct selection {
	int device;
	cudaError_t status;
};

static void *
select_in_thread(void *data)
{
	struct selection *selection = data;

	void *allocation = NULL;

	selection->status = cudaMalloc(&allocation, 0);
	if (selection->status == cudaSuccess)
		selection->status = cudaGetDevice(&selection->device);
	return (NULL);
}

static void
check_fresh_thread(int expected)
{
	struct selection selection = { .device = UNKNOWN_DEVICE };
	pthread_t worker;
	int error = pthread_create(&worker, NULL, select_in_thread, &selection);

	CHECK_EQ(error, 0);
	if (error != 0)
		return;
	CHECK_EQ(pthread_join(worker, NULL), 0);
	CHECK_EQ(selection.status, cudaSuccess);
	CHECK_EQ(selection.device, expected);
}

static int
startup_failure(cudaError_t expected, const char *label)
{
	int order[] = { FIRST_DEVICE };

	FAILS(cudaSetValidDevices(order, 1), expected);
	CHECK_EQ(cudaSetValidDevices(NULL, 0), cudaSuccess);
	return (t_done(label));
}

int
main(int argc, char **argv)
{
	int order[] = { SECOND_DEVICE, FIRST_DEVICE };
	int overflow[] = { FIRST_DEVICE, SECOND_DEVICE, FIRST_DEVICE };
	int invalid[] = { FIRST_DEVICE, DEVICE_COUNT };
	int count = 0, current = UNKNOWN_DEVICE;

	if (argc == 2 && strcmp(argv[1], "no-device") == 0)
		return (startup_failure(cudaErrorInvalidValue,
		    "device order without a visible device"));
	if (argc == 2 && strcmp(argv[1], "driver-down") == 0)
		return (startup_failure(cudaErrorNotSupported,
		    "device order with an unavailable provider"));

	CHECK_EQ(cudaGetDeviceCount(&count), cudaSuccess);
	CHECK_EQ(count, DEVICE_COUNT);
	CHECK_EQ(cudaSetValidDevices(order, DEVICE_COUNT), cudaSuccess);
	order[0] = FIRST_DEVICE;
	FAILS(cudaSetValidDevices(NULL, 1), cudaErrorInvalidValue);
	FAILS(cudaSetValidDevices(order, UNKNOWN_DEVICE), cudaErrorInvalidValue);
	FAILS(cudaSetValidDevices(overflow, sizeof(overflow) / sizeof(overflow[0])),
	    cudaErrorInvalidValue);
	FAILS(cudaSetValidDevices(invalid, DEVICE_COUNT), cudaErrorInvalidDevice);
	invalid[1] = UNKNOWN_DEVICE;
	FAILS(cudaSetValidDevices(invalid, DEVICE_COUNT), cudaErrorInvalidDevice);

	real_retain = cudart_driver_api.cuDevicePrimaryCtxRetain;
	cudart_driver_api.cuDevicePrimaryCtxRetain = retain_fixture;
	refuse_all = true;
	FAILS(cudaGetDevice(&current), cudaErrorMemoryAllocation);
	CHECK_EQ(current, UNKNOWN_DEVICE);
	CHECK_EQ(refused_attempts, DEVICE_COUNT);

	refuse_all = false;
	refused_attempts = 0;
	refused_device = SECOND_DEVICE;
	CHECK_EQ(cudaGetDevice(&current), cudaSuccess);
	CHECK_EQ(current, FIRST_DEVICE);
	CHECK_EQ(refused_attempts, 1);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	cudart_driver_api.cuDevicePrimaryCtxRetain = real_retain;

	check_fresh_thread(SECOND_DEVICE);
	real_bind = cudart_driver_api.cuCtxSetCurrent;
	refuse_next_bind = true;
	cudart_driver_api.cuCtxSetCurrent = bind_fixture;
	check_fresh_thread(FIRST_DEVICE);
	cudart_driver_api.cuCtxSetCurrent = real_bind;
	CHECK(!refuse_next_bind);

	CHECK_EQ(cudaGetDevice(&current), cudaSuccess);
	CHECK_EQ(current, FIRST_DEVICE);
	CHECK_EQ(cudaSetValidDevices(NULL, 0), cudaSuccess);
	check_fresh_thread(FIRST_DEVICE);
	CHECK_EQ(cudaSetDevice(SECOND_DEVICE), cudaSuccess);
	CHECK_EQ(cudaGetDevice(&current), cudaSuccess);
	CHECK_EQ(current, SECOND_DEVICE);
	return (t_done("automatic device order"));
}
