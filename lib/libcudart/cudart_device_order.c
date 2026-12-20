/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Process preference order for automatic Runtime device selection.
 */
#include <pthread.h>
#include <string.h>

#include "cudart_internal.h"

static pthread_mutex_t order_lock = PTHREAD_MUTEX_INITIALIZER;
static int device_order[CUDART_MAX_DEVICES];
static int device_order_count;

int
cudart_default_device_ordinal(void)
{
	int ordinal;

	pthread_mutex_lock(&order_lock);
	ordinal = device_order_count > 0 ? device_order[0] : 0;
	pthread_mutex_unlock(&order_lock);
	return (ordinal);
}

cudaError_t
cudart_device_select_default(int count)
{
	int order[CUDART_MAX_DEVICES];
	int length, ordinal, i;
	CUresult result = CUDA_ERROR_NO_DEVICE;
	const char *reason = "the driver exposes no device to this process";

	pthread_mutex_lock(&order_lock);
	length = device_order_count;
	memcpy(order, device_order, (size_t)length * sizeof(*order));
	pthread_mutex_unlock(&order_lock);

	if (count > CUDART_MAX_DEVICES)
		count = CUDART_MAX_DEVICES;
	for (i = 0; i < (length > 0 ? length : count); i++) {
		ordinal = length > 0 ? order[i] : i;
		result = cudart_device_bind(ordinal, &reason);
		if (result == CUDA_SUCCESS)
			return (cudaSuccess);
	}
	return (cudart_fail(cudart_driver_error(result), reason));
}

cudaError_t
cudaSetValidDevices(int *device_arr, int len)
{
	cudaError_t status;
	int count = 0, i;

	if (len < 0 || len > CUDART_MAX_DEVICES ||
	    (len != 0 && device_arr == NULL))
		return (cudart_fail(cudaErrorInvalidValue,
		    "the device list pointer or length is invalid"));
	if (len != 0) {
		status = cudart_device_count(&count);
		if (status != cudaSuccess)
			return (status);
		if (len > count)
			return (cudart_fail(cudaErrorInvalidValue,
			    "the device list is longer than the visible inventory"));
		for (i = 0; i < len; i++)
			if (device_arr[i] < 0 || device_arr[i] >= count ||
			    device_arr[i] >= CUDART_MAX_DEVICES)
				return (cudart_fail(cudaErrorInvalidDevice,
				    "the device list contains an unavailable ordinal"));
	}
	pthread_mutex_lock(&order_lock);
	if (len != 0)
		memcpy(device_order, device_arr, (size_t)len * sizeof(*device_order));
	device_order_count = len;
	pthread_mutex_unlock(&order_lock);
	return (cudaSuccess);
}
