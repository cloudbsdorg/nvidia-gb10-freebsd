/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_memory.c - the_memory_end_to_end
 */

/* The memory of the device, end to end on the fake backend: allocate, fill,
 * copy in every direction, compare, free. */
static int
memory_mode(int argc, char **argv)
{
	unsigned char host[64], back[64], pattern[64];
	void *a = NULL, *b = NULL, *pinned = NULL;
	size_t i;

	(void)argc;
	(void)argv;

	for (i = 0; i < sizeof(pattern); i++)
		pattern[i] = (unsigned char)(i * 7 + 1);
	CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
	CHECK(a != NULL);
	CHECK_EQ(cudaMalloc(&b, 64), cudaSuccess);
	CHECK(b != NULL && b != a);

	/* Host to device and back, with the kind named and with the default
	 * kind the runtime resolves from the pointers. */
	CHECK_EQ(cudaMemcpy(a, pattern, 64, cudaMemcpyHostToDevice), cudaSuccess);
	memset(back, 0, sizeof(back));
	CHECK_EQ(cudaMemcpy(back, a, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK(memcmp(back, pattern, 64) == 0);
	memset(back, 0, sizeof(back));
	CHECK_EQ(cudaMemcpy(back, a, 64, cudaMemcpyDefault), cudaSuccess);
	CHECK(memcmp(back, pattern, 64) == 0);
	CHECK_EQ(cudaMemcpy(b, pattern, 64, cudaMemcpyDefault), cudaSuccess);

	/* Device to device, by kind and by default; a copy into the middle. */
	CHECK_EQ(cudaMemset(b, 0, 64), cudaSuccess);
	CHECK_EQ(cudaMemcpy(b, a, 64, cudaMemcpyDeviceToDevice), cudaSuccess);
	memset(back, 0, sizeof(back));
	CHECK_EQ(cudaMemcpy(back, b, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK(memcmp(back, pattern, 64) == 0);
	CHECK_EQ(cudaMemset(b, 0, 64), cudaSuccess);
	CHECK_EQ(cudaMemcpy((char *)b + 8, a, 16, cudaMemcpyDefault), cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, b, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK_EQ(back[0], 0);
	CHECK_EQ(back[8], pattern[0]);
	CHECK_EQ(back[23], pattern[15]);
	CHECK_EQ(back[24], 0);

	/* The fill takes the low byte of the int. */
	CHECK_EQ(cudaMemset(a, 0x1ab, 64), cudaSuccess);
	CHECK_EQ(cudaMemcpy(host, a, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	for (i = 0; i < 64; i++)
		CHECK_EQ(host[i], 0xab);
	CHECK_EQ(cudaMemset(a, 0, 0), cudaSuccess);
	CHECK_EQ(cudaMemset((char *)a + 60, 7, 4), cudaSuccess);
	CHECK_EQ(cudaMemcpy(host, a, 64, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK_EQ(host[59], 0xab);
	CHECK_EQ(host[60], 7);
	CHECK_EQ(host[63], 7);
	CHECK_EQ(cudaMemsetAsync(a, 0x11, 64, 0), cudaSuccess);
	CHECK_EQ(cudaMemcpyAsync(host, a, 64, cudaMemcpyDeviceToHost, 0),
	    cudaSuccess);
	CHECK_EQ(host[0], 0x11);
	CHECK_EQ(host[63], 0x11);

	/* A copy of no bytes is a success on any kind. */
	CHECK_EQ(cudaMemcpy(host, a, 0, cudaMemcpyDeviceToHost), cudaSuccess);
	CHECK_EQ(cudaMemcpy(a, host, 0, cudaMemcpyHostToDevice), cudaSuccess);

	/* An allocation of no bytes succeeds and names nothing; the pointer
	 * that names nothing is freed with a success. */
	pinned = (void *)(uintptr_t)0x1234;
	CHECK_EQ(cudaMalloc(&pinned, 0), cudaSuccess);
	CHECK(pinned == NULL);
	CHECK_EQ(cudaFree(NULL), cudaSuccess);

	/* Pinned host memory is host memory: the default kind sees it so. */
	CHECK_EQ(cudaMallocHost(&pinned, 64), cudaSuccess);
	CHECK(pinned != NULL);
	memcpy(pinned, pattern, 64);
	CHECK_EQ(cudaMemcpy(a, pinned, 64, cudaMemcpyDefault), cudaSuccess);
	CHECK_EQ(cudaMemcpy(back, a, 64, cudaMemcpyDefault), cudaSuccess);
	CHECK(memcmp(back, pattern, 64) == 0);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	pinned = (void *)(uintptr_t)0x1234;
	CHECK_EQ(cudaMallocHost(&pinned, 0), cudaSuccess);
	CHECK(pinned == NULL);
	CHECK_EQ(cudaFreeHost(NULL), cudaSuccess);

	/* Freed memory is gone: the second free fails, and a copy through
	 * the freed address is a host copy of the default kind. */
	CHECK_EQ(cudaFree(a), cudaSuccess);
	FAILS(cudaFree(a), cudaErrorInvalidValue);
	CHECK_EQ(cudaFree(b), cudaSuccess);

	/* A reset forgets the allocations of the device. */
	CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
	CHECK_EQ(cudaDeviceReset(), cudaSuccess);
	CHECK_EQ(cudaMalloc(&b, 64), cudaSuccess);
	CHECK_EQ(cudaFree(b), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	return (t_done("memory"));
}

/* Every error path of the memory calls. */
static int
memory_errors_mode(int argc, char **argv)
{
	unsigned char host[64];
	void *a = NULL, *b = NULL, *out = (void *)(uintptr_t)0x1234;
	void *pinned = NULL;

	(void)argc;
	(void)argv;

	memset(host, 0, sizeof(host));
	CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
	CHECK_EQ(cudaMalloc(&b, 64), cudaSuccess);
	CHECK_EQ(cudaMallocHost(&pinned, 64), cudaSuccess);

	/* Null pointers. */
	CHECK_EQ(cudaMalloc(NULL, 64), cudaErrorInvalidValue);
	REASON_NAMES("null");
	LAST_IS(cudaErrorInvalidValue);
	FAILS(cudaMallocHost(NULL, 64), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(NULL, host, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(a, NULL, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpyAsync(NULL, host, 8, cudaMemcpyHostToDevice, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpyAsync(a, NULL, 8, cudaMemcpyHostToDevice, 0),
	    cudaErrorInvalidValue);
	CHECK_EQ(cudaMemset(NULL, 0, 8), cudaErrorInvalidValue);
	CHECK_EQ(cudaMemsetAsync(NULL, 0, 8, 0), cudaErrorInvalidValue);
	(void)cudaGetLastError();

	/* An allocation the device cannot hold leaves the output alone. */
	CHECK_EQ(cudaMalloc(&out, (size_t)-1), cudaErrorMemoryAllocation);
	CHECK(out == (void *)(uintptr_t)0x1234);
	REASON_NAMES("allocate");
	LAST_IS(cudaErrorMemoryAllocation);
	CHECK_EQ(cudaMallocHost(&out, (size_t)-1), cudaErrorMemoryAllocation);
	CHECK(out == (void *)(uintptr_t)0x1234);
	LAST_IS(cudaErrorMemoryAllocation);

	/* The kind does not fit the pointers. */
	FAILS(cudaMemcpy(host, a, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	CHECK_EQ(cudaMemcpy(a, b, 8, cudaMemcpyHostToDevice),
	    cudaErrorInvalidMemcpyDirection);
	REASON_NAMES("source lies in device memory");
	LAST_IS(cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpy(a, b, 8, cudaMemcpyDeviceToHost), cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpy(host, a, 8, cudaMemcpyHostToHost), cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpy(a, b, 8, cudaMemcpyHostToHost), cudaErrorInvalidMemcpyDirection);
	FAILS(cudaMemcpy(a, host, 8, cudaMemcpyDeviceToHost), cudaErrorInvalidValue);
	/* The kind names a side the pointer is not. */
	FAILS(cudaMemcpy(host, pinned, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, pinned, 8, cudaMemcpyDeviceToHost), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(a, host, 8, cudaMemcpyDeviceToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, a, 8, cudaMemcpyDeviceToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, host, 8, cudaMemcpyDeviceToDevice), cudaErrorInvalidValue);
	/* A kind that is not a kind, at both ends of the range. */
	CHECK_EQ(cudaMemcpy(host, a, 8, (cudaMemcpyKind)5), cudaErrorInvalidValue);
	REASON_NAMES("kind");
	LAST_IS(cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, a, 8, (cudaMemcpyKind)-1), cudaErrorInvalidValue);

	/* A range that leaves the allocation, by size and by offset, on every
	 * side of the copy. */
	CHECK_EQ(cudaMemcpy(a, host, 64, cudaMemcpyHostToDevice), cudaSuccess);
	FAILS(cudaMemcpy((char *)a + 60, host, 8, cudaMemcpyHostToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(host, a, (size_t)-1, cudaMemcpyDeviceToHost), cudaErrorInvalidValue);
	FAILS(cudaMemcpy((char *)a + 56, b, 16, cudaMemcpyDeviceToDevice), cudaErrorInvalidValue);
	FAILS(cudaMemcpy(a, (char *)b + 56, 16, cudaMemcpyDefault), cudaErrorInvalidValue);
	FAILS(cudaMemset((char *)a + 63, 0, 2), cudaErrorInvalidValue);
	FAILS(cudaMemset(a, 0, 65), cudaErrorInvalidValue);
	/* A fill of an address that is not device memory at all. */
	FAILS(cudaMemset(host, 0, 8), cudaErrorInvalidValue);

	/* Free of what is not an allocation of the device. */
	FAILS(cudaFree(host), cudaErrorInvalidValue);
	FAILS(cudaFree((char *)a + 8), cudaErrorInvalidValue);
	FAILS(cudaFree(pinned), cudaErrorInvalidValue);
	FAILS(cudaFreeHost(a), cudaErrorInvalidValue);
	FAILS(cudaFreeHost(host), cudaErrorInvalidValue);

	/* Only the default stream exists. */
	FAILS(cudaMemcpyAsync(a, host, 8, cudaMemcpyHostToDevice,
	    (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);
	FAILS(cudaMemsetAsync(a, 0, 8, (cudaStream_t)(uintptr_t)0x10), cudaErrorInvalidResourceHandle);

	/* The failures above changed nothing: the allocations still work. */
	CHECK_EQ(cudaMemcpy(a, host, 64, cudaMemcpyHostToDevice), cudaSuccess);
	CHECK_EQ(cudaFree(a), cudaSuccess);
	CHECK_EQ(cudaFree(b), cudaSuccess);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	return (t_done("memory-errors"));
}
