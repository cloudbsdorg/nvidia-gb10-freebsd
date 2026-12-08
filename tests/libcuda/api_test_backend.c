/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_backend.c - the backend of the library: the name it reports
 * follows the environment of the calling process, and a selection the
 * registry cannot use fails the initialization.
 */
#include <stdlib.h>

#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

/* The backend name follows the calling process's environment, so the manual
 * cannot describe it as process-independent. */
int
backend_name_test(void)
{
	const char *name;

	CHECK_EQ(unsetenv("CUDA_NATIVE_BACKEND"), 0);
	name = cudaNativeGetBackendName();
	CHECK_STR(name, "nvrm");
	CHECK_EQ(setenv("CUDA_NATIVE_BACKEND", "fake", 1), 0);
	name = cudaNativeGetBackendName();
	CHECK_STR(name, "fake");
	CHECK_EQ(setenv("CUDA_NATIVE_BACKEND", "nvrm", 1), 0);
	name = cudaNativeGetBackendName();
	CHECK_STR(name, "nvrm");
	return (t_done("api backend name follows the calling environment"));
}

int
failed_init_test(CUresult expected, const char *name)
{
	int count = -1;

	CHECK_EQ(cuInit(0), expected);
	CHECK_EQ(cuDeviceGetCount(&count), expected);
	CHECK_EQ(count, -1);
	CHECK_EQ(setenv("CUDA_NATIVE_BACKEND", "fake", 1), 0);
	CHECK_EQ(setenv("CUDA_NATIVE_FAKE_PROFILE", "gb206", 1), 0);
	CHECK_EQ(cuInit(0), expected);
	CHECK_EQ(cuDeviceGetCount(&count), expected);
	CHECK_EQ(count, -1);
	return (t_done(name));
}
