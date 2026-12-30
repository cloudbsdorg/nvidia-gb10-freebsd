/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * free_race_test.c - cudaFree and cudaFreeHost forget the record of an
 * allocation before the driver frees the memory.  Once the memory is free
 * another thread can be given the same address; the record that thread makes
 * must survive the end of the first call.  A hook that runs right after the
 * driver freed the memory plays that thread: it allocates again, and the
 * table of the runtime must hold that allocation when the first call
 * returns.  A free of an address nothing was recorded for takes nothing.  The
 * sources of libcuda and of libcudart are compiled into this program.
 */
#include <stdint.h>
#include <string.h>

#include "stream_waiter.h"

extern void (*cudart_after_free_hook)(void);
extern size_t cudart_allocation_count(void);
extern void cudart_test_record(uintptr_t base, size_t size, int device);
extern int cudart_test_unrecord(uintptr_t base);
extern size_t cudart_test_size(uintptr_t base);

enum { BYTES = 256, OTHER = 0x1000, UNKNOWN = 0x2000 };

static uintptr_t reused;
static int hook_runs;

/* The thread that is given the address the first call just freed records its
 * allocation there, and a third allocation is freed at the same time: the
 * table moves its last record (the new one) into the slot of the freed one,
 * in front of the record that the first call still has to forget. */
static void
record_reused(void)
{
	hook_runs++;
	cudart_test_record(reused, 2 * BYTES, 0);
	CHECK_EQ(cudart_test_unrecord(OTHER), 1);
}

/* The first call forgets its own record, not the one of the allocation that
 * got the same address: the record that stays is the one of the new memory
 * (twice the size). */
static void
check_device(void)
{
	void *first = NULL;
	size_t before = cudart_allocation_count();

	cudart_test_record(OTHER, BYTES, 0);
	CHECK_EQ(cudaMalloc(&first, BYTES), cudaSuccess);
	reused = (uintptr_t)first;
	CHECK_EQ(cudart_test_size(reused), BYTES);
	cudart_after_free_hook = record_reused;
	hook_runs = 0;
	CHECK_EQ(cudaFree(first), cudaSuccess);
	cudart_after_free_hook = NULL;
	CHECK_EQ(hook_runs, 1);
	CHECK_EQ(cudart_allocation_count(), before + 1);
	CHECK_EQ(cudart_test_size(reused), 2 * BYTES);
	CHECK_EQ(cudart_test_unrecord(reused), 1);
	CHECK_EQ(cudart_allocation_count(), before);
}

static void
check_host(void)
{
	void *first = NULL, *alias = NULL;
	size_t before = cudart_allocation_count();

	cudart_test_record(OTHER, BYTES, 0);
	CHECK_EQ(cudaHostAlloc(&first, BYTES, cudaHostAllocMapped), cudaSuccess);
	CHECK_EQ(cudaHostGetDevicePointer(&alias, first, 0), cudaSuccess);
	if (alias == first) {	/* one address for both: no alias is recorded */
		CHECK_EQ(cudaFreeHost(first), cudaSuccess);
		CHECK_EQ(cudart_test_unrecord(OTHER), 1);
		return;
	}
	reused = (uintptr_t)alias;
	CHECK_EQ(cudart_test_size(reused), BYTES);
	cudart_after_free_hook = record_reused;
	hook_runs = 0;
	CHECK_EQ(cudaFreeHost(first), cudaSuccess);
	cudart_after_free_hook = NULL;
	CHECK_EQ(hook_runs, 1);
	CHECK_EQ(cudart_test_size(reused), 2 * BYTES);
	CHECK_EQ(cudart_test_unrecord(reused), 1);
	CHECK_EQ(cudart_allocation_count(), before);
}

/* An address nothing was recorded for: the call fails and the table keeps
 * what it has. */
static void
check_invalid(void)
{
	void *pointer = NULL;
	int stack_object = 0;
	size_t before = cudart_allocation_count();

	CHECK_EQ(cudaMalloc(&pointer, BYTES), cudaSuccess);
	CHECK(cudaFree(&stack_object) != cudaSuccess);
	CHECK_EQ(cudart_allocation_count(), before + 1);
	CHECK_EQ(cudaFree(pointer), cudaSuccess);
	CHECK_EQ(cudart_allocation_count(), before);
}

/* The driver answers the free with an error of its own (it does not know the
 * address): nothing was freed, so the record taken out goes back, with its
 * size, and the caller gets the error of the driver.  A record is planted at
 * an address the driver never made. */
static void
check_refused(void)
{
	size_t before = cudart_allocation_count();

	cudart_test_record(UNKNOWN, BYTES, 0);
	CHECK_EQ(cudart_allocation_count(), before + 1);
	/* the refusal is the driver's: only it answers invalid-value for an
	 * address it did not make (the runtime has no such check) */
	CHECK_EQ(cudaFree((void *)UNKNOWN), cudaErrorInvalidValue);
	CHECK_EQ(cudart_allocation_count(), before + 1);
	CHECK_EQ(cudart_test_size(UNKNOWN), BYTES);
	CHECK_EQ(cudart_test_unrecord(UNKNOWN), 1);
	CHECK_EQ(cudart_allocation_count(), before);
	/* the pinned memory path: a host address the driver does not know has
	 * no alias, so no record is taken and the planted one stays */
	cudart_test_record(UNKNOWN, BYTES, 0);
	CHECK(cudaFreeHost((void *)UNKNOWN) != cudaSuccess);
	CHECK_EQ(cudart_test_unrecord(UNKNOWN), 1);
	CHECK_EQ(cudart_allocation_count(), before);
}

int
main(void)
{
	check_device();
	check_host();
	check_invalid();
	check_refused();
	return (t_done("Free records: the record goes before the memory"));
}
