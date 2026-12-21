/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The attributes of a kernel: what it says about itself (the PTX it came
 * from and the code the compiler made of it) and what the caller may set
 * (the dynamic shared memory it may ask for and the carveout it prefers).  A
 * kernel with no compiled code, as on the fake provider, reports no
 * registers and no local memory; the constant bank is not reported and is
 * zero.
 */
#include <stddef.h>

#include "cuda_internal.h"
#include "cuda_kernel_internal.h"
#include "cuda_module_internal.h"

/* The most the carveout is, as a percentage of the shared memory. */
#define CARVEOUT_PERCENT_MAX	100

/* The architecture the code of a kernel is for: major * 10 + minor, the
 * binary version of the reference. */
CUresult
cuda_module_device_version(const struct CUctx_st *context, int *version)
{
	const cuda_provider *provider = context->device->provider;
	unsigned index = context->device->physical_index;
	int major = 0, minor = 0;
	CUresult result;

	result = provider->attribute(index,
	    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, &major);
	if (result == CUDA_SUCCESS)
		result = provider->attribute(index,
		    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, &minor);
	if (result == CUDA_SUCCESS)
		*version = major * 10 + minor;
	return (result);
}

unsigned
cuda_function_max_threads(const struct CUctx_st *context,
    const cuda_function_info *info, const cuda_sm_limits *limits)
{
	unsigned most, by_registers;

	most = (unsigned)cuda_device_limit(context,
	    CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK,
	    CUDA_DEFAULT_MAX_THREADS);
	if (info->max_threads != 0 && info->max_threads < most)
		most = info->max_threads;
	if (info->req_threads != 0 && info->req_threads < most)
		most = info->req_threads;
	/* The registers of a block are what a warp takes times its warps. */
	if (limits != NULL && info->have_code && info->gprs != 0) {
		by_registers = limits->block_registers /
		    cuda_register_warp(info->gprs) * CUDA_WARP_SIZE;
		if (by_registers < most)
			most = by_registers;
	}
	return (most);
}

static CUresult
attribute_value(const cuda_function_info *info, CUfunction_attribute attribute,
    int *value)
{
	cuda_sm_limits limits;
	int known = cuda_sm_limits_get(info->context, &limits) == CUDA_SUCCESS;

	switch (attribute) {
	case CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK:
		*value = (int)cuda_function_max_threads(info->context, info,
		    known ? &limits : NULL);
		return (CUDA_SUCCESS);
	case CU_FUNC_ATTRIBUTE_SHARED_SIZE_BYTES:
		*value = (int)info->static_shared;
		return (CUDA_SUCCESS);
	case CU_FUNC_ATTRIBUTE_CONST_SIZE_BYTES:
	case CU_FUNC_ATTRIBUTE_CACHE_MODE_CA:
		*value = 0;
		return (CUDA_SUCCESS);
	case CU_FUNC_ATTRIBUTE_LOCAL_SIZE_BYTES:
		*value = (int)info->local_bytes;
		return (CUDA_SUCCESS);
	case CU_FUNC_ATTRIBUTE_NUM_REGS:
		*value = (int)info->gprs;
		return (CUDA_SUCCESS);
	case CU_FUNC_ATTRIBUTE_PTX_VERSION:
		*value = (int)info->ptx_version;
		return (CUDA_SUCCESS);
	case CU_FUNC_ATTRIBUTE_BINARY_VERSION:
		return (cuda_module_device_version(info->context, value));
	case CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES:
		*value = info->max_dynamic_shared;
		return (CUDA_SUCCESS);
	case CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT:
		*value = info->carveout;
		return (CUDA_SUCCESS);
	default:
		break;
	}
	return (CUDA_ERROR_INVALID_VALUE);
}

/* Attributes of a thread block cluster: a kernel of this library has none. */
static int
is_cluster_attribute(CUfunction_attribute attribute)
{
	return (attribute >= CU_FUNC_ATTRIBUTE_CLUSTER_SIZE_MUST_BE_SET &&
	    attribute <= CU_FUNC_ATTRIBUTE_CLUSTER_SCHEDULING_POLICY_PREFERENCE);
}

static CUresult
attribute_refuse(CUfunction_attribute attribute)
{
	if (is_cluster_attribute(attribute)) {
		cuda_reason_set("thread block clusters are not implemented: no "
		    "cluster attribute of a kernel is reported or set");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	cuda_reason_set("the function attribute is not one of the "
	    "CUfunction_attribute values");
	return (CUDA_ERROR_INVALID_VALUE);
}

CUresult
cuFuncGetAttribute(int *pi, CUfunction_attribute attrib, CUfunction hfunc)
{
	cuda_function_info info;
	CUresult result;

	if (pi == NULL) {
		cuda_reason_set("the attribute output pointer is null");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	if (attrib < CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK ||
	    attrib > CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT)
		return (attribute_refuse(attrib));
	result = cuda_function_info_get(hfunc, &info);
	if (result != CUDA_SUCCESS)
		return (result);
	return (attribute_value(&info, attrib, pi));
}

/* The shared memory a block may ask of the device, beyond what the kernel
 * declares. */
static CUresult
dynamic_shared_check(const cuda_function_info *info, int value)
{
	int limit = cuda_device_limit(info->context,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN,
	    CUDA_DEFAULT_MAX_SHARED);

	if (value < 0 || (long long)value + info->static_shared > limit) {
		cuda_reason_set("the dynamic shared memory is negative, or "
		    "with the static shared memory of the kernel is more than "
		    "the device allows a block");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	return (CUDA_SUCCESS);
}

CUresult
cuFuncSetAttribute(CUfunction hfunc, CUfunction_attribute attrib, int value)
{
	cuda_function_info info;
	CUresult result;

	if (attrib != CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES &&
	    attrib != CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT) {
		if (attrib >= CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK &&
		    attrib <= CU_FUNC_ATTRIBUTE_CACHE_MODE_CA) {
			cuda_reason_set("this attribute of a kernel is read "
			    "only: only the dynamic shared memory and the "
			    "shared memory carveout are set");
			return (CUDA_ERROR_INVALID_VALUE);
		}
		return (attribute_refuse(attrib));
	}
	result = cuda_function_info_get(hfunc, &info);
	if (result != CUDA_SUCCESS)
		return (result);
	if (attrib == CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES) {
		result = dynamic_shared_check(&info, value);
		if (result != CUDA_SUCCESS)
			return (result);
		return (cuda_function_set_dynamic_shared(hfunc, value));
	}
	if (value < CU_SHAREDMEM_CARVEOUT_DEFAULT ||
	    value > CARVEOUT_PERCENT_MAX) {
		cuda_reason_set("the shared memory carveout is not the default "
		    "(-1) or a percentage from 0 to 100");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	return (cuda_function_set_carveout(hfunc, value));
}

/* The entry and its parameter table belong to the module. Copy the
 * requested layout while unload is excluded by the module lock. */
CUresult
cuFuncGetParamInfo(CUfunction func, size_t paramIndex, size_t *paramOffset,
    size_t *paramSize)
{
	const cuda_ptx_param *param;
	CUresult result;

	if (paramOffset == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_module_lock);
	func = cuda_module_function_find_locked(func);
	if (func == NULL)
		result = CUDA_ERROR_INVALID_VALUE;
	else if (paramIndex >= func->entry->nparams)
		result = CUDA_ERROR_INVALID_VALUE;
	else {
		param = &func->entry->params[paramIndex];
		*paramOffset = param->offset;
		if (paramSize != NULL)
			*paramSize = param->size;
	}
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

CUresult
cuFuncIsLoaded(CUfunctionLoadingState *state, CUfunction function)
{
	cuda_function_info info;
	CUresult result;

	if (state == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_function_info_get(function, &info);
	if (result == CUDA_SUCCESS)
		*state = CU_FUNCTION_LOADING_STATE_LOADED;
	return (result);
}

CUresult
cuFuncLoad(CUfunction function)
{
	cuda_function_info info;

	/* Eager module publication guarantees that a live function already
	 * has all code its provider needs. Repeated loads are idempotent. */
	return (cuda_function_info_get(function, &info));
}

CUresult
cuFuncGetName(const char **name, CUfunction func)
{
	CUresult result;

	if (name == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_module_lock);
	func = cuda_module_function_find_locked(func);
	if (func == NULL)
		result = CUDA_ERROR_INVALID_VALUE;
	else
		*name = func->entry->name;
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

/* Use the native carveout hint for the kernel's cache preference.
 * The providers retain the hint but do not change the hardware split. */
CUresult
cuFuncSetCacheConfig(CUfunction hfunc, CUfunc_cache config)
{
	int carveout;

	switch (config) {
	case CU_FUNC_CACHE_PREFER_NONE:
		carveout = CU_SHAREDMEM_CARVEOUT_DEFAULT;
		break;
	case CU_FUNC_CACHE_PREFER_SHARED:
		carveout = CU_SHAREDMEM_CARVEOUT_MAX_SHARED;
		break;
	case CU_FUNC_CACHE_PREFER_L1:
		carveout = CU_SHAREDMEM_CARVEOUT_MAX_L1;
		break;
	case CU_FUNC_CACHE_PREFER_EQUAL:
		carveout = CARVEOUT_PERCENT_MAX / 2;
		break;
	default:
		return (CUDA_ERROR_INVALID_VALUE);
	}
	return (cuFuncSetAttribute(hfunc,
	    CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT, carveout));
}

/* All supported architectures have fixed four-byte banks. The legacy
 * setters validate the request but cannot alter the bank width. */
static CUresult
bank_preference(CUsharedconfig config)
{
	switch (config) {
	case CU_SHARED_MEM_CONFIG_DEFAULT_BANK_SIZE:
	case CU_SHARED_MEM_CONFIG_FOUR_BYTE_BANK_SIZE:
	case CU_SHARED_MEM_CONFIG_EIGHT_BYTE_BANK_SIZE:
		return (CUDA_SUCCESS);
	default:
		return (CUDA_ERROR_INVALID_VALUE);
	}
}

CUresult
cuCtxGetSharedMemConfig(CUsharedconfig *pConfig)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (pConfig == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (cuda_current_context() == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	*pConfig = CU_SHARED_MEM_CONFIG_FOUR_BYTE_BANK_SIZE;
	return (CUDA_SUCCESS);
}

CUresult
cuCtxSetSharedMemConfig(CUsharedconfig config)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (cuda_current_context() == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	return (bank_preference(config));
}

CUresult
cuFuncSetSharedMemConfig(CUfunction hfunc, CUsharedconfig config)
{
	cuda_function_info info;
	CUresult result = cuda_function_info_get(hfunc, &info);

	if (result != CUDA_SUCCESS)
		return (result);
	return (bank_preference(config));
}
