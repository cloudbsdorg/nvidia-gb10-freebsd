/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "t.h"

int
main(int argc, char **argv)
{
	const char *invalid[] = { "", ":", "01:", "01:00.", "01:00.8",
	    "00:20", "0000:01:00.0x", "01:00.00", " 01:00", "-1:00",
	    "00000:01:00", "01:0g", "ff:ff:ff", "01:00:00:00" };
	char bus[sizeof("0000:01:00.0")] = { 0 };
	CUdevice dev = -1;

	CHECK_EQ(cuDeviceGetPCIBusId(bus, sizeof(bus), 0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "01:00"), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	if (argc > 1 && strcmp(argv[1], "filtered") == 0) {
		CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "0000:01:00.0"),
		    CUDA_ERROR_INVALID_DEVICE);
		CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "000f:01:00.0"), CUDA_SUCCESS);
		CHECK_EQ(dev, 0);
		return (t_done("PCI visibility"));
	}
	CHECK_EQ(cuDeviceGetPCIBusId(NULL, sizeof(bus), 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetPCIBusId(bus, sizeof(bus) - 1, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetPCIBusId(bus, -1, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetPCIBusId(bus, sizeof(bus), -1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetByPCIBusId(NULL, "01:00"), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, NULL), CUDA_ERROR_INVALID_VALUE);
	for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++)
		CHECK_EQ(cuDeviceGetByPCIBusId(&dev, invalid[i]), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "01:00.1"), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "02:00"), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(dev, -1);
	CHECK_EQ(cuDeviceGetPCIBusId(bus, sizeof(bus), 0), CUDA_SUCCESS);
	CHECK_STR(bus, "0000:01:00.0");
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "01:00"), CUDA_SUCCESS);
	CHECK_EQ(dev, 0);
	CHECK_EQ(cuDeviceGetPCIBusId(bus, sizeof(bus), 1), CUDA_SUCCESS);
	CHECK_STR(bus, "000f:01:00.0");
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, bus), CUDA_SUCCESS);
	CHECK_EQ(dev, 1);
	CHECK_EQ(cuDeviceGetByPCIBusId(&dev, "000F:01:00"), CUDA_SUCCESS);
	CHECK_EQ(dev, 1);
	return (t_done("PCI bus identity"));
}
