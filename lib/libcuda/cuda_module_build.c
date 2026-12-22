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
		result = cuda_compiler_compile(ptx, len,
		    (unsigned)(major * 10 + minor), &m->code, diag,
		    sizeof(diag));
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

/* A global starts as zeros: fresh device memory is not zero. */
static CUresult
global_zero(const struct CUctx_st *context, const cuda_allocation *a)
{
	static const unsigned char zeros[4096];
	const cuda_mem_ops *mem = context->device->provider->mem;
	size_t done, n;
	CUresult result;

	if (mem == NULL)
		return (CUDA_SUCCESS);
	for (done = 0; done < a->bytes; done += n) {
		n = a->bytes - done < sizeof(zeros) ? a->bytes - done :
		    sizeof(zeros);
		result = mem->write(a->object, done, zeros, n);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (CUDA_SUCCESS);
}

/* The variable of the compiler's region with this name, or null. */
static const cuda_code_var *
region_find(const cuda_code *code, const char *name)
{
	unsigned i;

	for (i = 0; i < code->nvars; i++)
		if (strcmp(code->vars[i].name, name) == 0)
			return (&code->vars[i]);
	return (NULL);
}

/* Write bytes at an offset of an allocation. */
static CUresult
region_write(const struct CUctx_st *context, const cuda_allocation *a,
    size_t offset, const void *bytes, size_t n)
{
	const cuda_mem_ops *mem = context->device->provider->mem;

	if (mem == NULL)
		return (CUDA_SUCCESS);
	return (mem->write(a->object, offset, bytes, n));
}

/*
 * The module data region of the compiler's answer (NVPTXIMG 2): one device
 * allocation that holds every .global object of the module, zeros where the
 * PTX gave no values and the values where it did.  The launch puts its
 * address in constant buffer 0 (cuda_module_launch.c), the code finds the
 * objects at the offsets the compiler gave them, and cuModuleGetGlobal
 * answers the address of an object inside it.
 */
static CUresult
module_region(struct CUmod_st *m)
{
	const cuda_code *code = &m->code;
	cuda_allocation *a;
	CUresult result;
	unsigned i;

	if (!m->have_code || code->nvars == 0)
		return (CUDA_SUCCESS);
	result = cuda_registry_allocate(m->context, 0, code->module_bytes, &a);
	if (result != CUDA_SUCCESS)
		return (result);
	a->module_owned = 1;
	m->region = a->device_ptr;
	m->region_bytes = code->module_bytes;
	if (m->region % code->module_align != 0)
		return (cuda_module_refuse(CUDA_ERROR_INVALID_IMAGE, "the "
		    "device memory of the module data region is not aligned "
		    "as the compiler's answer asks"));
	result = global_zero(m->context, a);
	for (i = 0; result == CUDA_SUCCESS && i < code->nvars; i++)
		if (code->vars[i].init != NULL)
			result = region_write(m->context, a,
			    code->vars[i].offset, code->vars[i].init,
			    code->vars[i].size);
	return (result);
}

/* Does an entry of the answer carry constant data? */
static int
code_has_const(const cuda_code *code)
{
	unsigned i;

	for (i = 0; i < code->nentries; i++)
		if (code->entries[i].const_bytes != 0)
			return (1);
	return (0);
}

/* A refusal that names the global. */
static CUresult
global_refuse(CUresult result, const char *name, const char *what)
{
	char text[CUDA_PTX_NAME_MAX + 192];

	snprintf(text, sizeof(text), "the global %s %s", name, what);
	return (cuda_module_refuse(result, text));
}

/*
 * Where one global of the PTX lives.  A .global object of the answer is in the
 * region; a .const object of a module that runs code has no memory of its own
 * (its values are the constant data the kernels read, and cuModuleGetGlobal
 * says so); any other global is device memory of the context, zeros.
 */
static CUresult
global_place(struct CUmod_st *m, unsigned i)
{
	const cuda_ptx_global *g = &m->info.globals[i];
	const cuda_code_var *var;
	cuda_allocation *a;
	CUresult result;

	if (m->have_code && g->is_const) {
		if (g->initialized && !code_has_const(&m->code))
			return (global_refuse(CUDA_ERROR_NOT_SUPPORTED, g->name,
			    "has values and the compiler's answer has no "
			    "constant data: the compiler is too old for this "
			    "module"));
		return (CUDA_SUCCESS);
	}
	var = m->have_code ? region_find(&m->code, g->name) : NULL;
	if (var != NULL && var->size != g->size)
		return (global_refuse(CUDA_ERROR_INVALID_IMAGE, g->name,
		    "has another size in the compiler's answer than in the "
		    "PTX"));
	if (var != NULL && g->initialized && var->init == NULL)
		return (global_refuse(CUDA_ERROR_INVALID_IMAGE, g->name,
		    "has values in the PTX and none in the compiler's answer"));
	if (var != NULL) {
		m->globals[i] = m->region + var->offset;
		return (CUDA_SUCCESS);
	}
	if (g->initialized)
		return (global_refuse(CUDA_ERROR_NOT_SUPPORTED, g->name,
		    "has values and the compiler's answer has no module data "
		    "for it: the compiler is too old for this module"));
	result = cuda_registry_allocate(m->context, 0, g->size, &a);
	if (result != CUDA_SUCCESS)
		return (result);
	m->globals[i] = a->device_ptr;
	a->module_owned = 1;
	return (global_zero(m->context, a));
}

/* The handles of the functions, and the device memory of the globals. */
static CUresult
module_tables(struct CUmod_st *m)
{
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
		if (m->have_code)
			m->functions[i].code = cuda_code_find(&m->code,
			    m->info.entries[i].name);
	}
	result = module_region(m);
	for (i = 0; result == CUDA_SUCCESS && i < m->info.nglobals; i++)
		result = global_place(m, i);
	return (result);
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
