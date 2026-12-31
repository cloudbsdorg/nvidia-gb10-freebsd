/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "device_target.h"

#define CHECK(call) do { \
	CUresult err = (call); \
	const char *name = "unknown"; \
	cuGetErrorName(err, &name); \
	printf("%s: %s\n", #call, name); \
	if (err != CUDA_SUCCESS) { \
		printf("  reason: %s\n", cudaNativeFailureReason()); \
		return (1); \
	} \
} while (0)

int
main(void)
{
	device_requires("device_directives", DEVICE_BASE_SM, "the text is written for the targets of the chip tables from sm_75 up");
	static const char *versions[] = { "7.0", "8.0", "9.0" };
	enum { MODULE_BYTES = 512, INITIAL_VALUE = 5 };
	CUdevice dev;
	CUcontext ctx;
	CUmodule mod;
	CUdeviceptr address;
	size_t size;
	uint32_t value;
	char text[MODULE_BYTES];

	CHECK(cuInit(0));
	CHECK(cuDeviceGet(&dev, 0));
	CHECK(cuCtxCreate(&ctx, 0, dev));
	for (size_t i = 0; i < sizeof(versions) / sizeof(*versions); i++) {
		printf("PTX %s\n", versions[i]);
		int len = snprintf(text, sizeof(text),
		    ".version %s\n.target sm_80\n.address_size 64\n"
		    ".file 1 \"probe.cu\"\n"
		    ".visible .global .u32 count = %u;\n"
		    ".visible .entry directives() {\n.loc 1 1 0\n"
		    ".pragma \"nounroll\";\nret;\n}\n", versions[i], INITIAL_VALUE);
		if (len < 0 || (size_t)len >= sizeof(text))
			return (1);
		char target[DEVICE_TARGET_TEXT];
		const char *loaded = device_ptx_text(text, target, sizeof(target));

		if (loaded == NULL)
			return (1);
		CHECK(cuModuleLoadData(&mod, loaded));
		CHECK(cuModuleGetGlobal(&address, &size, mod, "count"));
		if (size != sizeof(value))
			return (1);
		CHECK(cuMemcpyDtoH(&value, address, sizeof(value)));
		if (value != INITIAL_VALUE)
			return (1);
		CHECK(cuModuleUnload(mod));
	}
	CHECK(cuCtxDestroy(ctx));
	return (0);
}
