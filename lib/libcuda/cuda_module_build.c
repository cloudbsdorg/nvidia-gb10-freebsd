/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The build of a module: the PTX is scanned for the kernels, the compiler
 * makes the code of the kernels when the provider runs compiled code, the
 * globals of the module become device memory of the context and the
 * handles of the kernels are made.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_module_internal.h"

/* The code the cubin of the image carries, when it is for this chip. */
static int
module_precompiled(struct CUmod_st *m, const cuda_module_source *source,
    unsigned sm)
{
	char diag[128];

	if (source->code_len == 0 || source->code_sm != sm)
		return (0);
	if (cuda_code_parse(source->code, source->code_len, &m->code, diag,
	    sizeof(diag)) != 0)
		return (0);
	m->have_code = 1;
	return (1);
}

/* The PTX compiler's answer for a module, when the provider runs code: the
 * code the cubin of the image carries when it is for this chip, else the
 * helper compiles the PTX. */
static CUresult
module_compile(struct CUmod_st *m, const cuda_module_source *source,
    cuda_jit_logs *logs)
{
	const char *ptx = source->ptx;
	size_t len = source->ptx_len;
	const cuda_device *device = m->context->device;
	char diag[512];
	int major = 0, minor = 0;
	CUresult result;
	unsigned i;

	if (device->provider->attribute(device->physical_index,
	    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, &major) !=
	    CUDA_SUCCESS || device->provider->attribute(
	    device->physical_index,
	    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, &minor) !=
	    CUDA_SUCCESS || major <= 0)
		return (cuda_module_refuse(CUDA_ERROR_NOT_SUPPORTED, "the compute "
		    "capability of the device cannot be read: the PTX "
		    "compiler needs it"));
	diag[0] = '\0';
	if (!module_precompiled(m, source, (unsigned)(major * 10 + minor))) {
		char *input = NULL;

		if (m->info.nglobals != 0) {
			input = malloc(len);
			if (input == NULL)
				return (CUDA_ERROR_OUT_OF_MEMORY);
			memcpy(input, ptx, len);
			cuda_ptx_hide_initializers(input, &m->info);
			ptx = input;
		}
		result = cuda_compiler_compile(ptx, len,
		    (unsigned)(major * 10 + minor), &m->code, diag,
		    sizeof(diag));
		free(input);
		if (result != CUDA_SUCCESS) {
			cuda_reason_set(diag);
			cuda_module_log_write(logs->error, logs->error_size,
			    diag);
			return (result);
		}
		m->have_code = 1;
	}
	for (i = 0; i < m->info.nentries; i++)
		if (cuda_code_find(&m->code, m->info.entries[i].name) == NULL) {
			cuda_reason_set("the compiler made no code for a "
			    "kernel of the module");
			return (CUDA_ERROR_INVALID_IMAGE);
		}
	return (CUDA_SUCCESS);
}

/* Upload explicit values, then clear any remaining device storage. */
#define GLOBAL_ZERO_CHUNK 4096
static CUresult
global_init(const struct CUctx_st *context, const cuda_allocation *a,
    const cuda_ptx_global *g)
{
	static const unsigned char zeros[GLOBAL_ZERO_CHUNK];
	const cuda_mem_ops *mem = context->device->provider->mem;
	size_t done, n;
	CUresult result;

	if (mem == NULL)
		return (CUDA_SUCCESS);
	if (g->initial_bytes != 0) {
		result = mem->write(a->object, 0, g->initial, g->initial_bytes);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	for (done = g->initial_bytes; done < a->bytes; done += n) {
		n = a->bytes - done < sizeof(zeros) ? a->bytes - done :
		    sizeof(zeros);
		result = mem->write(a->object, done, zeros, n);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (CUDA_SUCCESS);
}

/* The handles of the functions, and the device memory of the globals. */
static CUresult
module_tables(struct CUmod_st *m)
{
	cuda_allocation *a;
	CUresult result;
	unsigned i;

	m->functions = calloc(m->info.nentries ? m->info.nentries : 1,
	    sizeof(*m->functions));
	m->globals = calloc(m->info.nglobals ? m->info.nglobals : 1,
	    sizeof(*m->globals));
	if (m->functions == NULL || m->globals == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	for (i = 0; i < m->info.nentries; i++) {
		m->functions[i].magic = CUDA_FUNCTION_MAGIC;
		m->functions[i].module = m;
		m->functions[i].entry = &m->info.entries[i];
		m->functions[i].carveout = CU_SHAREDMEM_CARVEOUT_DEFAULT;
		if (m->have_code)
			m->functions[i].code = cuda_code_find(&m->code,
			    m->info.entries[i].name);
	}
	/* The module globals are device memory of the context. */
	for (i = 0; i < m->info.nglobals; i++) {
		result = cuda_registry_allocate(m->context, 0,
		    m->info.globals[i].size, &a);
		if (result != CUDA_SUCCESS)
			return (result);
		m->globals[i] = a->device_ptr;
		a->module_owned = 1;
		result = global_init(m->context, a, &m->info.globals[i]);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (CUDA_SUCCESS);
}

/* Scan, compile, build the tables and hand the module to the provider. */
CUresult
cuda_module_build(struct CUmod_st *m, const cuda_launch_ops *ops,
    const cuda_module_source *source, cuda_jit_logs *logs)
{
	const char *ptx = source->ptx;
	size_t len = source->ptx_len;
	cuda_module_image desc;
	char diag[512];
	CUresult result;

	if (cuda_ptx_scan(ptx, len, &m->info) != 0) {
		snprintf(diag, sizeof(diag), "PTX line %u: %s", m->info.line,
		    m->info.error);
		cuda_reason_set(diag);
		cuda_module_log_write(logs->error, logs->error_size, diag);
		return (CUDA_ERROR_INVALID_PTX);
	}
	if (ops->ready != NULL) {
		result = ops->ready();
		if (result != CUDA_SUCCESS)
			return (result);
	}
	if (ops->needs_code) {
		result = module_compile(m, source, logs);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	result = module_tables(m);
	if (result != CUDA_SUCCESS)
		return (result);
	desc.ptx = ptx;
	desc.ptx_len = len;
	desc.info = &m->info;
	desc.code = m->have_code ? &m->code : NULL;
	return (ops->module_load(m->context->provider_context, &desc,
	    &m->backend));
}
