/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_internal.h"

static void
nvc_output_enter(void *softc)
{

	(void)softc;
}

static void
nvc_output_leave(void *softc)
{

	(void)softc;
}

const struct vt_share_output_ops nvc_output_ops = {
	.vso_enter = nvc_output_enter,
	.vso_leave = nvc_output_leave
};

const char *
nvc_memattr(void)
{

#ifdef __amd64__
	return (nvc_kapi.systemInfo.bAllowWriteCombining ? "WC" : "UC");
#else
	return (nvc_memattr_lookup());
#endif
}

void
nvc_firmware_mode(device_t dev, int *width, int *height, int *is_firmware)
{
	struct efi_fb *efifb;
	rman_res_t start, count;
	int bar;

	*width = 0;
	*height = 0;
	*is_firmware = 0;
	efifb = (struct efi_fb *)preload_search_info(preload_kmdp,
	    MODINFO_METADATA | MODINFOMD_EFI_FB);
	if (efifb == NULL || dev == NULL)
		return;
	/* Time: O(PCI BARs per GPU). Space: O(1). */
	for (bar = 0; bar <= PCIR_MAX_BAR_0; bar++) {
		if (bus_get_resource(dev, SYS_RES_MEMORY, PCIR_BAR(bar), &start,
		    &count) != 0 || count == 0)
			continue;
		if (efifb->fb_addr < start || efifb->fb_addr - start >= count)
			continue;
		*is_firmware = 1;
		if (efifb->fb_width <= INT_MAX && efifb->fb_height <= INT_MAX) {
			*width = (int)efifb->fb_width;
			*height = (int)efifb->fb_height;
		}
		return;
	}
}

/*
 * nvc_stop_gpu: retire every output, turn the heads off and give the GPU
 * back.  Returns EBUSY, with the memory left allocated, when vt_share cannot
 * retire an output (it keeps drawing into that mapping) or the heads could
 * not be turned off (the GPU may still scan out of that memory).  A later
 * call retries from where this one stopped: outputs already retired stay
 * retired.
 */
int
nvc_stop_gpu(struct nvc_gpu *gpu)
{
	unsigned int head;

	if (ncp_slots_retire(&gpu->slots) != 0)
		return (EBUSY);
	if (gpu->device == NULL) {
		nvc_update_gpu_count();
		return (0);
	}
	if (gpu->console_owner &&
	    nvc_kapi.setConsoleOwner(gpu->device, NULL, NULL, NULL) != NV_TRUE)
		printf("nvidia_console: clearing console owner failed\n");
	gpu->console_owner = 0;
	if (gpu->owns && nvc_modeset_off(gpu) != 0) {
		printf("nvidia_console: turning the heads of GPU %u off failed; "
		    "their memory stays allocated, kldunload nvidia_console "
		    "again when the GPU answers\n",
		    (unsigned int)gpu->info.gpu_id);
		return (EBUSY);
	}
	/* Time: O(heads per GPU). Space: O(1). */
	for (head = 0; head < NVKMS_KAPI_MAX_HEADS; head++)
		if (gpu->heads[head].memory != NULL)
			nvc_head_release(gpu, head);
	if (gpu->owns)
		nvc_kapi.releaseOwnership(gpu->device);
	gpu->owns = 0;
	nvc_kapi.freeDevice(gpu->device);
	gpu->device = NULL;
	mtx_lock(&gpu->heads_lock);
	gpu->slots.yielded = 0;
	mtx_unlock(&gpu->heads_lock);
	nvc_update_gpu_count();
	return (0);
}

/* Allocates the NVKMS device and takes ownership of it. */
int
nvc_open_device(struct nvc_gpu *gpu)
{
	struct NvKmsKapiAllocateDeviceParams params;

	memset(&params, 0, sizeof(params));
	params.gpuId = gpu->info.gpu_id;
	params.migDevice = NO_MIG_DEVICE;
	params.privateData = gpu;
	params.eventCallback = nvc_event_callback;
	gpu->device = nvc_kapi.allocateDevice(&params);
	if (gpu->device == NULL) {
		printf("nvidia_console: failed to allocate an NVKMS device; "
		    "check that nvidia and nvidia_modeset loaded from the same "
		    "build\n");
		return (ENODEV);
	}
	if (nvc_kapi.declareEventInterest(gpu->device,
	    NVC_EVENTS_OF_INTEREST) != NV_TRUE) {
		printf("nvidia_console: failed to declare display event interest\n");
		nvc_kapi.freeDevice(gpu->device);
		gpu->device = NULL;
		return (EIO);
	}
	if (nvc_kapi.grabOwnership(gpu->device) != NV_TRUE) {
		printf("nvidia_console: ownership held by another client "
		    "(nvidia-drm or a compositor); nothing lit; stop that client, "
		    "then kldunload and kldload nvidia_console\n");
		nvc_kapi.freeDevice(gpu->device);
		gpu->device = NULL;
		return (EBUSY);
	}
	gpu->owns = 1;
	return (0);
}

int
nvc_query_resources(struct nvc_gpu *gpu)
{

	memset(&gpu->resources, 0, sizeof(gpu->resources));
	if (nvc_kapi.getDeviceResourcesInfo(gpu->device,
	    &gpu->resources) != NV_TRUE) {
		printf("nvidia_console: failed to query device resources\n");
		return (EIO);
	}
	if (gpu->resources.numHeads > NVKMS_KAPI_MAX_HEADS) {
		printf("nvidia_console: unsupported head count %u\n",
		    (unsigned int)gpu->resources.numHeads);
		return (ENOTSUP);
	}
	return (0);
}

static struct nvc_gpu *
nvc_free_gpu_slot(void)
{
	unsigned int index;

	/* Time: O(enumerated GPU slots). Space: O(1). */
	for (index = 0; index < NV_MAX_GPUS; index++)
		if (nvc_gpu[index].device == NULL &&
		    nvc_registered_count(&nvc_gpu[index]) == 0)
			return (&nvc_gpu[index]);
	return (NULL);
}

void
nvc_probe_all(void)
{
	struct nvc_gpu *gpu;
	nv_gpu_info_t *info;
	NvU32 count;
	unsigned int i;

	memset(&nvc_enum, 0, sizeof(nvc_enum));
	count = nvc_kapi.enumerateGpus(nvc_enum_callback);
	if (count == 0) {
		printf("nvidia_console: no NVIDIA GPU reported by NVKMS\n");
		return;
	}
	if (count > nvc_enum.count)
		printf("nvidia_console: GPU enumeration exceeded %u slots\n",
		    (unsigned int)NV_MAX_GPUS);
	/* Time: O(enumerated GPUs * displays * modes). Space: O(GPUs). */
	for (i = 0; i < nvc_enum.count; i++) {
		gpu = nvc_free_gpu_slot();
		if (gpu == NULL)
			break;
		info = &nvc_enum.info[i].gpuInfo;
		gpu->info = *info;
		if (info->os_device_ptr != NULL)
			gpu->pci_dev = device_get_parent((device_t)info->os_device_ptr);
		else
			gpu->pci_dev = pci_find_dbsf(info->pci_info.domain,
			    info->pci_info.bus, info->pci_info.slot,
			    info->pci_info.function);
		if (gpu->pci_dev == NULL) {
			printf("nvidia_console: GPU %u has no PCI device\n",
			    (unsigned int)info->gpu_id);
			continue;
		}
		(void)nvc_start_gpu(gpu);
	}
}
