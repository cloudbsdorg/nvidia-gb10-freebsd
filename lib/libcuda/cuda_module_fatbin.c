/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Select an image from a cuda-native OffloadBinary container.
 */
#include <stdlib.h>
#include <string.h>

#include "cncubin.h"
#include "cnfatbin.h"
#include "cuda_module_internal.h"

static CUresult
load_ptx(CUmodule *module, const uint8_t *image, size_t bytes)
{
	static const char magic[] = CNCUBIN_MAGIC_LINE;
	char *text;
	CUresult result;

	/* Never let a text member invoke the lengthless cubin reader. */
	if (bytes == 0 || memchr(image, '\0', bytes - 1) != NULL)
		return (CUDA_ERROR_INVALID_IMAGE);
	if (bytes >= sizeof(magic) - 1 &&
	    memcmp(image, magic, sizeof(magic) - 1) == 0)
		return (CUDA_ERROR_INVALID_IMAGE);
	text = malloc(bytes + 1);
	if (text == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	memcpy(text, image, bytes);
	text[bytes] = '\0';
	result = cuModuleLoadData(module, text);
	free(text);
	return (result);
}

static CUresult
load_cubin(CUmodule *module, const struct cnfatbin_container *container,
    const struct cnfatbin_member *member, unsigned sm, char suffix)
{
	const uint8_t *image = container->data + member->image_offset;
	struct cncubin_info info;

	if (cncubin_open(image, member->image_size, &info) != CNCUBIN_OK ||
	    info.sm != sm || info.suffix != suffix)
		return (CUDA_ERROR_INVALID_IMAGE);
	return (cuModuleLoadData(module, image));
}

/* Prefer an exact cubin, then the highest compatible PTX target.
 * Time O(members + selected bytes), space O(selected PTX bytes). */
static CUresult
select_image(CUmodule *module, const struct cnfatbin_container *container,
    unsigned device_sm)
{
	const struct cnfatbin_member *ptx = NULL;
	unsigned best = 0;

	for (size_t i = 0; i < container->entries_count; i++) {
		const struct cnfatbin_member *m = &container->members[i];
		unsigned sm;
		char suffix;

		if (strcmp(m->triple, CNFATBIN_TRIPLE) != 0 ||
		    cncubin_parse_arch(m->arch, &sm, &suffix) != 0)
			continue;
		if (m->image_kind == CNFATBIN_IMG_CUBIN && sm == device_sm)
			return (load_cubin(module, container, m, sm, suffix));
		if (m->image_kind != CNFATBIN_IMG_PTX || sm > device_sm ||
		    sm <= best || (suffix != 0 && sm != device_sm))
			continue;
		ptx = m;
		best = sm;
	}
	if (ptx == NULL)
		return (CUDA_ERROR_NO_BINARY_FOR_GPU);
	return (load_ptx(module, container->data + ptx->image_offset,
	    ptx->image_size));
}

CUresult
cuModuleLoadFatBinary(CUmodule *module, const void *fatCubin)
{
	struct cnfatbin_container container;
	enum cnfatbin_error error;
	CUcontext context;
	int version;
	CUresult result;

	if (module == NULL || fatCubin == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	result = cuda_module_device_version(context, &version);
	if (result != CUDA_SUCCESS)
		return (result);
	*module = NULL;
	error = cnfatbin_open(fatCubin, cnfatbin_bound(fatCubin), &container);
	if (error == CNFATBIN_E_NOMEM)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	if (error != CNFATBIN_OK)
		return (cuda_module_refuse(CUDA_ERROR_INVALID_IMAGE,
		    cnfatbin_strerror(error)));
	result = select_image(module, &container, (unsigned)version);
	cnfatbin_close(&container);
	return (result);
}
