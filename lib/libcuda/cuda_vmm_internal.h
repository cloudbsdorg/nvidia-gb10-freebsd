/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_vmm_internal.h - the virtual memory management calls: what the
 * shared code keeps (the reservations of addresses, the physical memory
 * and the mappings between them, with the rules of each call) and what a
 * provider offers (the address space, the memory and the page tables).
 *
 * A range that holds physical memory is an allocation of the registry like
 * any other (cuda_allocation, with its mapping attached), so the copies,
 * the fills and the queries about a pointer reach it by its address.
 */
#ifndef CUDA_NATIVE_CUDA_VMM_INTERNAL_H_
#define CUDA_NATIVE_CUDA_VMM_INTERNAL_H_

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "cuda_internal.h"

/* The first handle a physical allocation gets: the handles below it are
 * never handed out, so a small number is never a handle. */
#define CUDA_VMM_HANDLE_FIRST	0x100ULL

/*
 * What a provider offers.  The shared code owns the CUDA contract (the
 * arguments, the ownership, the ranges that may be mapped, the access of
 * each mapping); the provider owns the address space and the memory: the
 * nvrm provider reserves a range of the client's address space, makes
 * video memory and fills the page tables of the GPU, the fake provider
 * makes ordinary host memory under synthetic addresses.
 */
struct cuda_vmm_ops {
	/* The least size and the size that is best for a mapping, in
	 * bytes: a power of two, and the least divides the best. */
	CUresult (*granularity)(void *context, size_t *minimum,
	    size_t *recommended);
	/* Reserve bytes of addresses aligned to alignment.  The reservation
	 * is what the provider holds for it. */
	CUresult (*va_reserve)(void *context, size_t bytes, size_t alignment,
	    uint64_t *va, void **reservation);
	CUresult (*va_release)(void *reservation);
	/* Memory with no address: an object a mapping refers to. */
	CUresult (*phys_create)(void *context, size_t bytes, void **object);
	CUresult (*phys_release)(void *object);
	/* Map bytes of the object, from offset, at va of the reservation.
	 * The GPU may read and write through the mapping. */
	CUresult (*map)(void *reservation, uint64_t va, void *object,
	    uint64_t offset, size_t bytes, void **mapping);
	CUresult (*unmap)(void *mapping);
	/* What the GPU may do through the mapping: a CUmemAccess_flags. */
	CUresult (*protect)(void *mapping, unsigned access);
};

struct cuda_vmm_physical;

/* A range of addresses of one context. */
struct cuda_vmm_reservation {
	CUdeviceptr base;
	size_t bytes;
	struct CUctx_st *context;
	void *provider;
	/* The mappings in the range, one for each cuMemMap, by address. */
	struct cuda_vmm_mapping *maps;
	struct cuda_vmm_reservation *next;
};

/* refs counts both handle references and mappings. The handle can be
 * used only while at least one handle reference is outstanding. */
struct cuda_vmm_physical {
	CUmemGenericAllocationHandle handle;
	unsigned handle_refs;
	CUmemAllocationProp prop;
	size_t bytes;
	struct CUctx_st *context;
	void *object;
	unsigned refs;
	struct cuda_vmm_physical *next;
};

struct cuda_vmm_mapping {
	CUdeviceptr base;
	size_t bytes;
	uint64_t offset;	/* into the physical memory */
	struct cuda_vmm_reservation *reservation;
	struct cuda_vmm_physical *physical;
	void *provider;
	unsigned access;	/* a CUmemAccess_flags; atomic */
	struct cuda_vmm_mapping *next;
};

/* The lock of the reservations, the physical memory and the mappings.  It
 * is taken before the lock of the registry, never after it. */
extern pthread_mutex_t cuda_vmm_lock;

/* The result of an argument that does not hold, with its reason. */
CUresult cuda_vmm_refuse(CUresult result, const char *reason);
/* The calling thread's context and the virtual memory backend of its
 * provider, or the result that says why there is none. */
CUresult cuda_vmm_enter(struct CUctx_st **context, const cuda_vmm_ops **ops);
/* The properties of a physical allocation, checked: device memory of the
 * device of the context, not shared (cuda_vmm.c). */
CUresult cuda_vmm_prop_check(const struct CUctx_st *context,
    const CUmemAllocationProp *prop);
/* The least granularity of the memory of the context. */
CUresult cuda_vmm_minimum(const struct CUctx_st *context,
    const cuda_vmm_ops *ops, size_t *minimum);
/* A size that is a whole number of the least granularity of the context;
 * the reason says what the size is of. */
CUresult cuda_vmm_size_check(const struct CUctx_st *context,
    const cuda_vmm_ops *ops, size_t size, const char *what);

/* The reservation that holds [base, base + bytes), or null; the lock is
 * held. */
struct cuda_vmm_reservation *cuda_vmm_reservation_find(CUdeviceptr base,
    size_t bytes);
/* The physical memory a handle names, or null; the lock is held. */
struct cuda_vmm_physical *cuda_vmm_physical_find(
    CUmemGenericAllocationHandle handle);
/* Drop a reference of the physical memory; the memory goes with the last.
 * The lock is held. */
void cuda_vmm_physical_unref(struct cuda_vmm_physical *physical);

/* The access bit a write needs of a mapping (a CUmemAccess_flags has the
 * read bit below it). */
#define CUDA_VMM_ACCESS_WRITE	0x2U

/* The mapping of an allocation goes: the provider unmaps, the memory loses
 * a reference and the reservation forgets the range.  The first form takes
 * the lock, the second holds it. */
void cuda_vmm_discard(cuda_allocation *entry);
CUresult cuda_vmm_discard_locked(cuda_allocation *entry);
/* Whether the mapping of an allocation lets a call read it, or write it.
 * An allocation that is not a mapping always does. */
int cuda_vmm_access_ok(const cuda_allocation *entry, int write);
/* The access of the mapping of an allocation, a CUmemAccess_flags. */
unsigned cuda_vmm_access_get(const cuda_allocation *entry);
/* The reservations and the physical memory of a context that are left when
 * it goes. */
void cuda_vmm_drop_context(struct CUctx_st *context);

#ifdef CUDA_NATIVE_TESTING
/* A test makes the provider look as if it had no virtual memory backend. */
void cuda_vmm_test_no_backend(int on);
/* The fake backend fails its next count protect calls. */
void cuda_fake_vmm_fail_protect(unsigned count);
void cuda_fake_vmm_fail_unmap(unsigned count);
/* How many unmaps the fake backend was asked for. */
unsigned cuda_fake_vmm_unmap_calls(void);
/* What the calls hold now, for the leak checks: the ranges, the physical
 * memory and the mappings of every context. */
void cuda_vmm_test_counts(unsigned *reservations, unsigned *physical,
    unsigned *mappings);
#endif

/* The vmm backends of the provider tables. */
extern const cuda_vmm_ops cuda_fake_vmm_ops;
extern const cuda_vmm_ops cuda_nvrm_vmm_ops;

#endif
