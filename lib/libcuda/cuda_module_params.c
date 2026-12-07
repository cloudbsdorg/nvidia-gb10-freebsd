/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The parameters of a launch.  The CUDA driver API offers two forms: the
 * kernelParams form names one value per parameter, and the extra form
 * names a buffer the caller packed itself.  Both are packed into the
 * layout the kernel declares, so the provider reads the parameters the way
 * the kernel expects them.
 */
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_module_internal.h"

#define EXTRA_WORDS_MAX 16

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

CUresult
cuda_module_pack_params(const cuda_ptx_entry *entry, void **kernel_params,
    void **extra, unsigned char **buffer)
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
