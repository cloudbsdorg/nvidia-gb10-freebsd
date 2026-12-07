/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_internal.h"

static void
nvc_zero_mapping(uintptr_t mapping, uint64_t size)
{
	uint64_t offset;

	/* Time: O(mapping size / 4). Space: O(1). */
	for (offset = 0; offset < size; offset += sizeof(uint32_t))
		*(volatile uint32_t *)(mapping + offset) = 0;
}

static int
nvc_format_supported(const struct nvc_gpu *gpu,
    enum NvKmsSurfaceMemoryFormat format)
{

	return ((gpu->resources.supportedSurfaceMemoryFormats[
	    NVKMS_KAPI_LAYER_PRIMARY_IDX] & ((NvU64)1 << format)) != 0);
}

void
nvc_head_release(struct nvc_gpu *gpu, unsigned int head)
{
	struct nvc_head *output;

	output = &gpu->heads[head];
	if (output->surface != NULL)
		nvc_kapi.destroySurface(gpu->device, output->surface);
	if (output->mapping != NULL)
		nvc_kapi.unmapMemory(gpu->device, output->memory,
		    NVKMS_KAPI_MAPPING_TYPE_KERNEL, output->mapping);
	if (output->memory != NULL)
		nvc_kapi.freeMemory(gpu->device, output->memory);
	memset(output, 0, sizeof(*output));
}

unsigned int
nvc_configured_count(const struct nvc_gpu *gpu)
{
	unsigned int count, head;

	count = 0;
	/* Time: O(heads per GPU). Space: O(1). */
	for (head = 0; head < NVKMS_KAPI_MAX_HEADS; head++)
		if (gpu->heads[head].configured)
			count++;
	return (count);
}

unsigned int
nvc_registered_count(const struct nvc_gpu *gpu)
{
	unsigned int count, head;

	count = 0;
	/* Time: O(heads per GPU). Space: O(1). */
	for (head = 0; head < NVKMS_KAPI_MAX_HEADS; head++)
		if (gpu->heads[head].output != NULL)
			count++;
	return (count);
}

void
nvc_update_gpu_count(void)
{
	unsigned int count, index;

	count = 0;
	/* Time: O(enumerated GPU slots * heads per GPU). Space: O(1). */
	for (index = 0; index < NV_MAX_GPUS; index++)
		if (nvc_configured_count(&nvc_gpu[index]) != 0)
			count++;
	atomic_store_rel_int(&nvc_lit_gpus, (int)count);
}

static void
nvc_build_config(struct nvc_gpu *gpu,
    struct NvKmsKapiRequestedModeSetConfig *config, int enable)
{
	struct NvKmsKapiHeadRequestedConfig *head_config;
	struct NvKmsKapiLayerConfig *layer;
	struct nvc_head *output;
	unsigned int head;

	memset(config, 0, sizeof(*config));
	/* Time: O(heads per GPU). Space: O(1). */
	for (head = 0; head < NVKMS_KAPI_MAX_HEADS; head++) {
		output = &gpu->heads[head];
		if (!output->configured)
			continue;
		config->headsMask |= (NvU32)1 << head;
		head_config = &config->headRequestedConfig[head];
		head_config->flags.activeChanged = NV_TRUE;
		head_config->flags.displaysChanged = NV_TRUE;
		layer = &head_config->layerRequestedConfig[
		    NVKMS_KAPI_LAYER_PRIMARY_IDX].config;
		head_config->layerRequestedConfig[
		    NVKMS_KAPI_LAYER_PRIMARY_IDX].flags.surfaceChanged = NV_TRUE;
		if (!enable)
			continue;
		head_config->modeSetConfig.bActive = NV_TRUE;
		head_config->modeSetConfig.numDisplays = NVC_DISPLAYS_PER_HEAD;
		head_config->modeSetConfig.displays[NVC_HEAD_DISPLAY_SLOT] = output->display;
		head_config->modeSetConfig.mode = output->mode;
		head_config->flags.modeChanged = NV_TRUE;
		layer->surface = output->surface;
		layer->compParams.compMode = NVKMS_COMPOSITION_BLENDING_MODE_OPAQUE;
		layer->compParams.surfaceAlpha = NVC_ALPHA_OPAQUE;
		layer->srcWidth = (NvU16)output->mode.timings.hVisible;
		layer->srcHeight = (NvU16)output->mode.timings.vVisible;
		layer->dstWidth = (NvU16)output->mode.timings.hVisible;
		layer->dstHeight = (NvU16)output->mode.timings.vVisible;
		head_config->layerRequestedConfig[
		    NVKMS_KAPI_LAYER_PRIMARY_IDX].flags.srcWHChanged = NV_TRUE;
		head_config->layerRequestedConfig[
		    NVKMS_KAPI_LAYER_PRIMARY_IDX].flags.dstWHChanged = NV_TRUE;
	}
}

int
nvc_modeset_commit(struct nvc_gpu *gpu)
{
	struct NvKmsKapiRequestedModeSetConfig *config;
	struct NvKmsKapiModeSetReplyConfig reply;

	if (nvc_configured_count(gpu) == 0)
		return (0);
	/*
	 * The mode-set request is kilobytes: it lives on the heap, not in
	 * a stack frame.  malloc() with M_WAITOK does not fail.
	 */
	config = malloc(sizeof(*config), M_NVIDIA_CONSOLE, M_WAITOK | M_ZERO);
	nvc_build_config(gpu, config, 1);
	memset(&reply, 0, sizeof(reply));
	if (nvc_kapi.applyModeSetConfig(gpu->device, config, &reply,
	    NV_TRUE) != NV_TRUE) {
		free(config, M_NVIDIA_CONSOLE);
		return (EINVAL);
	}
	free(config, M_NVIDIA_CONSOLE);
	return (0);
}

int
nvc_modeset_validate(struct nvc_gpu *gpu)
{
	struct NvKmsKapiRequestedModeSetConfig *config;
	struct NvKmsKapiModeSetReplyConfig reply;
	struct nvc_head *output;
	unsigned int head, last;
	int found;

	if (nvc_configured_count(gpu) == 0)
		return (ENOENT);
	/*
	 * The mode-set request is kilobytes: it lives on the heap, not in
	 * a stack frame.  malloc() with M_WAITOK does not fail.
	 */
	config = malloc(sizeof(*config), M_NVIDIA_CONSOLE, M_WAITOK | M_ZERO);
	/* Time: O(heads per GPU squared), bounded by four. Space: O(1). */
	for (;;) {
		nvc_build_config(gpu, config, 1);
		memset(&reply, 0, sizeof(reply));
		if (nvc_kapi.applyModeSetConfig(gpu->device, config, &reply,
		    NV_FALSE) == NV_TRUE) {
			free(config, M_NVIDIA_CONSOLE);
			return (0);
		}
		found = 0;
		last = 0;
		/* Time: O(heads per GPU). Space: O(1). */
		for (head = 0; head < NVKMS_KAPI_MAX_HEADS; head++) {
			output = &gpu->heads[head];
			if (output->configured && (!found ||
			    output->connector_order >
			    gpu->heads[last].connector_order)) {
				last = head;
				found = 1;
			}
		}
		if (!found) {
			free(config, M_NVIDIA_CONSOLE);
			return (ENOENT);
		}
		output = &gpu->heads[last];
		printf("nvidia_console: dropping %s on head %u after validation failure\n",
		    output->connector, last);
		output->configured = 0;
		nvc_head_release(gpu, last);
		/*
		 * The count check that used to open this loop sits here now:
		 * a head was just dropped, and the loop runs again only
		 * when a head is still configured.
		 */
		if (nvc_configured_count(gpu) == 0) {
			free(config, M_NVIDIA_CONSOLE);
			return (ENOENT);
		}
	}
}

int
nvc_modeset_off(struct nvc_gpu *gpu)
{
	struct NvKmsKapiRequestedModeSetConfig *config;
	struct NvKmsKapiModeSetReplyConfig reply;
	unsigned int head;
	int error;

	if (nvc_configured_count(gpu) == 0)
		return (0);
	/*
	 * The mode-set request is kilobytes: it lives on the heap, not in
	 * a stack frame.  malloc() with M_WAITOK does not fail.
	 */
	config = malloc(sizeof(*config), M_NVIDIA_CONSOLE, M_WAITOK | M_ZERO);
	nvc_build_config(gpu, config, 0);
	memset(&reply, 0, sizeof(reply));
	error = nvc_kapi.applyModeSetConfig(gpu->device, config, &reply,
	    NV_TRUE) == NV_TRUE ? 0 : EINVAL;
	free(config, M_NVIDIA_CONSOLE);
	if (error == 0) {
		/* Time: O(heads per GPU). Space: O(1). */
		for (head = 0; head < NVKMS_KAPI_MAX_HEADS; head++)
			gpu->heads[head].configured = 0;
	}
	return (error);
}

int
nvc_head_prepare(struct nvc_gpu *gpu, unsigned int number)
{
	struct NvKmsKapiCreateSurfaceParams surface;
	struct NvKmsKapiAllocateMemoryParams allocation;
	struct nvc_head *output;
	enum NvKmsSurfaceMemoryFormat format;
	NvU8 compressible;
	uint64_t size;
	uint32_t pitch;
	void *mapping;

	output = &gpu->heads[number];
	pitch = ncp_pitch(output->mode.timings.hVisible, VSC_BYTES_PER_PIXEL,
	    gpu->resources.caps.pitchAlignment);
	if (pitch == 0)
		return (EINVAL);
	size = (uint64_t)pitch * output->mode.timings.vVisible;
	if (size == 0 || size > UINTPTR_MAX)
		return (EOVERFLOW);
	memset(&allocation, 0, sizeof(allocation));
	compressible = 0;
	allocation.layout = NvKmsSurfaceMemoryLayoutPitch;
	allocation.type = NVKMS_KAPI_ALLOCATION_TYPE_SCANOUT;
	allocation.size = size;
	allocation.noDisplayCaching = NV_TRUE;
	allocation.useVideoMemory = gpu->resources.caps.hasVideoMemory ?
	    NV_TRUE : NV_FALSE;
	allocation.compressible = &compressible;
	output->memory = nvc_kapi.allocateMemory(gpu->device, &allocation);
	if (output->memory == NULL)
		return (ENOMEM);
	mapping = NULL;
	if (nvc_kapi.mapMemory(gpu->device, output->memory,
	    NVKMS_KAPI_MAPPING_TYPE_KERNEL, &mapping) != NV_TRUE || mapping == NULL)
		goto fail;
	output->mapping = mapping;
	output->mapping_size = size;
	output->pitch = pitch;
	nvc_zero_mapping((uintptr_t)mapping, size);
	if (nvc_format_supported(gpu, NvKmsSurfaceMemoryFormatX8R8G8B8))
		format = NvKmsSurfaceMemoryFormatX8R8G8B8;
	else if (nvc_format_supported(gpu, NvKmsSurfaceMemoryFormatA8R8G8B8))
		format = NvKmsSurfaceMemoryFormatA8R8G8B8;
	else {
		printf("nvidia_console: %s has no X8R8G8B8 or A8R8G8B8 primary surface\n",
		    output->connector);
		goto fail;
	}
	memset(&surface, 0, sizeof(surface));
	surface.planes[0].memory = output->memory;
	surface.planes[0].offset = 0;
	surface.planes[0].pitch = pitch;
	surface.width = output->mode.timings.hVisible;
	surface.height = output->mode.timings.vVisible;
	surface.format = format;
	surface.explicit_layout = NV_FALSE;
	output->surface = nvc_kapi.createSurface(gpu->device, &surface);
	if (output->surface == NULL)
		goto fail;
	return (0);
fail:
	nvc_head_release(gpu, number);
	return (ENOMEM);
}

static void
nvc_collect_modes(struct nvc_gpu *gpu, struct nvc_display *display)
{
	struct NvKmsKapiDisplayMode mode;
	struct ncp_mode *policy;
	NvBool preferred, valid;
	unsigned int index;
	int result;

	/* Time: O(number of modes), capped at 256. Space: O(1). */
	for (index = 0; index < NVC_MAX_MODES; index++) {
		memset(&mode, 0, sizeof(mode));
		valid = NV_FALSE;
		preferred = NV_FALSE;
		result = nvc_kapi.getDisplayMode(gpu->device,
		    display->static_info.handle, index, &mode, &valid, &preferred);
		if (result < 0) {
			printf("nvidia_console: display %u mode enumeration failed at %u\n",
			    (unsigned int)display->static_info.handle, index);
			break;
		}
		policy = &display->modes[display->nmodes++];
		policy->w = mode.timings.hVisible;
		policy->h = mode.timings.vVisible;
		policy->refresh_mhz = mode.timings.refreshRate;
		policy->valid = valid == NV_TRUE && policy->w != 0 &&
		    policy->h != 0;
		policy->preferred = preferred == NV_TRUE;
		if (result == 0)
			break;
	}
}

int
nvc_get_displays(struct nvc_gpu *gpu, struct nvc_display **displays_out,
    unsigned int *count_out)
{
	struct NvKmsKapiDynamicDisplayParams *dynamic;
	struct nvc_display *displays, *display;
	NvKmsKapiDisplay *handles;
	NvU32 count, returned;
	unsigned int i, used;

	*displays_out = NULL;
	*count_out = 0;
	count = 0;
	if (nvc_kapi.getDisplays(gpu->device, &count, NULL) != NV_TRUE)
		return (EIO);
	if (count == 0)
		return (0);
	handles = malloc((size_t)count * sizeof(*handles), M_NVIDIA_CONSOLE,
	    M_WAITOK | M_ZERO);
	returned = count;
	if (nvc_kapi.getDisplays(gpu->device, &returned, handles) != NV_TRUE) {
		free(handles, M_NVIDIA_CONSOLE);
		return (EIO);
	}
	if (returned < count)
		count = returned;
	displays = malloc((size_t)count * sizeof(*displays), M_NVIDIA_CONSOLE,
	    M_WAITOK | M_ZERO);
	/*
	 * The dynamic display parameters are kilobytes: they live on the
	 * heap, not in a stack frame.  malloc() with M_WAITOK does not
	 * fail.
	 */
	dynamic = malloc(sizeof(*dynamic), M_NVIDIA_CONSOLE, M_WAITOK | M_ZERO);
	used = 0;
	/* Time: O(display handles). Space: O(display handles). */
	for (i = 0; i < count; i++) {
		display = &displays[used];
		memset(display, 0, sizeof(*display));
		if (nvc_kapi.getStaticDisplayInfo(gpu->device, handles[i],
		    &display->static_info) != NV_TRUE) {
			printf("nvidia_console: display %u has no static information\n",
			    (unsigned int)handles[i]);
			continue;
		}
		if (nvc_kapi.getConnectorInfo(gpu->device,
		    display->static_info.connectorHandle,
		    &display->connector_info) != NV_TRUE) {
			printf("nvidia_console: display %u has no connector information\n",
			    (unsigned int)handles[i]);
			continue;
		}
		memset(dynamic, 0, sizeof(*dynamic));
		dynamic->handle = handles[i];
		dynamic->edid.bufferSize = sizeof(dynamic->edid.buffer);
		if (nvc_kapi.getDynamicDisplayInfo(gpu->device, dynamic) != NV_TRUE) {
			printf("nvidia_console: display %u connection query failed\n",
			    (unsigned int)handles[i]);
			continue;
		}
		if (!dynamic->connected) {
			memset(display, 0, sizeof(*display));
			continue;
		}
		display->order = i;
		nvc_collect_modes(gpu, display);
		used++;
	}
	free(dynamic, M_NVIDIA_CONSOLE);
	free(handles, M_NVIDIA_CONSOLE);
	*displays_out = displays;
	*count_out = used;
	return (0);
}
