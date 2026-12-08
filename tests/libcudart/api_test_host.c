/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_host.c - the_host_copy_and_the_driver_down_mode
 */
/* A host-to-host copy is made by the runtime itself. */
static int
host_copy_mode(int argc, char **argv)
{
	char source[8] = "abcdefg";
	char destination[8];

	(void)argc;
	(void)argv;

	memset(destination, 0, sizeof(destination));
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyHostToHost),
	    cudaSuccess);
	CHECK(memcmp(destination, source, 7) == 0);
	CHECK_EQ(cudaMemcpy(destination, source, 0, cudaMemcpyHostToHost),
	    cudaSuccess);
	/* Every other direction needs the driver. */
	/* The default kind resolves two host addresses to a host copy. */
	memset(destination, 0, sizeof(destination));
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyDefault),
	    cudaSuccess);
	CHECK(memcmp(destination, source, 7) == 0);
	/* A kind that names the device needs device memory the runtime
	 * holds. */
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyDeviceToDevice),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyHostToDevice),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpy(destination, source, 7, cudaMemcpyDeviceToHost),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpy(destination, source, 7, (cudaMemcpyKind)9),
	    cudaErrorInvalidValue);

	return (t_done("host-copy"));
}

/* A driver whose discovery is not implemented: every call that needs it
 * says so, and the reason names the provider. */
static int
driver_down_mode(int argc, char **argv)
{
	void *pointer = NULL;
	int count = 0;

	(void)argc;
	(void)argv;

	CHECK_EQ(cudaGetDeviceCount(&count), cudaErrorNotSupported);
	REASON_NAMES("native library");
	printf("reason=%s\n", cudaNativeLastFailureReason());
	CHECK_EQ(cudaMalloc(&pointer, 16), cudaErrorNotSupported);
	CHECK(pointer == NULL);
	REASON_NAMES("native library");
	CHECK_EQ(cudaSetDevice(0), cudaErrorNotSupported);

	return (t_done("driver-down"));
}
