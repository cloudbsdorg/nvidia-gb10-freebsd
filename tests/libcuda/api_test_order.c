/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_order.c - the order and uuid-order modes of the api_test
 * program: the devices in the order the visibility list names them, and the
 * UUID of each of them.
 */
#include <string.h>

#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

static void
uuid_text(const CUuuid *uuid, char out[37])
{
	static const char hex[] = "0123456789abcdef";
	unsigned i, pos = 0;

	for (i = 0; i < 16; i++) {
		if (i == 4 || i == 6 || i == 8 || i == 10)
			out[pos++] = '-';
		out[pos++] = hex[((const unsigned char *)uuid->bytes)[i] >> 4];
		out[pos++] = hex[((const unsigned char *)uuid->bytes)[i] & 15];
	}
	out[pos] = '\0';
}

int
order_test(int argc, char **argv, int uuids)
{
	char name[64], text[37];
	CUuuid uuid;
	CUdevice dev;
	int count = -1, i;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, argc);
	for (i = 0; i < argc; i++) {
		CHECK_EQ(cuDeviceGet(&dev, i), CUDA_SUCCESS);
		CHECK_EQ(dev, i);
		if (uuids) {
			CHECK_EQ(cuDeviceGetUuid(&uuid, dev), CUDA_SUCCESS);
			uuid_text(&uuid, text);
			CHECK_STR(text, argv[i]);
		} else {
			CHECK_EQ(cuDeviceGetName(name, sizeof(name), dev),
			    CUDA_SUCCESS);
			CHECK_STR(name, argv[i]);
		}
	}
	CHECK_EQ(cuDeviceGet(&dev, argc), CUDA_ERROR_INVALID_DEVICE);
	return (t_done(uuids ? "api UUID visibility" : "api visibility"));
}
