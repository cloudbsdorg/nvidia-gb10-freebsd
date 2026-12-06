/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Modules and kernel launches.  The shared code owns the CUDA contract here:
 * what a module image may be, which names a module answers, how the
 * parameters of a kernel are packed, which launch configurations are
 * refused and with which result.  The provider owns the running: the fake
 * provider records a launch, the nvrm provider hands it to libnvrm.
 *
 * Only PTX text is a module image.  It is scanned (cuda_ptx.c) for the
 * kernels, their parameter layout and the module globals, and, for a
 * provider that runs compiled code, compiled by the helper program of
 * cuda_compiler.c.  A launch is synchronous: it returns when the provider
 * has run it.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"

#define MODULE_MAGIC 0x4d4f4431U
#define FUNCTION_MAGIC 0x46554e31U
#define PTX_TEXT_MAX (256UL * 1024 * 1024)
#define JIT_OPTIONS_MAX 64
#define EXTRA_WORDS_MAX 16
/* What the device attributes fall back to when the provider names none. */
#define DEFAULT_MAX_THREADS 1024
#define DEFAULT_MAX_SHARED (48 * 1024)

struct CUfunc_st {
	unsigned magic;
	struct CUmod_st *module;
	const cuda_ptx_entry *entry;
	const cuda_code_entry *code;
};

struct CUmod_st {
	unsigned magic;
	struct CUctx_st *context;
	cuda_ptx_info info;
	cuda_code code;
	int have_code;
	void *backend;
	unsigned busy;		/* launches in flight */
	struct CUfunc_st *functions;
	CUdeviceptr *globals;	/* one device address per module global */
	struct CUmod_st *next;
};

static pthread_mutex_t module_lock = PTHREAD_MUTEX_INITIALIZER;
/* Signalled when a launch ends: an unload waits for the launches of its
 * module. */
static pthread_cond_t module_idle = PTHREAD_COND_INITIALIZER;
static struct CUmod_st *modules;

static struct CUctx_st *
current_context(void)
{
	return ((struct CUctx_st *)cuda_registry_current_get());
}

static CUresult
config_refuse(CUresult result, const char *reason)
{
	cuda_reason_set(reason);
	return (result);
}

#ifdef CUDA_NATIVE_TESTING
/* A test makes the provider look as if it had no launch backend. */
static int test_no_launch;

void
cuda_module_test_no_launch(int on)
{
	test_no_launch = on;
}
#endif

static const cuda_launch_ops *
context_launch(const struct CUctx_st *context)
{
#ifdef CUDA_NATIVE_TESTING
	if (test_no_launch)
		return (NULL);
#endif
	if (context == NULL || context->device == NULL)
		return (NULL);
	return (context->device->provider->launch);
}

/* A module handle is valid when it is in the list; the list is the only
 * truth, so a handle of a module that is gone is refused and never read. */
static struct CUmod_st *
module_find_locked(CUmodule handle)
{
	struct CUmod_st *m;

	for (m = modules; m != NULL; m = m->next)
		if (m == handle && m->magic == MODULE_MAGIC)
			return (m);
	return (NULL);
}

static struct CUfunc_st *
function_find_locked(CUfunction handle)
{
	struct CUmod_st *m;
	unsigned i;

	for (m = modules; m != NULL; m = m->next)
		for (i = 0; i < m->info.nentries; i++)
			if (&m->functions[i] == handle &&
			    handle->magic == FUNCTION_MAGIC)
				return (handle);
	return (NULL);
}

/* Enter a call that names a module: the library must be initialized, the
 * handle must be a loaded module.  On success the module lock is held. */
static CUresult
module_enter(CUmodule hmod, struct CUmod_st **m)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (hmod == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	pthread_mutex_lock(&module_lock);
	*m = module_find_locked(hmod);
	if (*m == NULL) {
		pthread_mutex_unlock(&module_lock);
		cuda_reason_set("the module is not loaded");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	return (CUDA_SUCCESS);
}

static void
module_destroy(struct CUmod_st *m, int free_globals)
{
	const cuda_launch_ops *ops = context_launch(m->context);
	unsigned i;

	if (m->backend != NULL && ops != NULL)
		(void)ops->module_unload(m->backend);
	for (i = 0; free_globals && m->globals != NULL &&
	    i < m->info.nglobals; i++) {
		cuda_allocation *a;

		if (m->globals[i] == 0)
			continue;
		a = cuda_registry_take(m->globals[i]);
		if (a != NULL)
			cuda_registry_free_allocation(a);
	}
	m->magic = 0;
	free(m->globals);
	free(m->functions);
	cuda_code_free(&m->code);
	cuda_ptx_free(&m->info);
	free(m);
}

void
cuda_module_drop_context(struct CUctx_st *context)
{
	struct CUmod_st **link, *m;

	pthread_mutex_lock(&module_lock);
	for (;;) {
		/* Each round starts from the head: the lock is let go while a
		 * module waits for its launches, and the list may change. */
		for (link = &modules; *link != NULL; link = &(*link)->next)
			if ((*link)->context == context)
				break;
		m = *link;
		if (m == NULL)
			break;
		*link = m->next;
		while (m->busy > 0)
			pthread_cond_wait(&module_idle, &module_lock);
		/* The registry frees the globals with the context. */
		module_destroy(m, 0);
	}
	pthread_mutex_unlock(&module_lock);
}

/* What the JIT options ask of the log buffers. */
typedef struct jit_logs {
	char *error;
	size_t error_size;
	char *info;
	size_t info_size;
} jit_logs;

static void
log_write(char *buffer, size_t size, const char *text)
{
	size_t n;

	if (buffer == NULL || size == 0)
		return;
	n = strlen(text);
	if (n >= size)
		n = size - 1;
	memcpy(buffer, text, n);
	buffer[n] = '\0';
}

static void
jit_option(jit_logs *logs, CUjit_option option, void *value)
{
	switch (option) {
	case CU_JIT_ERROR_LOG_BUFFER:
		logs->error = value;
		break;
	case CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES:
		logs->error_size = (size_t)(uintptr_t)value;
		break;
	case CU_JIT_INFO_LOG_BUFFER:
		logs->info = value;
		break;
	case CU_JIT_INFO_LOG_BUFFER_SIZE_BYTES:
		logs->info_size = (size_t)(uintptr_t)value;
		break;
	default:
		/* The other options tune the compiler of CUDA; this one has
		 * no use for them and accepts them. */
		break;
	}
}

static CUresult
jit_options(unsigned count, CUjit_option *options, void **values,
    jit_logs *logs)
{
	unsigned i;

	memset(logs, 0, sizeof(*logs));
	if (count == 0)
		return (CUDA_SUCCESS);
	if (options == NULL || values == NULL || count > JIT_OPTIONS_MAX) {
		cuda_reason_set("the JIT option list is absent or too long");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	for (i = 0; i < count; i++)
		jit_option(logs, options[i], values[i]);
	return (CUDA_SUCCESS);
}

/* The image must be NUL-terminated PTX text: not a cubin, not a fat binary.
 * *len is the length of the text.  The image has no size of its own, so no
 * byte is read before the bytes in front of it are known to be no NUL: each
 * magic is compared with && left to right, and none of its bytes is NUL. */
/* The first four bytes of an ELF file (a cubin) and of a fat binary (the
 * little-endian bytes of 0xba55ed50). */
#define ELF_MAGIC0	0x7f
#define ELF_MAGIC1	'E'
#define ELF_MAGIC2	'L'
#define ELF_MAGIC3	'F'
#define FATBIN_MAGIC0	0x50
#define FATBIN_MAGIC1	0xed
#define FATBIN_MAGIC2	0x55
#define FATBIN_MAGIC3	0xba

static CUresult
image_check(const void *image, size_t *len)
{
	const unsigned char *b = image;

	if (b[0] == ELF_MAGIC0 && b[1] == ELF_MAGIC1 && b[2] == ELF_MAGIC2 &&
	    b[3] == ELF_MAGIC3) {
		cuda_reason_set("a cubin is not supported: a module is PTX "
		    "text");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	if (b[0] == FATBIN_MAGIC0 && b[1] == FATBIN_MAGIC1 &&
	    b[2] == FATBIN_MAGIC2 && b[3] == FATBIN_MAGIC3) {
		cuda_reason_set("a fat binary is not supported: a module is "
		    "PTX text");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	for (*len = 0; *len < PTX_TEXT_MAX && b[*len] != '\0'; (*len)++)
		;
	if (*len >= PTX_TEXT_MAX) {
		cuda_reason_set("the module image is not NUL-terminated PTX "
		    "text");
		return (CUDA_ERROR_INVALID_IMAGE);
	}
	return (CUDA_SUCCESS);
}


/* The PTX compiler's answer for a module, when the provider runs code. */
static CUresult
module_compile(struct CUmod_st *m, const char *ptx, size_t len,
    jit_logs *logs)
{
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
		return (config_refuse(CUDA_ERROR_NOT_SUPPORTED, "the compute "
		    "capability of the device cannot be read: the PTX "
		    "compiler needs it"));
	diag[0] = '\0';
	result = cuda_compiler_compile(ptx, len, (unsigned)(major * 10 + minor),
	    &m->code, diag, sizeof(diag));
	if (result != CUDA_SUCCESS) {
		cuda_reason_set(diag);
		log_write(logs->error, logs->error_size, diag);
		return (result);
	}
	m->have_code = 1;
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
		m->functions[i].magic = FUNCTION_MAGIC;
		m->functions[i].module = m;
		m->functions[i].entry = &m->info.entries[i];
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
		result = global_zero(m->context, a);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (CUDA_SUCCESS);
}

/* Scan, compile, build the tables and hand the module to the provider. */
static CUresult
module_build(struct CUmod_st *m, const cuda_launch_ops *ops, const char *ptx,
    size_t len, jit_logs *logs)
{
	cuda_module_image desc;
	char diag[512];
	CUresult result;

	if (cuda_ptx_scan(ptx, len, &m->info) != 0) {
		snprintf(diag, sizeof(diag), "PTX line %u: %s", m->info.line,
		    m->info.error);
		cuda_reason_set(diag);
		log_write(logs->error, logs->error_size, diag);
		return (CUDA_ERROR_INVALID_PTX);
	}
	if (ops->ready != NULL) {
		result = ops->ready();
		if (result != CUDA_SUCCESS)
			return (result);
	}
	if (ops->needs_code) {
		result = module_compile(m, ptx, len, logs);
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

static CUresult
module_load(CUmodule *module, const void *image, unsigned count,
    CUjit_option *options, void **values)
{
	struct CUctx_st *context;
	const cuda_launch_ops *ops;
	struct CUmod_st *m;
	jit_logs logs;
	CUresult result;
	size_t len;

	if (module == NULL || image == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	context = current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	result = jit_options(count, options, values, &logs);
	if (result != CUDA_SUCCESS)
		return (result);
	*module = NULL;
	ops = context_launch(context);
	if (ops == NULL) {
		cuda_reason_set("this provider cannot run kernels");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	result = image_check(image, &len);
	if (result != CUDA_SUCCESS)
		return (result);
	m = calloc(1, sizeof(*m));
	if (m == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	m->context = context;
	result = module_build(m, ops, image, len, &logs);
	if (result != CUDA_SUCCESS) {
		/* The provider keeps nothing of a module that failed to
		 * load: its handle is still null here. */
		module_destroy(m, 1);
		return (result);
	}
	m->magic = MODULE_MAGIC;
	pthread_mutex_lock(&module_lock);
	m->next = modules;
	modules = m;
	pthread_mutex_unlock(&module_lock);
	log_write(logs.info, logs.info_size, "");
	*module = m;
	return (CUDA_SUCCESS);
}

CUresult
cuModuleLoadData(CUmodule *module, const void *image)
{
	return (module_load(module, image, 0, NULL, NULL));
}

CUresult
cuModuleLoadDataEx(CUmodule *module, const void *image,
    unsigned int numOptions, CUjit_option *options, void **optionValues)
{
	return (module_load(module, image, numOptions, options,
	    optionValues));
}

CUresult
cuModuleUnload(CUmodule hmod)
{
	struct CUmod_st **link, *m = NULL;
	CUresult result;

	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	if (hmod == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	pthread_mutex_lock(&module_lock);
	for (link = &modules; *link != NULL; link = &(*link)->next)
		if (*link == hmod) {
			m = *link;
			*link = m->next;
			break;
		}
	if (m == NULL) {
		pthread_mutex_unlock(&module_lock);
		cuda_reason_set("the module is not loaded");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	while (m->busy > 0)
		pthread_cond_wait(&module_idle, &module_lock);
	module_destroy(m, 1);
	pthread_mutex_unlock(&module_lock);
	return (CUDA_SUCCESS);
}

CUresult
cuModuleGetFunction(CUfunction *hfunc, CUmodule hmod, const char *name)
{
	struct CUmod_st *m;
	CUresult result;
	unsigned i;

	if (hfunc == NULL || name == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = module_enter(hmod, &m);
	if (result != CUDA_SUCCESS)
		return (result);
	result = CUDA_ERROR_NOT_FOUND;
	for (i = 0; i < m->info.nentries; i++)
		if (strcmp(m->info.entries[i].name, name) == 0) {
			*hfunc = &m->functions[i];
			result = CUDA_SUCCESS;
			break;
		}
	pthread_mutex_unlock(&module_lock);
	if (result != CUDA_SUCCESS)
		cuda_reason_set("the module has no kernel of this name");
	return (result);
}

CUresult
cuModuleGetGlobal(CUdeviceptr *dptr, size_t *bytes, CUmodule hmod,
    const char *name)
{
	struct CUmod_st *m;
	CUresult result;
	unsigned i;

	if (name == NULL || (dptr == NULL && bytes == NULL))
		return (CUDA_ERROR_INVALID_VALUE);
	result = module_enter(hmod, &m);
	if (result != CUDA_SUCCESS)
		return (result);
	result = CUDA_ERROR_NOT_FOUND;
	for (i = 0; i < m->info.nglobals; i++)
		if (strcmp(m->info.globals[i].name, name) == 0) {
			if (dptr != NULL)
				*dptr = m->globals[i];
			if (bytes != NULL)
				*bytes = m->info.globals[i].size;
			result = CUDA_SUCCESS;
			break;
		}
	pthread_mutex_unlock(&module_lock);
	if (result != CUDA_SUCCESS)
		cuda_reason_set("the module has no global of this name");
	return (result);
}

/* ---- the parameters of a launch -------------------------------------------- */

/* What an "extra" list holds. */
typedef struct extra_buffer {
	void *pointer;
	size_t size;
	int have_pointer, have_size;
} extra_buffer;

static CUresult
extra_read(void **extra, extra_buffer *b)
{
	unsigned w;

	memset(b, 0, sizeof(*b));
	for (w = 0; w < EXTRA_WORDS_MAX; w += 2) {
		if (extra[w] == CU_LAUNCH_PARAM_END)
			return (CUDA_SUCCESS);
		if (extra[w] == CU_LAUNCH_PARAM_BUFFER_POINTER) {
			b->pointer = extra[w + 1];
			b->have_pointer = 1;
		} else if (extra[w] == CU_LAUNCH_PARAM_BUFFER_SIZE &&
		    extra[w + 1] != NULL) {
			b->size = *(size_t *)extra[w + 1];
			b->have_size = 1;
		} else {
			cuda_reason_set("the extra list has an unknown key or "
			    "a size that is absent");
			return (CUDA_ERROR_INVALID_VALUE);
		}
	}
	cuda_reason_set("the extra list has no end");
	return (CUDA_ERROR_INVALID_VALUE);
}

/* The packed buffer of the "extra" form: the caller's own bytes, which must
 * be exactly as many as the layout of the kernel needs. */
static CUresult
pack_extra(const cuda_ptx_entry *entry, void **extra, unsigned char **buffer)
{
	extra_buffer b;
	CUresult result = extra_read(extra, &b);

	if (result != CUDA_SUCCESS)
		return (result);
	if (entry->param_bytes == 0 && !b.have_pointer && !b.have_size)
		return (CUDA_SUCCESS);
	if (!b.have_pointer || !b.have_size) {
		cuda_reason_set("the extra list needs the buffer pointer and "
		    "its size");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	/* A caller packs a struct, which may be padded past the last
	 * parameter: only what the kernel declares is read. */
	if (b.size < entry->param_bytes) {
		cuda_reason_set("the parameter buffer is smaller than the "
		    "kernel's parameters");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	if (entry->param_bytes == 0)
		return (CUDA_SUCCESS);
	if (b.pointer == NULL) {
		cuda_reason_set("the parameter buffer pointer is null");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	*buffer = malloc(entry->param_bytes);
	if (*buffer == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	memcpy(*buffer, b.pointer, entry->param_bytes);
	return (CUDA_SUCCESS);
}

/* The kernelParams form points at one value per parameter, with no count of
 * its own: the layout of the kernel is the count. */
static CUresult
pack_kernel_params(const cuda_ptx_entry *entry, void **kernel_params,
    unsigned char **buffer)
{
	unsigned char *packed;
	unsigned i;

	if (entry->nparams == 0)
		return (CUDA_SUCCESS);
	if (kernel_params == NULL) {
		cuda_reason_set("the kernel has parameters and the call gives "
		    "none");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	packed = calloc(1, entry->param_bytes ? entry->param_bytes : 1);
	if (packed == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	for (i = 0; i < entry->nparams; i++) {
		if (kernel_params[i] == NULL) {
			free(packed);
			cuda_reason_set("a kernel parameter pointer is null");
			return (CUDA_ERROR_INVALID_VALUE);
		}
		memcpy(packed + entry->params[i].offset, kernel_params[i],
		    entry->params[i].size);
	}
	*buffer = packed;
	return (CUDA_SUCCESS);
}

static CUresult
pack_params(const cuda_ptx_entry *entry, void **kernel_params, void **extra,
    unsigned char **buffer)
{
	*buffer = NULL;
	if (kernel_params != NULL && extra != NULL) {
		cuda_reason_set("kernelParams and extra are both given");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	if (extra != NULL)
		return (pack_extra(entry, extra, buffer));
	return (pack_kernel_params(entry, kernel_params, buffer));
}

/* ---- the configuration of a launch ----------------------------------------- */

typedef struct launch_config {
	unsigned grid[3];
	unsigned block[3];
	unsigned shared;
} launch_config;

static int
device_limit(const struct CUctx_st *context, CUdevice_attribute attribute,
    int fallback)
{
	int value = 0;

	if (context->device->provider->attribute(
	    context->device->physical_index, attribute, &value) !=
	    CUDA_SUCCESS || value <= 0)
		return (fallback);
	return (value);
}

/* The limits of the CUDA driver API on the axes of a launch.  They are the
 * same on every device this library exposes. */
#define GRID_X_MAX 0x7fffffffU
#define GRID_YZ_MAX 65535U
#define BLOCK_XY_MAX 1024U
#define BLOCK_Z_MAX 64U
/* A launch has a grid and a block of three axes each. */
#define GRID_AXES 3
#define LAUNCH_AXES (GRID_AXES + 3)

static CUresult
config_axis(unsigned value, unsigned limit, const char *name)
{
	char text[96];

	if (value == 0) {
		snprintf(text, sizeof(text), "%s is zero", name);
		return (config_refuse(CUDA_ERROR_INVALID_VALUE, text));
	}
	if (value > limit) {
		snprintf(text, sizeof(text), "%s is %u; the most is %u", name,
		    value, limit);
		return (config_refuse(CUDA_ERROR_INVALID_VALUE, text));
	}
	return (CUDA_SUCCESS);
}

/* What the kernel itself says about its block: .reqntid is the exact shape,
 * .maxntid the most threads. */
static CUresult
config_kernel_block(const cuda_ptx_entry *entry, const launch_config *c,
    uint64_t threads)
{
	char text[128];

	if (entry->have_req && memcmp(entry->req_block, c->block,
	    sizeof(c->block)) != 0) {
		snprintf(text, sizeof(text), "the kernel's .reqntid is %u, %u, "
		    "%u: the block must be exactly that", entry->req_block[0],
		    entry->req_block[1], entry->req_block[2]);
		return (config_refuse(CUDA_ERROR_INVALID_VALUE, text));
	}
	if (entry->max_threads != 0 && threads > entry->max_threads) {
		snprintf(text, sizeof(text), "the block has %llu threads; the "
		    "kernel's .maxntid allows %u", (unsigned long long)threads,
		    entry->max_threads);
		return (config_refuse(CUDA_ERROR_INVALID_VALUE, text));
	}
	return (CUDA_SUCCESS);
}

/* The grid and the block: no zero, nothing over a limit of the axis, of the
 * device or of the kernel. */
static CUresult
config_dimensions(const struct CUctx_st *context, const cuda_ptx_entry *entry,
    const launch_config *c)
{
	static const struct {
		const char *name;
		unsigned limit;
	} axes[LAUNCH_AXES] = {
		{ "gridDimX", GRID_X_MAX }, { "gridDimY", GRID_YZ_MAX },
		{ "gridDimZ", GRID_YZ_MAX }, { "blockDimX", BLOCK_XY_MAX },
		{ "blockDimY", BLOCK_XY_MAX }, { "blockDimZ", BLOCK_Z_MAX }
	};
	uint64_t threads, device;
	CUresult result;
	unsigned i;

	for (i = 0; i < LAUNCH_AXES; i++) {
		result = config_axis(i < GRID_AXES ? c->grid[i] :
		    c->block[i - GRID_AXES],
		    axes[i].limit, axes[i].name);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	threads = (uint64_t)c->block[0] * c->block[1] * c->block[2];
	device = (uint64_t)device_limit(context,
	    CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, DEFAULT_MAX_THREADS);
	if (threads > device)
		return (config_refuse(CUDA_ERROR_INVALID_VALUE,
		    "the block has more threads than the device allows a "
		    "block"));
	return (config_kernel_block(entry, c, threads));
}

static CUresult
config_check(const struct CUctx_st *context, const cuda_ptx_entry *entry,
    const launch_config *c)
{
	uint64_t shared;
	char text[160];
	int limit;
	CUresult result = config_dimensions(context, entry, c);

	if (result != CUDA_SUCCESS)
		return (result);
	shared = (uint64_t)entry->static_shared + c->shared;
	limit = device_limit(context,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN,
	    DEFAULT_MAX_SHARED);
	if (shared > (uint64_t)limit) {
		snprintf(text, sizeof(text), "the block needs %llu bytes of "
		    "shared memory (static %u, dynamic %u); the device allows "
		    "%d", (unsigned long long)shared, entry->static_shared,
		    c->shared, limit);
		return (config_refuse(CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES,
		    text));
	}
	return (CUDA_SUCCESS);
}

/* A launch that is checked, packed and counted as in flight: what the
 * provider needs to run it once the module lock is let go. */
typedef struct launch_job {
	struct CUmod_st *module;
	const cuda_launch_ops *ops;
	void *provider_context;
	void *backend;
	cuda_launch_request request;
	unsigned char *packed;
} launch_job;

/* Check the launch and pack it; the module lock is held.  On success the
 * module counts the launch as in flight, so that an unload waits for it. */
static CUresult
launch_prepare(struct CUctx_st *context, struct CUfunc_st *func,
    const launch_config *cfg, void **kernel_params, void **extra,
    launch_job *job)
{
	const cuda_launch_ops *ops = context_launch(context);
	CUresult result;

	if (func->module->context != context)
		return (config_refuse(CUDA_ERROR_INVALID_CONTEXT,
		    "the function belongs to another context"));
	result = config_check(context, func->entry, cfg);
	if (result != CUDA_SUCCESS)
		return (result);
	if (ops == NULL)
		return (config_refuse(CUDA_ERROR_NOT_SUPPORTED,
		    "this provider cannot run kernels"));
	result = pack_params(func->entry, kernel_params, extra, &job->packed);
	if (result != CUDA_SUCCESS)
		return (result);
	memset(&job->request, 0, sizeof(job->request));
	job->request.entry = func->entry;
	job->request.code = func->code;
	memcpy(job->request.grid, cfg->grid, sizeof(job->request.grid));
	memcpy(job->request.block, cfg->block, sizeof(job->request.block));
	job->request.shared_bytes = cfg->shared;
	job->request.params = job->packed;
	job->request.param_bytes = func->entry->param_bytes;
	job->module = func->module;
	job->ops = ops;
	job->provider_context = context->provider_context;
	job->backend = func->module->backend;
	job->module->busy++;
	return (CUDA_SUCCESS);
}

/* The launch runs without the module lock: a long kernel blocks no other
 * module call, and an unload of its module waits for it. */
static CUresult
launch_run(launch_job *job)
{
	CUresult result;

	result = job->ops->launch(job->provider_context, job->backend,
	    &job->request);
	free(job->packed);
	pthread_mutex_lock(&module_lock);
	job->module->busy--;
	pthread_cond_broadcast(&module_idle);
	pthread_mutex_unlock(&module_lock);
	return (result);
}

/* #lizard forgives -- the eleven parameters are the signature of cuLaunchKernel in the CUDA driver API; they are folded into a launch_config at once */
CUresult
cuLaunchKernel(CUfunction f, unsigned int gridDimX, unsigned int gridDimY,
    unsigned int gridDimZ, unsigned int blockDimX, unsigned int blockDimY,
    unsigned int blockDimZ, unsigned int sharedMemBytes, CUstream hStream,
    void **kernelParams, void **extra)
{
	launch_config cfg = {
		{ gridDimX, gridDimY, gridDimZ },
		{ blockDimX, blockDimY, blockDimZ }, sharedMemBytes
	};
	struct CUctx_st *context;
	struct CUfunc_st *func;
	launch_job job;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (f == NULL)
		return (CUDA_ERROR_INVALID_HANDLE);
	if (hStream != NULL)
		return (config_refuse(CUDA_ERROR_NOT_SUPPORTED, "streams are "
		    "not implemented: a launch is synchronous, pass the null "
		    "stream"));
	memset(&job, 0, sizeof(job));
	pthread_mutex_lock(&module_lock);
	func = function_find_locked(f);
	if (func == NULL)
		result = config_refuse(CUDA_ERROR_INVALID_HANDLE, "the "
		    "function belongs to no loaded module");
	else
		result = launch_prepare(context, func, &cfg, kernelParams,
		    extra, &job);
	pthread_mutex_unlock(&module_lock);
	if (result != CUDA_SUCCESS)
		return (result);
	return (launch_run(&job));
}
