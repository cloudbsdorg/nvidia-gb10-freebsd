/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of the registration contract share: the records of the fat
 * binaries and of the kernels, and the lock that guards them.  The concerns
 * are one file each: cudart_container.c (the container of a fat binary),
 * cudart_register.c (the registration itself), cudart_launch_config.c (the
 * configuration of a launch) and cudart_kernel.c (the lookups of a kernel).
 */
#ifndef CUDART_REGISTER_INTERNAL_H_
#define CUDART_REGISTER_INTERNAL_H_

#include <pthread.h>
#include <stddef.h>

#include <cuda.h>

#include "cudart_internal.h"

/* One registered kernel.  The list is in registration order. */
struct cudart_kernel {
	struct cudart_kernel *next;
	struct cudart_fatbin *fatbin;
	const void *host_stub;
	char *name;
	char *device_func;
	/* The driver function of the kernel on each device, resolved on the
	 * first launch there. */
	CUfunction functions[CUDART_MAX_DEVICES];
};

/* One registered device variable: the host shadow the program names it by,
 * and the name the module of the fat binary gives it. */
struct cudart_symbol {
	const void *host_var;
	char *name;
};

/* A compiled member of a fat binary, copied at the registration: the
 * cuda-native cubin for one architecture. */
struct cudart_cubin {
	unsigned sm;
	char *data;
	size_t length;
};

/* One registered fat binary.  The handle is the first member, so the
 * handle the registration hands out is the address of the record and the
 * registration takes it back. */
struct cudart_fatbin {
	void *handle;
	unsigned members;
	/* The PTX members of the container, copied at the registration and
	 * each ended with a NUL: the module image the driver loads is one of
	 * them.  Each says the capability it is for (75 for sm_75) and its
	 * suffix; zero when the container does not say. */
	struct cudart_ptx {
		char *data;
		size_t length;
		unsigned sm;
		char suffix;
	} ptx[CUDART_MAX_PTX];
	unsigned ptx_count;
	/* The cubin members, and the line that names every member. */
	struct cudart_cubin cubins[CUDART_MAX_CUBINS];
	unsigned cubin_count;
	char summary[CUDART_MEMBER_SUMMARY_MAX];
	/* The module of the fat binary on each device, loaded on the first
	 * launch there. */
	CUmodule modules[CUDART_MAX_DEVICES];
	struct cudart_kernel **kernels;
	size_t kernel_count;
	size_t kernel_capacity;
	struct cudart_symbol *symbols;
	size_t symbol_count;
	size_t symbol_capacity;
};

_Static_assert(offsetof(struct cudart_fatbin, handle) == 0,
    "the handle must be first: the record is cast back from the handle");

/* The registration table and the lock that guards it. */
extern struct cudart_kernel *cudart_kernel_list;
extern unsigned cudart_kernel_total;
extern struct cudart_fatbin *cudart_fatbins[CUDART_MAX_FATBINS];
extern size_t cudart_fatbin_count;
extern pthread_mutex_t cudart_registry_lock;

/* The module of a fat binary on a device, loaded on the first use there.
 * The caller holds cudart_registry_lock (cudart_kernel.c). */
cudaError_t cudart_fatbin_module(struct cudart_fatbin *fatbin, int device,
    CUmodule *module);
/* The device variables of a fat binary (cudart_symbol.c): the registration
 * of one, and the release of them all.  The registration is silent when
 * memory is out; a later lookup of the variable then fails as unknown. */
void cudart_symbol_register(void **handle, const void *host_var,
    const char *name);
void cudart_symbols_free(struct cudart_fatbin *record);

/* The container of a fat binary (cudart_container.c): the members of it,
 * where its PTX image is and which cubins it holds.  The reason of a refusal
 * is written to reason. */
int cudart_container_read(const void *data, struct cudart_container_info *info,
    char *reason, size_t reason_size);
/* The refusal of a fat binary, told to the user (cudart_container.c). */
void **cudart_fatbin_refused(const char *reason);

#endif
