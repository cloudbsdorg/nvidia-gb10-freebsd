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

/* One registered fat binary.  The handle is the first member, so the
 * handle the registration hands out is the address of the record and the
 * registration takes it back. */
struct cudart_fatbin {
	void *handle;
	unsigned members;
	/* The PTX member of the container, copied at the registration and
	 * ended with a NUL: it is the module image the driver loads. */
	char *ptx;
	size_t ptx_length;
	/* The module of the fat binary on each device, loaded on the first
	 * launch there. */
	CUmodule modules[CUDART_MAX_DEVICES];
	struct cudart_kernel **kernels;
	size_t kernel_count;
	size_t kernel_capacity;
};

_Static_assert(offsetof(struct cudart_fatbin, handle) == 0,
    "the handle must be first: the record is cast back from the handle");

/* The registration table and the lock that guards it. */
extern struct cudart_kernel *cudart_kernel_list;
extern unsigned cudart_kernel_total;
extern struct cudart_fatbin *cudart_fatbins[CUDART_MAX_FATBINS];
extern size_t cudart_fatbin_count;
extern pthread_mutex_t cudart_registry_lock;

/* The container of a fat binary (cudart_container.c): the members of it and
 * where its PTX image is.  The reason of a refusal is written to reason. */
int cudart_container_read(const void *data, unsigned *members_out,
    size_t *ptx_offset_out, size_t *ptx_length_out, char *reason,
    size_t reason_size);
/* The refusal of a fat binary, told to the user (cudart_container.c). */
void **cudart_fatbin_refused(const char *reason);

#endif
