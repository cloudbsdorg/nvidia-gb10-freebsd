/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The device variables of a registered fat binary.  The generated code of a
 * CUDA module registers each __device__ and __constant__ variable with the
 * host shadow that stands for it and the name the module gives it.  The
 * runtime keeps that pair beside the fat binary, so a variable lives and
 * dies with its fat binary and two fat binaries may define the same name.
 * A lookup loads the module on the current device, asks the driver for the
 * global of that name, and the copies are made through the driver on the
 * address it answers.
 *
 * The registry lock is held from the lookup to the end of the copy: the
 * copy is synchronous, and the unregistration of the fat binary cannot free
 * the module under it.
 */
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cudart_internal.h"
#include "cudart_register_internal.h"

/* The first room of the variables of a fat binary, and its growth. */
#define SYMBOL_FIRST_CAPACITY	8
#define SYMBOL_GROWTH		2

/* The attributes asked of the driver about the other end of a copy. */
#define ENDPOINT_ATTRIBUTES	1

/* A variable found: where it lives on the current device. */
struct symbol_site {
	CUdeviceptr address;
	size_t bytes;
};

/* The fat binary record of a handle, or NULL.  The lock is held. */
static struct cudart_fatbin *
fatbin_find(void **handle)
{
	size_t i;

	for (i = 0; i < cudart_fatbin_count; i++)
		if ((void **)cudart_fatbins[i] == handle)
			return (cudart_fatbins[i]);
	return (NULL);
}

/* The room for one more variable.  0, or -1 when memory is out. */
static int
symbols_grow(struct cudart_fatbin *record)
{
	struct cudart_symbol *symbols;
	size_t capacity;

	if (record->symbol_count < record->symbol_capacity)
		return (0);
	capacity = record->symbol_capacity == 0 ? SYMBOL_FIRST_CAPACITY :
	    record->symbol_capacity * SYMBOL_GROWTH;
	symbols = realloc(record->symbols, capacity * sizeof(*symbols));
	if (symbols == NULL)
		return (-1);
	record->symbols = symbols;
	record->symbol_capacity = capacity;
	return (0);
}

void
cudart_symbol_register(void **handle, const void *host_var, const char *name)
{
	struct cudart_fatbin *record;
	struct cudart_symbol *symbol;
	size_t i;
	char *copy;

	if (handle == NULL || host_var == NULL || name == NULL)
		return;
	pthread_mutex_lock(&cudart_registry_lock);
	record = fatbin_find(handle);
	if (record == NULL) {
		pthread_mutex_unlock(&cudart_registry_lock);
		return;
	}
	/* A second registration of a shadow names the variable again. */
	for (i = 0; i < record->symbol_count; i++)
		if (record->symbols[i].host_var == host_var) {
			copy = strdup(name);
			if (copy != NULL) {
				free(record->symbols[i].name);
				record->symbols[i].name = copy;
			}
			pthread_mutex_unlock(&cudart_registry_lock);
			return;
		}
	copy = strdup(name);
	if (copy == NULL || symbols_grow(record) != 0) {
		free(copy);
		pthread_mutex_unlock(&cudart_registry_lock);
		return;
	}
	symbol = &record->symbols[record->symbol_count++];
	symbol->host_var = host_var;
	symbol->name = copy;
	pthread_mutex_unlock(&cudart_registry_lock);
}

void
cudart_symbols_free(struct cudart_fatbin *record)
{
	size_t i;

	for (i = 0; i < record->symbol_count; i++)
		free(record->symbols[i].name);
	free(record->symbols);
	record->symbols = NULL;
	record->symbol_count = 0;
	record->symbol_capacity = 0;
}

/*
 * Find the variable a shadow stands for and its address on a device.  The
 * lock is held, and stays held: a success means the module is loaded and
 * owned by a registered fat binary.  Time: O(fat binaries x variables).
 */
static cudaError_t
symbol_locate(const void *shadow, int device, struct symbol_site *site)
{
	size_t f, s;
	CUmodule module = NULL;
	CUresult result;
	cudaError_t status;

	if (cudart_driver_api.cuModuleGetGlobal == NULL)
		return (cudart_fail(cudaErrorInvalidSymbol, "the driver "
		    "library has no cuModuleGetGlobal, so no device variable "
		    "can be found"));
	for (f = 0; f < cudart_fatbin_count; f++)
		for (s = 0; s < cudart_fatbins[f]->symbol_count; s++) {
			if (cudart_fatbins[f]->symbols[s].host_var != shadow)
				continue;
			status = cudart_fatbin_module(cudart_fatbins[f], device,
			    &module);
			if (status != cudaSuccess)
				return (status);
			result = cuModuleGetGlobal(&site->address, &site->bytes,
			    module, cudart_fatbins[f]->symbols[s].name);
			if (result == CUDA_ERROR_NOT_FOUND)
				return (cudart_fail(cudaErrorInvalidSymbol,
				    "the module of the variable holds no "
				    "global of its name"));
			if (result != CUDA_SUCCESS)
				return (cudart_driver_fail(result, "the driver "
				    "would not find the device variable"));
			return (cudaSuccess);
		}
	return (cudart_fail(cudaErrorInvalidSymbol, "the pointer is not the "
	    "host shadow of a variable of a registered module"));
}

/* Whether the driver holds the pointer as device memory of this library. */
static int
endpoint_is_device(const void *pointer)
{
	CUpointer_attribute list[ENDPOINT_ATTRIBUTES] = {
		CU_POINTER_ATTRIBUTE_MEMORY_TYPE
	};
	unsigned int type = 0;
	void *data[ENDPOINT_ATTRIBUTES] = { &type };

	if (cuPointerGetAttributes(ENDPOINT_ATTRIBUTES, list, data,
	    (CUdeviceptr)(uintptr_t)pointer) != CUDA_SUCCESS)
		return (0);
	return (type == CU_MEMORYTYPE_DEVICE);
}

/* The range of the copy lies inside the variable, without overflow. */
static cudaError_t
range_check(const struct symbol_site *site, size_t count, size_t offset)
{
	if (offset > site->bytes || count > site->bytes - offset)
		return (cudart_fail(cudaErrorInvalidValue, "the offset and "
		    "the count reach past the end of the device variable"));
	return (cudaSuccess);
}

/*
 * The first steps of every symbol call: the driver, the current device and
 * the lock.  On success the lock is held and the caller releases it.
 */
static cudaError_t
symbol_enter(const void *shadow, struct symbol_site *site)
{
	cudaError_t status;
	int device = 0;

	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(&device);
	if (status != cudaSuccess)
		return (status);
	pthread_mutex_lock(&cudart_registry_lock);
	status = symbol_locate(shadow, device, site);
	if (status != cudaSuccess)
		pthread_mutex_unlock(&cudart_registry_lock);
	return (status);
}

cudaError_t
cudaGetSymbolAddress(void **devPtr, const void *symbol)
{
	struct symbol_site site;
	cudaError_t status;

	if (devPtr == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the output pointer is null"));
	status = symbol_enter(symbol, &site);
	if (status != cudaSuccess)
		return (status);
	pthread_mutex_unlock(&cudart_registry_lock);
	*devPtr = (void *)(uintptr_t)site.address;
	return (cudaSuccess);
}

cudaError_t
cudaGetSymbolSize(size_t *size, const void *symbol)
{
	struct symbol_site site;
	cudaError_t status;

	if (size == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the size output pointer is null"));
	status = symbol_enter(symbol, &site);
	if (status != cudaSuccess)
		return (status);
	pthread_mutex_unlock(&cudart_registry_lock);
	*size = site.bytes;
	return (cudaSuccess);
}

static CUresult
symbol_transfer(CUdeviceptr address, void *dst, const void *src, size_t count,
    bool device_copy)
{
	if (dst == NULL) {
		if (device_copy)
			return (cuMemcpyDtoD(address, (CUdeviceptr)(uintptr_t)src,
			    count));
		return (cuMemcpyHtoD(address, src, count));
	}
	if (device_copy)
		return (cuMemcpyDtoD((CUdeviceptr)(uintptr_t)dst, address,
		    count));
	return (cuMemcpyDtoH(dst, address, count));
}

/* The symbol is the source when dst is set, or the destination when src is set. */
static cudaError_t
symbol_copy(void *dst, const void *src, const void *symbol, size_t count,
    size_t offset, cudaMemcpyKind kind)
{
	struct symbol_site site;
	const void *endpoint = dst != NULL ? dst : src;
	cudaMemcpyKind host_kind = dst != NULL ?
	    cudaMemcpyDeviceToHost : cudaMemcpyHostToDevice;
	cudaError_t status;
	CUresult result = CUDA_SUCCESS;
	bool device_copy;

	if (endpoint == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the other endpoint of the symbol copy is null"));
	if (kind != cudaMemcpyDefault && kind != host_kind &&
	    kind != cudaMemcpyDeviceToDevice)
		return (cudart_fail(cudaErrorInvalidMemcpyDirection,
		    "the copy direction does not match the device variable"));
	status = symbol_enter(symbol, &site);
	if (status != cudaSuccess)
		return (status);
	status = range_check(&site, count, offset);
	if (status == cudaSuccess && count > 0) {
		device_copy = kind == cudaMemcpyDeviceToDevice ||
		    (kind == cudaMemcpyDefault && endpoint_is_device(endpoint));
		result = symbol_transfer(site.address + offset, dst, src, count,
		    device_copy);
	}
	pthread_mutex_unlock(&cudart_registry_lock);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not copy "
		    "the device variable"));
	return (status);
}

cudaError_t
cudaMemcpyToSymbol(const void *symbol, const void *src, size_t count,
    size_t offset, cudaMemcpyKind kind)
{
	return (symbol_copy(NULL, src, symbol, count, offset, kind));
}

cudaError_t
cudaMemcpyFromSymbol(void *dst, const void *symbol, size_t count,
    size_t offset, cudaMemcpyKind kind)
{
	return (symbol_copy(dst, NULL, symbol, count, offset, kind));
}
