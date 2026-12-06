/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_internal.h"

/* The connected displays of a GPU and the head each one gets. */
struct nvc_plan {
	struct nvc_display *displays;
	uint32_t *masks;
	int *assigned;
	unsigned int count;
};

static void
nvc_plan_free(struct nvc_plan *plan)
{

	free(plan->assigned, M_NVIDIA_CONSOLE);
	free(plan->masks, M_NVIDIA_CONSOLE);
	free(plan->displays, M_NVIDIA_CONSOLE);
	memset(plan, 0, sizeof(*plan));
}

static int
nvc_plan_heads(struct nvc_gpu *gpu, struct nvc_plan *plan)
{
	unsigned int i;
	int error;

	memset(plan, 0, sizeof(*plan));
	error = nvc_get_displays(gpu, &plan->displays, &plan->count);
	if (error != 0 || plan->count == 0)
		return (error);
	plan->masks = malloc((size_t)plan->count * sizeof(*plan->masks),
	    M_NVIDIA_CONSOLE, M_WAITOK | M_ZERO);
	plan->assigned = malloc((size_t)plan->count * sizeof(*plan->assigned),
	    M_NVIDIA_CONSOLE, M_WAITOK | M_ZERO);
	/* Time: O(connected displays). Space: O(1). */
	for (i = 0; i < plan->count; i++)
		plan->masks[i] = plan->displays[i].static_info.headMask;
	error = ncp_assign_heads(plan->masks, plan->count,
	    gpu->resources.numHeads, plan->assigned);
	if (error != 0)
		nvc_plan_free(plan);
	return (error);
}

/* The firmware's resolution on a GPU, when that GPU scans the firmware out. */
struct nvc_firmware {
	int w, h, is_firmware;
};

/* The mode the policy chose for a display, read back from NVKMS. */
static int
nvc_selected_mode(struct nvc_gpu *gpu, struct nvc_display *display,
    const struct nvc_firmware *firmware, struct NvKmsKapiDisplayMode *selected)
{
	NvBool preferred, valid;
	unsigned int mode_index;
	int error;

	error = ncp_choose_mode(&nvc_mode_request, display->modes,
	    display->nmodes, firmware->w, firmware->h, firmware->is_firmware,
	    &mode_index, &display->why);
	if (error != 0) {
		printf("nvidia_console: display %u has no usable mode: %d\n",
		    (unsigned int)display->static_info.handle, error);
		return (error);
	}
	memset(selected, 0, sizeof(*selected));
	valid = NV_FALSE;
	preferred = NV_FALSE;
	if (nvc_kapi.getDisplayMode(gpu->device, display->static_info.handle,
	    mode_index, selected, &valid, &preferred) < 0 || valid != NV_TRUE ||
	    selected->timings.hVisible != display->modes[mode_index].w ||
	    selected->timings.vVisible != display->modes[mode_index].h) {
		printf("nvidia_console: display %u selected mode disappeared\n",
		    (unsigned int)display->static_info.handle);
		return (ENOENT);
	}
	return (0);
}

/* Prepares the head a display was assigned: mode, name, surface. */
static void
nvc_light_display(struct nvc_gpu *gpu, struct nvc_display *display,
    unsigned int head_index, const struct nvc_firmware *firmware)
{
	struct NvKmsKapiDisplayMode selected;
	struct nvc_head *output;
	int error;

	if (nvc_selected_mode(gpu, display, firmware, &selected) != 0)
		return;
	output = &gpu->heads[head_index];
	if (output->memory != NULL)
		return;
	output->display = display->static_info.handle;
	output->mode = selected;
	output->connector_order = (int)display->order;
	output->why = display->why;
	error = ncp_connector_name(output->connector, sizeof(output->connector),
	    NvKmsConnectorTypeString(display->connector_info.type),
	    display->connector_info.physicalIndex,
	    display->static_info.dpAddress);
	if (error != 0) {
		printf("nvidia_console: display %u connector name is invalid\n",
		    (unsigned int)display->static_info.handle);
		memset(output, 0, sizeof(*output));
		return;
	}
	error = nvc_head_prepare(gpu, head_index);
	if (error != 0) {
		printf("nvidia_console: display %u surface setup failed: %d\n",
		    (unsigned int)display->static_info.handle, error);
		return;
	}
	output->configured = 1;
}

static void
nvc_light_displays(struct nvc_gpu *gpu, const struct nvc_plan *plan)
{
	struct nvc_firmware firmware;
	unsigned int i;

	nvc_firmware_mode(gpu->pci_dev, &firmware.w, &firmware.h,
	    &firmware.is_firmware);
	/* Time: O(connected displays * modes), modes capped at 256. Space: O(1). */
	for (i = 0; i < plan->count; i++) {
		if (plan->assigned[i] < 0) {
			printf("nvidia_console: display %u has no free head\n",
			    (unsigned int)plan->displays[i].static_info.handle);
			continue;
		}
		nvc_light_display(gpu, &plan->displays[i],
		    (unsigned int)plan->assigned[i], &firmware);
	}
}

/* Validates and applies the prepared heads. */
static int
nvc_modeset_apply(struct nvc_gpu *gpu)
{
	int error;

	if (nvc_configured_count(gpu) == 0)
		return (0);
	error = nvc_modeset_validate(gpu);
	if (error == 0)
		error = nvc_modeset_commit(gpu);
	if (error != 0)
		printf("nvidia_console: modeset failed: %d\n", error);
	return (error);
}

/* Registers one lit head with vt_share. */
static void
nvc_register_head(struct nvc_gpu *gpu, unsigned int head_index)
{
	struct vt_share_output_desc desc;
	struct vt_share_output *handle;
	struct nvc_head *output;
	int error;

	output = &gpu->heads[head_index];
	memset(&desc, 0, sizeof(desc));
	desc.vso_abi = VT_SHARE_ABI_VERSION;
	desc.vso_provider = NVC_PROVIDER_NAME;
	desc.vso_dev = gpu->pci_dev;
	desc.vso_connector = output->connector;
	desc.vso_vbase = (uintptr_t)output->mapping;
	desc.vso_width = output->mode.timings.hVisible;
	desc.vso_height = output->mode.timings.vVisible;
	desc.vso_stride = output->pitch;
	desc.vso_bpp = VSC_BPP_XRGB32;
	desc.vso_roff = VSC_XRGB_RED_SHIFT;
	desc.vso_goff = VSC_XRGB_GREEN_SHIFT;
	desc.vso_boff = VSC_XRGB_BLUE_SHIFT;
	desc.vso_rlen = VSC_BYTE_BITS;
	desc.vso_glen = VSC_BYTE_BITS;
	desc.vso_blen = VSC_BYTE_BITS;
	desc.vso_memattr = nvc_memattr();
	desc.vso_connector_order = output->connector_order;
	handle = NULL;
	error = vt_share_output_register(&desc, &nvc_output_ops, gpu, &handle);
	if (error != 0) {
		printf("nvidia_console: register %s failed: %d\n",
		    output->connector, error);
		return;
	}
	ncp_slots_attach(&gpu->slots, head_index, handle);
	printf("nvidia_console: pci%u:%u:%u:%u/%s: %ux%u (%s), head %u\n",
	    (unsigned int)pci_get_domain(gpu->pci_dev),
	    (unsigned int)pci_get_bus(gpu->pci_dev),
	    (unsigned int)pci_get_slot(gpu->pci_dev),
	    (unsigned int)pci_get_function(gpu->pci_dev), output->connector,
	    (unsigned int)output->mode.timings.hVisible,
	    (unsigned int)output->mode.timings.vVisible, output->why, head_index);
}

int
nvc_start_gpu(struct nvc_gpu *gpu)
{
	struct nvc_plan plan;
	unsigned int head_index;
	int error;

	if (gpu->device != NULL)
		return (EBUSY);
	error = nvc_open_device(gpu);
	if (error != 0)
		return (error);
	error = nvc_query_resources(gpu);
	if (error == 0)
		error = nvc_plan_heads(gpu, &plan);
	if (error == 0) {
		nvc_light_displays(gpu, &plan);
		nvc_plan_free(&plan);
		error = nvc_modeset_apply(gpu);
	}
	if (error == 0 && nvc_kapi.setConsoleOwner(gpu->device, nvc_yield,
	    nvc_reclaim, gpu) != NV_TRUE) {
		printf("nvidia_console: failed to become console owner\n");
		error = EBUSY;
	}
	if (error != 0) {
		(void)nvc_stop_gpu(gpu);
		return (error);
	}
	gpu->console_owner = 1;
	/* Time: O(heads per GPU). Space: O(1). */
	for (head_index = 0; head_index < NVKMS_KAPI_MAX_HEADS; head_index++)
		if (gpu->heads[head_index].configured)
			nvc_register_head(gpu, head_index);
	if (nvc_registered_count(gpu) != 0 && gpu->resources.vtFbSize != 0 &&
	    vt_share_firmware_live(gpu->pci_dev) == 0)
		nvc_kapi.framebufferConsoleDisabled(gpu->device);
	nvc_update_gpu_count();
	return (0);
}
