/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * A guard of the nvrm provider, driven through the sources compiled into
 * this program:
 *
 *   enumerate  the resource manager reports more devices than the provider
 *              holds: the enumeration is refused and no count is kept, so
 *              no device lookup trusts it.
 */
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_internal.h"
#include "t.h"

static nvrm_ctx *const fake_ctx = (nvrm_ctx *)(uintptr_t)0x10;
static nvrm_device *const fake_dev = (nvrm_device *)(uintptr_t)0x20;
static const nvrm_device_info fake_info;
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
	(void)index;
	return (fake_dev);
}

static const nvrm_device_info *
scripted_info(const nvrm_device *dev)
{
	(void)dev;
	return (&fake_info);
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

	cudaNvrmBindApi(&api);
	/* A count at the limit is accepted: the control of the refusal. */
	reported = NVRM_MAX_GPUS;
	CHECK_EQ(cuda_nvrm_provider_enumerate(&count), CUDA_SUCCESS);
	CHECK_EQ(count, NVRM_MAX_GPUS);
	CHECK_EQ(cuda_nvrm_provider_name(NVRM_MAX_GPUS - 1, name,
	    sizeof(name)), CUDA_SUCCESS);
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

int
main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "enumerate") == 0)
		check_enumerate();
	else {
		printf("usage: nvrm_guard_test enumerate\n");
		return (2);
	}
	return (t_done("nvrm guard"));
}
