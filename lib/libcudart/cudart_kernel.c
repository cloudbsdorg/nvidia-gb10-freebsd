/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The lookups of a registered kernel: the name of the kernel behind a host
 * stub, the driver function of the kernel on a device, and the counts the
 * tool reports.
 */
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>

#include <cuda.h>

#include "cnfatbin.h"
#include "cudart_internal.h"
#include "cudart_register_internal.h"

const char *
cudart_kernel_lookup(const void *host_stub)
{
	/* The name is copied out under the lock: the registration of a
	 * kernel can be taken away by another thread, and the caller must
	 * not read a name that is gone. */
	static _Thread_local char buffer[256];
	struct cudart_kernel *kernel;
	int found = 0;

	pthread_mutex_lock(&cudart_registry_lock);
	for (kernel = cudart_kernel_list; kernel != NULL; kernel = kernel->next)
		if (kernel->host_stub == host_stub) {
			if (strlen(kernel->name) < sizeof(buffer)) {
				memcpy(buffer, kernel->name,
				    strlen(kernel->name) + 1);
				found = 1;
			}
			break;
		}
	pthread_mutex_unlock(&cudart_registry_lock);
	return (found ? buffer : NULL);
}

/* The refusal when no member of the fat binary fits the device: the device, the members, why the PTX it holds does not fit, and the way out;
 * the advice at the end is never the part that is cut. */
static cudaError_t
no_image_for(const struct cudart_fatbin *fatbin, unsigned sm, const struct cnfatbin_candidate *list, size_t count)
{
	char notes[256], head[96], tail[640], text[CUDART_REASON_BYTES];
	size_t n_notes = cnfatbin_ptx_notes(list, count, sm, notes, sizeof(notes));

	snprintf(head, sizeof(head), "the fat binary of the kernel has no image for the device (sm_%u): it holds [", sm);
	snprintf(tail, sizeof(tail), "]%s%s; the driver loads the cubin compiled for the device or PTX of its capability or of an older "
	    "one, and never an image of another generation; compile with --cuda-gpu-arch=sm_%u or --cuda-include-ptx=sm_%u (or your "
	    "arch, or PTX of an older capability)", n_notes != 0 ? "; " : "", notes, sm, sm);
	cnfatbin_fit_reason(text, sizeof(text), head, fatbin->summary[0] != '\0' ? fatbin->summary : "no members", tail);
	return (cudart_fail(cudaErrorNoKernelImageForDevice, text));
}

/*
 * The image of a fat binary the driver loads on a device: the cuda-native
 * cubin compiled for the architecture of the device, else the PTX member,
 * else nothing.  A refusal names the architecture and the members the fat
 * binary holds.  Time: O(cubins).  Space: O(1).
 */
static cudaError_t
image_for_device(const struct cudart_fatbin *fatbin, int device,
    const void **image)
{
	int major = 0, minor = 0;
	unsigned sm, i;
	char text[CUDART_MEMBER_SUMMARY_MAX + 256];
	int known = cuDeviceGetAttribute(&major,
	    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, device) ==
	    CUDA_SUCCESS && cuDeviceGetAttribute(&minor,
	    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, device) ==
	    CUDA_SUCCESS;

	sm = known ? (unsigned)(major * 10 + minor) : 0;
	/* The one rule of cnfatbin_select, which libcuda asks too: the cubin of
	 * the device, else PTX of its capability or an older one (a container
	 * that does not say what its PTX is for, sm 0, leaves the choice to the
	 * driver); a device whose capability is not known takes no cubin and
	 * any PTX. */
	{
		struct cnfatbin_candidate list[CUDART_MAX_CUBINS + CUDART_MAX_PTX];
		size_t n = 0, chosen;

		for (i = 0; i < fatbin->cubin_count; i++)
			list[n++] = (struct cnfatbin_candidate){ 1, fatbin->cubins[i].sm, 0 };
		for (i = 0; i < fatbin->ptx_count; i++)
			list[n++] = (struct cnfatbin_candidate){ 0, fatbin->ptx[i].sm, fatbin->ptx[i].suffix };
		chosen = cnfatbin_select(list, n, known ? sm : UINT_MAX);
		if (chosen != CNFATBIN_NO_CANDIDATE) {
			*image = chosen < fatbin->cubin_count ? fatbin->cubins[chosen].data :
			    fatbin->ptx[chosen - fatbin->cubin_count].data;
			return (cudaSuccess);
		}
		if (!known) {
			snprintf(text, sizeof(text), "the compute capability of the device could not be read, so no cubin of the fat binary "
			    "can be chosen, and it holds no PTX [%s]", fatbin->summary[0] != '\0' ? fatbin->summary : "no members");
			return (cudart_fail(cudaErrorNoKernelImageForDevice, text));
		}
		return (no_image_for(fatbin, sm, list, n));
	}
}

cudaError_t
cudart_fatbin_module(struct cudart_fatbin *fatbin, int device, CUmodule *module)
{
	const void *image = NULL;
	cudaError_t status;
	CUresult result;

	if (fatbin->modules[device] == NULL) {
		CUmodule loaded = NULL;

		status = image_for_device(fatbin, device, &image);
		if (status != cudaSuccess)
			return (status);
		result = cuModuleLoadData(&loaded, image);
		if (result != CUDA_SUCCESS)
			return (cudart_driver_fail(result,
			    "the driver did not load the module of the fat "
			    "binary"));
		fatbin->modules[device] = loaded;
	}
	*module = fatbin->modules[device];
	return (cudaSuccess);
}

cudaError_t
cudart_kernel_function(const void *host_stub, int device, CUfunction *function)
{
	struct cudart_kernel *kernel;
	cudaError_t status = cudaSuccess;
	CUmodule module = NULL;
	CUresult result;

	if (device < 0 || device >= CUDART_MAX_DEVICES)
		return (cudart_fail(cudaErrorInvalidDevice,
		    "the device ordinal is outside the devices the runtime "
		    "holds"));
	pthread_mutex_lock(&cudart_registry_lock);
	for (kernel = cudart_kernel_list; kernel != NULL; kernel = kernel->next)
		if (kernel->host_stub == host_stub)
			break;
	if (kernel == NULL) {
		pthread_mutex_unlock(&cudart_registry_lock);
		return (cudart_fail(cudaErrorInvalidDeviceFunction,
		    "the host stub names no registered kernel; the runtime "
		    "cannot launch it"));
	}
	if (kernel->functions[device] != NULL) {
		*function = kernel->functions[device];
		pthread_mutex_unlock(&cudart_registry_lock);
		return (cudaSuccess);
	}
	status = cudart_fatbin_module(kernel->fatbin, device, &module);
	if (status != cudaSuccess) {
		pthread_mutex_unlock(&cudart_registry_lock);
		return (status);
	}
	result = cuModuleGetFunction(function, module, kernel->name);
	if (result == CUDA_ERROR_NOT_FOUND && kernel->device_func != NULL &&
	    strcmp(kernel->device_func, kernel->name) != 0)
		result = cuModuleGetFunction(function, module,
		    kernel->device_func);
	if (result != CUDA_SUCCESS)
		status = cudart_driver_fail(result,
		    "the module holds no function of the name of the kernel");
	else
		kernel->functions[device] = *function;
	pthread_mutex_unlock(&cudart_registry_lock);
	return (status);
}

void
cudart_modules_drop_device(int device)
{
	struct cudart_kernel *kernel;
	size_t i;

	if (device < 0 || device >= CUDART_MAX_DEVICES)
		return;
	pthread_mutex_lock(&cudart_registry_lock);
	for (kernel = cudart_kernel_list; kernel != NULL; kernel = kernel->next)
		kernel->functions[device] = NULL;
	for (i = 0; i < cudart_fatbin_count; i++)
		if (cudart_fatbins[i]->modules[device] != NULL) {
			(void)cuModuleUnload(cudart_fatbins[i]->modules[device]);
			cudart_fatbins[i]->modules[device] = NULL;
		}
	pthread_mutex_unlock(&cudart_registry_lock);
}

unsigned
cudart_kernel_count(void)
{
	unsigned count;

	pthread_mutex_lock(&cudart_registry_lock);
	count = cudart_kernel_total;
	pthread_mutex_unlock(&cudart_registry_lock);
	return (count);
}

int
cudart_kernel_name_at(unsigned index, char *buffer, size_t size)
{
	struct cudart_kernel *kernel;
	unsigned position = 0;
	int found = 0;

	if (buffer == NULL || size == 0)
		return (0);
	pthread_mutex_lock(&cudart_registry_lock);
	for (kernel = cudart_kernel_list; kernel != NULL; kernel = kernel->next) {
		if (position == index) {
			/* The name is written whole or not at all. */
			if (strlen(kernel->name) < size) {
				memcpy(buffer, kernel->name,
				    strlen(kernel->name) + 1);
				found = 1;
			}
			break;
		}
		position++;
	}
	pthread_mutex_unlock(&cudart_registry_lock);
	return (found);
}

unsigned
cudaNativeKernelCount(void)
{
	return (cudart_kernel_count());
}

int
cudaNativeKernelName(unsigned index, char *buffer, size_t size)
{
	return (cudart_kernel_name_at(index, buffer, size));
}

int
cudaNativeKernelHostStub(const void *hostStub, char *buffer, size_t size)
{
	const char *name;

	if (buffer == NULL || size == 0)
		return (0);
	name = cudart_kernel_lookup(hostStub);
	if (name == NULL)
		return (0);
	if (strlen(name) >= size)
		return (0);
	memcpy(buffer, name, strlen(name) + 1);
	return (1);
}

unsigned
cudaNativeFatBinaryCount(void)
{
	unsigned count;

	pthread_mutex_lock(&cudart_registry_lock);
	count = (unsigned)cudart_fatbin_count;
	pthread_mutex_unlock(&cudart_registry_lock);
	return (count);
}

int
cudaNativeFatBinaryMembers(unsigned index, unsigned *members)
{
	int found = 0;

	if (members == NULL)
		return (0);
	pthread_mutex_lock(&cudart_registry_lock);
	if (index < cudart_fatbin_count) {
		*members = cudart_fatbins[index]->members;
		found = 1;
	}
	pthread_mutex_unlock(&cudart_registry_lock);
	return (found);
}
