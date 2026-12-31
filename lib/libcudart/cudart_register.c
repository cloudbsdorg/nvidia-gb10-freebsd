/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registration contract of clang's CUDA mode.  The generated code of a
 * CUDA module registers its fat binary, registers every kernel of it with
 * the host stub that stands for the kernel on the host, and then launches
 * the kernel through that stub.  The runtime keeps the registrations, copies
 * the PTX image of each fat binary, and loads it as a driver module on the
 * first launch on a device, so a launch is answered by the driver function
 * of its kernel.
 *
 * This file holds the registration itself: the fat binary, the kernels and
 * the variables, the surfaces and the textures the generated code declares.
 * The concerns of the registration live in their own files;
 * cudart_register_internal.h names them.
 */
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cnfatbin.h"
#include "cudart_internal.h"
#include "cudart_register_internal.h"

/* The wrapper clang's generated code hands to the registration. */
struct cudart_fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

#define CUDART_FATBIN_WRAPPER_MAGIC 0x466243b1

struct cudart_kernel *cudart_kernel_list;
unsigned cudart_kernel_total;
struct cudart_fatbin *cudart_fatbins[CUDART_MAX_FATBINS];
size_t cudart_fatbin_count;
pthread_mutex_t cudart_registry_lock = PTHREAD_MUTEX_INITIALIZER;

static void
cubins_free(struct cudart_fatbin *record)
{
	unsigned i;

	for (i = 0; i < record->cubin_count; i++)
		free(record->cubins[i].data);
	record->cubin_count = 0;
}

/* The record of a fat binary, from the handle it was given. */
static struct cudart_fatbin *
fatbin_from_handle(void **handle)
{
	return ((struct cudart_fatbin *)handle);
}

/* Copy the cubin members of a container into the record, so that they
 * outlive the memory the wrapper points at.  0, or -1 when memory is out;
 * then nothing is left allocated. */
static int
cubins_copy(struct cudart_fatbin *record, const void *data,
    const struct cudart_container_info *info)
{
	unsigned i;

	for (i = 0; i < info->cubin_count; i++) {
		struct cudart_cubin *c = &record->cubins[i];

		c->data = malloc(info->cubins[i].length);
		if (c->data == NULL) {
			cubins_free(record);
			return (-1);
		}
		memcpy(c->data, (const char *)data + info->cubins[i].offset,
		    info->cubins[i].length);
		c->length = info->cubins[i].length;
		c->sm = info->cubins[i].sm;
		record->cubin_count = i + 1;
	}
	return (0);
}

static void
ptx_free(struct cudart_fatbin *record)
{
	for (unsigned i = 0; i < record->ptx_count; i++)
		free(record->ptx[i].data);
	record->ptx_count = 0;
}

/* Copy every PTX member into the record, each ended with a NUL. */
static int
ptx_copy(struct cudart_fatbin *record, const void *data, const struct cudart_container_info *info)
{
	for (unsigned i = 0; i < info->ptx_count; i++) {
		const struct cudart_ptx_ref *ref = &info->ptx[i];
		struct cudart_ptx *copy = &record->ptx[i];

		copy->data = malloc(ref->length + 1);
		if (copy->data == NULL) {
			ptx_free(record);
			return (-1);
		}
		memcpy(copy->data, (const char *)data + ref->offset, ref->length);
		copy->data[ref->length] = '\0';
		copy->length = ref->length;
		copy->sm = ref->sm;
		copy->suffix = ref->suffix;
		record->ptx_count = i + 1;
	}
	return (0);
}

void **
__cudaRegisterFatBinary(void *wrapper_pointer)
{
	struct cudart_fatbin_wrapper *wrapper = wrapper_pointer;
	struct cudart_fatbin *record;
	struct cudart_container_info info;
	unsigned members;
	char reason[128];

	if (wrapper == NULL || wrapper->magic != CUDART_FATBIN_WRAPPER_MAGIC)
		return (cudart_fatbin_refused(
		    "the fat binary wrapper is not one of ours"));
	if (wrapper->data == NULL)
		return (cudart_fatbin_refused("the fat binary carries no data"));
	if (cudart_container_read(wrapper->data, &info, reason,
	    sizeof(reason)) != 0)
		return (cudart_fatbin_refused(reason));
	members = info.members;

	pthread_mutex_lock(&cudart_registry_lock);
	if (cudart_fatbin_count >= CUDART_MAX_FATBINS) {
		pthread_mutex_unlock(&cudart_registry_lock);
		return (cudart_fatbin_refused("the runtime holds as many fat "
		    "binaries as it can"));
	}
	record = calloc(1, sizeof(*record));
	if (record == NULL) {
		pthread_mutex_unlock(&cudart_registry_lock);
		return (cudart_fatbin_refused("host memory is exhausted"));
	}
	record->members = members;
	memcpy(record->summary, info.summary, sizeof(record->summary));
	if (cubins_copy(record, wrapper->data, &info) != 0) {
		free(record);
		pthread_mutex_unlock(&cudart_registry_lock);
		return (cudart_fatbin_refused("host memory is exhausted"));
	}
	if (ptx_copy(record, wrapper->data, &info) != 0) {
		cubins_free(record);
		free(record);
		pthread_mutex_unlock(&cudart_registry_lock);
		return (cudart_fatbin_refused("host memory is exhausted"));
	}
	cudart_fatbins[cudart_fatbin_count++] = record;
	pthread_mutex_unlock(&cudart_registry_lock);
	cudart_trace_fatbin(members);
	return (&record->handle);
}

void
__cudaRegisterFatBinaryEnd(void **handle)
{
	/* Every kernel of the fat binary is registered by the time the
	 * registration ends; the runtime keeps the registration as it is. */
	cudart_trace_handle("register_fatbin_end", handle);
}

void
__cudaUnregisterFatBinary(void **handle)
{
	struct cudart_fatbin *record;
	size_t index, i;

	cudart_trace_handle("unregister_fatbin", handle);
	if (handle == NULL)
		return;
	pthread_mutex_lock(&cudart_registry_lock);
	for (index = 0; index < cudart_fatbin_count; index++)
		if (cudart_fatbins[index] == fatbin_from_handle(handle))
			break;
	if (index == cudart_fatbin_count) {
		pthread_mutex_unlock(&cudart_registry_lock);
		return;
	}
	record = cudart_fatbins[index];
	for (i = index + 1; i < cudart_fatbin_count; i++)
		cudart_fatbins[i - 1] = cudart_fatbins[i];
	cudart_fatbin_count--;
	for (i = 0; i < record->kernel_count; i++) {
		struct cudart_kernel *previous = NULL;
		struct cudart_kernel *current = cudart_kernel_list;

		cudart_trace_function("unregister_function",
		    record->kernels[i]->name, 1);
		while (current != NULL) {
			if (current == record->kernels[i]) {
				if (previous == NULL)
					cudart_kernel_list = current->next;
				else
					previous->next = current->next;
				free(current->name);
				free(current->device_func);
				free(current);
				cudart_kernel_total--;
				break;
			}
			previous = current;
			current = current->next;
		}
	}
	for (i = 0; i < CUDART_MAX_DEVICES; i++)
		if (record->modules[i] != NULL)
			(void)cuModuleUnload(record->modules[i]);
	free(record->kernels);
	cudart_symbols_free(record);
	ptx_free(record);
	cubins_free(record);
	free(record);
	pthread_mutex_unlock(&cudart_registry_lock);
}

/* #lizard forgives -- clang's CUDA registration ABI passes exactly ten arguments */
int
__cudaRegisterFunction(void **handle, const void *host_func,
    const char *device_func, const char *device_name, int thread_limit,
    void *tid, void *bid, void *block_dim, void *grid_dim, void *word_size)
{
	struct cudart_fatbin *record = NULL;
	struct cudart_kernel *kernel;
	const char *name;
	size_t i, capacity;

	(void)thread_limit;
	(void)tid;
	(void)bid;
	(void)block_dim;
	(void)grid_dim;
	(void)word_size;
	if (handle == NULL) {
		cudart_trace_function("register_function",
		    device_name != NULL ? device_name : device_func, 0);
		return (1);
	}

	pthread_mutex_lock(&cudart_registry_lock);
	for (i = 0; i < cudart_fatbin_count; i++)
		if (cudart_fatbins[i] == fatbin_from_handle(handle)) {
			record = cudart_fatbins[i];
			break;
		}
	if (record == NULL || cudart_kernel_total >= CUDART_MAX_KERNELS) {
		pthread_mutex_unlock(&cudart_registry_lock);
		return (1);
	}
	/* The room for the kernel is made before the kernel is made, so a
	 * failure leaves the registration as it was. */
	if (record->kernel_count == record->kernel_capacity) {
		struct cudart_kernel **kernels;

		capacity = record->kernel_capacity == 0 ? 4 :
		    record->kernel_capacity * 2;
		kernels = realloc(record->kernels, capacity * sizeof(*kernels));
		if (kernels == NULL) {
			pthread_mutex_unlock(&cudart_registry_lock);
			return (1);
		}
		record->kernels = kernels;
		record->kernel_capacity = capacity;
	}
	kernel = calloc(1, sizeof(*kernel));
	if (kernel == NULL) {
		pthread_mutex_unlock(&cudart_registry_lock);
		return (1);
	}
	/* The name of the kernel is the one the fat binary gives it; the
	 * device function name is the same name in the form the driver
	 * uses. */
	name = device_name != NULL ? device_name : device_func;
	if (name == NULL)
		name = "";
	kernel->name = strdup(name);
	if (kernel->name == NULL) {
		free(kernel);
		pthread_mutex_unlock(&cudart_registry_lock);
		return (1);
	}
	kernel->device_func = device_func != NULL ? strdup(device_func) : NULL;
	if (device_func != NULL && kernel->device_func == NULL) {
		free(kernel->name);
		free(kernel);
		pthread_mutex_unlock(&cudart_registry_lock);
		return (1);
	}
	kernel->fatbin = record;
	kernel->host_stub = host_func;
	/* The list keeps the order of the registration. */
	if (cudart_kernel_list == NULL) {
		cudart_kernel_list = kernel;
	} else {
		struct cudart_kernel *last = cudart_kernel_list;

		while (last->next != NULL)
			last = last->next;
		last->next = kernel;
	}
	cudart_kernel_total++;
	record->kernels[record->kernel_count++] = kernel;
	pthread_mutex_unlock(&cudart_registry_lock);
	cudart_trace_function("register_function", kernel->name, 1);
	return (0);
}

void
__cudaRegisterVar(void **handle, void *host_var, const char *device_address,
    const char *device_name, int external, size_t size, int constant,
    int global)
{
	(void)external;
	(void)size;
	(void)constant;
	(void)global;
	/* The driver module holds the variable under the name the device code
	 * gives it; the runtime keeps the host shadow that stands for it. */
	cudart_symbol_register(handle, host_var,
	    device_address != NULL ? device_address : device_name);
}

void
__cudaRegisterManagedVar(void **handle, void *host_var,
    const char *device_address, const char *device_name, size_t size,
    int flags)
{
	(void)handle;
	(void)host_var;
	(void)device_address;
	(void)device_name;
	(void)size;
	(void)flags;
}

void
__cudaRegisterSurface(void **handle, void *host_var,
    const char *device_address, const char *device_name, int external,
    int dim)
{
	(void)handle;
	(void)host_var;
	(void)device_address;
	(void)device_name;
	(void)external;
	(void)dim;
}

void
__cudaRegisterTexture(void **handle, void *host_var,
    const char *device_address, const char *device_name, int normalized,
    int external, int dim)
{
	(void)handle;
	(void)host_var;
	(void)device_address;
	(void)device_name;
	(void)normalized;
	(void)external;
	(void)dim;
}
