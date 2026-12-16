/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptr_register_test.c - the registered host memory: the arguments of the two
 * calls, what a registration is good for and what happens when several
 * threads register one range at once.
 *
 * The file is part of the translation unit of ptr_test.c, which includes it
 * after the fixtures it shares with it: it is not a program of its own and
 * it does not compile alone.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "t.h"

static void
check_register_arguments(void)
{
	unsigned char buffer[BYTES], *heap = malloc(BYTES);
	void *p = NULL;

	CHECK_EQ(cuMemHostRegister(NULL, BYTES, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(buffer, 0, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(buffer, (size_t)-1, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(buffer, BYTES, 0x80),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(buffer, BYTES, CU_MEMHOSTREGISTER_DEVICEMAP),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "DEVICEMAP") != NULL);
	CHECK_EQ(cuMemHostRegister(buffer, BYTES, CU_MEMHOSTREGISTER_IOMEMORY),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemHostUnregister(NULL), CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(cuMemHostUnregister(buffer),
	    CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED, 712);
	CHECK_EQ(CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED, 713);
	/* Overlap: with registered memory, with memory of cuMemHostAlloc. */
	CHECK_EQ(cuMemHostRegister(heap, BYTES, CU_MEMHOSTREGISTER_PORTABLE |
	    CU_MEMHOSTREGISTER_READ_ONLY), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostRegister(heap, BYTES, 0),
	    CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
	CHECK_EQ(cuMemHostRegister(heap + BYTES - 1, 1, 0),
	    CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
	CHECK_EQ(cuMemHostRegister(heap + 1, 1, 0),
	    CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
	/* The address must be the one of the registration. */
	CHECK_EQ(cuMemHostUnregister(heap + 1),
	    CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(cuMemHostAlloc(&p, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostRegister(p, BYTES, 0),
	    CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
	CHECK_EQ(cuMemHostUnregister(p), CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemFreeHost") != NULL);
	CHECK_EQ(cuMemFreeHost(p), CUDA_SUCCESS);
	/* The memory is the caller's: a free of it is refused. */
	CHECK_EQ(cuMemFreeHost(heap), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemHostUnregister") != NULL);
	CHECK_EQ(cuMemHostUnregister(heap), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(heap), CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(cuMemHostRegister(heap, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(heap), CUDA_SUCCESS);
	free(heap);
}

/* Registered and never unregistered: it goes with the context. */
static unsigned char leftover[BYTES];

static void
check_register_use(void)
{
	unsigned char *heap = malloc(BYTES), *back = malloc(BYTES);
	CUdeviceptr d = 0, host_as_device = 0;
	CUcontext owner = NULL;
	unsigned int type = 0;
	void *host = NULL;

	memset(heap, PATTERN, BYTES);
	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostRegister(heap, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(d, heap, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(back, d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(memcmp(heap, back, BYTES), 0);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
	    (CUdeviceptr)(uintptr_t)heap + INSIDE, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_MEMORYTYPE_HOST);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_HOST_POINTER,
	    (CUdeviceptr)(uintptr_t)heap + INSIDE, &host), CUDA_SUCCESS);
	CHECK(host == heap + INSIDE);
	/* No device address: the memory is not mapped for the device. */
	host_as_device = 1;
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_DEVICE_POINTER,
	    (CUdeviceptr)(uintptr_t)heap, &host_as_device), CUDA_SUCCESS);
	CHECK_EQ(host_as_device, 0);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_CONTEXT, (CUdeviceptr)(uintptr_t)heap,
	    &owner), CUDA_SUCCESS);
	CHECK(owner == ctx);
	/* The device has it neither mapped nor open. */
	{
		int mapped = -1;
		unsigned int access = 99;

		CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MAPPED,
		    (CUdeviceptr)(uintptr_t)heap, &mapped), CUDA_SUCCESS);
		CHECK_EQ(mapped, 0);
		CHECK_EQ(one(CU_POINTER_ATTRIBUTE_ACCESS_FLAGS,
		    (CUdeviceptr)(uintptr_t)heap, &access), CUDA_SUCCESS);
		CHECK_EQ(access, CU_MEM_ACCESS_FLAGS_PROT_NONE);
	}
	/* Registered memory holds no device address: the address 0 and the
	 * small addresses are still nothing. */
	CHECK_EQ(cuMemFree(0), CUDA_ERROR_INVALID_VALUE);
	CHECK(cuda_registry_take(0) == NULL);
	CHECK_EQ(cuMemcpyDtoH(back, 0, 1), CUDA_ERROR_INVALID_VALUE);
	/* A copy from the registered range holds it, and may not run past it. */
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back,
	    (CUdeviceptr)(uintptr_t)heap, BYTES, NULL), CUDA_SUCCESS);
	CHECK_EQ(memcmp(heap, back, BYTES), 0);
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back,
	    (CUdeviceptr)(uintptr_t)heap, BYTES + 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "past the end") != NULL);
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)heap + 8,
	    (CUdeviceptr)(uintptr_t)back, BYTES, NULL), CUDA_ERROR_INVALID_VALUE);
	/* A count of nothing is nothing, whatever the addresses. */
	CHECK_EQ(cuMemcpyAsync(BOGUS_ADDRESS, BOGUS_ADDRESS + 8, 0, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(back, INSIDE, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostUnregister(heap), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
	    (CUdeviceptr)(uintptr_t)heap, &type), CUDA_ERROR_INVALID_VALUE);
	/* A registration the context takes with it when it goes. */
	CHECK_EQ(cuMemHostRegister(leftover, sizeof(leftover), 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	free(back);
	free(heap);
}

/* Threads that register one range at once: one of them wins. */
#define REGISTER_THREADS 4
static unsigned char contended[BYTES];
static int register_wins[REGISTER_THREADS];
static pthread_barrier_t register_start;

static void *
register_main(void *argument)
{
	int *win = argument;

	(void)cuCtxSetCurrent(ctx);
	(void)pthread_barrier_wait(&register_start);
	*win = cuMemHostRegister(contended, sizeof(contended), 0) == CUDA_SUCCESS;
	return (NULL);
}

static void
check_register_threads(void)
{
	pthread_t threads[REGISTER_THREADS];
	int i, wins = 0;

	CHECK_EQ(pthread_barrier_init(&register_start, NULL, REGISTER_THREADS), 0);
	for (i = 0; i < REGISTER_THREADS; i++)
		CHECK_EQ(pthread_create(&threads[i], NULL, register_main,
		    &register_wins[i]), 0);
	for (i = 0; i < REGISTER_THREADS; i++) {
		CHECK_EQ(pthread_join(threads[i], NULL), 0);
		wins += register_wins[i];
	}
	CHECK_EQ(wins, 1);
	CHECK_EQ(cuMemHostUnregister(contended), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(contended),
	    CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(pthread_barrier_destroy(&register_start), 0);
}
