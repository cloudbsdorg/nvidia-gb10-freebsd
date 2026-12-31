/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Select an image from a cuda-native OffloadBinary container.
 */
#include <stdio.h>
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

static CUresult
no_image(const struct cnfatbin_container *container, unsigned device_sm, const struct cnfatbin_candidate *list, size_t count)
{
	char holds[CUDA_REASON_MAX] = "", notes[160], head[96], tail[CUDA_REASON_MAX];
	size_t used = 0, n_notes;

	for (size_t i = 0; i < container->entries_count && used < sizeof(holds); i++) {
		const struct cnfatbin_member *m = &container->members[i];
		int n;

		if (m->image_kind != CNFATBIN_IMG_CUBIN && m->image_kind != CNFATBIN_IMG_PTX)
			continue;
		n = snprintf(holds + used, sizeof(holds) - used, "%s%s %s", used != 0 ? ", " : "",
		    m->image_kind == CNFATBIN_IMG_CUBIN ? "cubin" : "ptx", m->arch);
		if (n < 0 || (size_t)n >= sizeof(holds) - used)
			break;
		used += (size_t)n;
	}
	char text[CUDA_REASON_MAX];

	n_notes = cnfatbin_ptx_notes(list, count, device_sm, notes, sizeof(notes));
	snprintf(head, sizeof(head), "the fat binary has no image for the device (sm_%u): it holds [", device_sm);
	snprintf(tail, sizeof(tail), "]%s%s; a device loads the cubin of its own capability or PTX of its capability or of an older "
	    "one, and never an image of another generation", n_notes != 0 ? "; " : "", notes);
	cnfatbin_fit_reason(text, sizeof(text), head, used != 0 ? holds : "no image", tail);
	return (cuda_module_refuse(CUDA_ERROR_NO_BINARY_FOR_GPU, text));
}

/* The image of the device, by the one rule of cnfatbin_select (libcudart asks the same function): the cubin of the capability of
 * the device, else PTX of its capability or of an older one, else a refusal that names the device and the members.
 * Time O(members + selected bytes), space O(members + selected PTX bytes). */
static CUresult
select_image(CUmodule *module, const struct cnfatbin_container *container,
    unsigned device_sm)
{
	struct cnfatbin_candidate *list;
	size_t *member, count = 0, chosen;
	CUresult result;

	list = calloc(container->entries_count + 1, sizeof(*list));
	member = calloc(container->entries_count + 1, sizeof(*member));
	if (list == NULL || member == NULL) {
		free(list);
		free(member);
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	for (size_t i = 0; i < container->entries_count; i++) {
		const struct cnfatbin_member *m = &container->members[i];
		unsigned sm;
		char suffix;

		if (strcmp(m->triple, CNFATBIN_TRIPLE) != 0 ||
		    cncubin_parse_arch(m->arch, &sm, &suffix) != 0 ||
		    (m->image_kind != CNFATBIN_IMG_CUBIN &&
		    m->image_kind != CNFATBIN_IMG_PTX))
			continue;
		list[count] = (struct cnfatbin_candidate){
		    m->image_kind == CNFATBIN_IMG_CUBIN, sm, suffix };
		member[count++] = i;
	}
	chosen = cnfatbin_select(list, count, device_sm);
	if (chosen == CNFATBIN_NO_CANDIDATE)
		result = no_image(container, device_sm, list, count);
	else {
		const struct cnfatbin_member *m = &container->members[member[chosen]];

		if (list[chosen].is_cubin)
			result = load_cubin(module, container, m, list[chosen].sm,
			    list[chosen].suffix);
		else
			result = load_ptx(module, container->data + m->image_offset,
			    m->image_size);
	}
	free(list);
	free(member);
	return (result);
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
