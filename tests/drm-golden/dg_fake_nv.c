/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_fake_nv.c - the scripted answers to the 24 DRM_NVIDIA_* ioctls and the
 * legacy pre-KMS set (Track #2381).  The good calls answer what today's module
 * answers when the call needs no NVIDIA userspace; the bad pads, bad handles
 * and the no-modeset answers are the EINVAL/EOPNOTSUPP the recorder probes for.
 */

#include "dg.h"
#include "dg_fake.h"
#include "dg_legacy.h"
#include "nvidia-drm-ioctl.h"

#include <errno.h>
#include <string.h>

static int
modeset(void)
{
	return (dg_modeset_override >= 0 ? dg_modeset_override : 1);
}

#define FAKE_DPY_ID		1
#define FAKE_BAD_HANDLE		0xffffffffu
#define FAKE_UNIQUE_BASE	0x1000u

/* The answer every refused call gives. */
static int
nv_invalid(void)
{
	errno = EINVAL;
	return (-1);
}

/* The calls this module answers EINVAL to whatever the arguments. */
static const unsigned long always_invalid[] = {
	DRM_IOCTL_NVIDIA_GEM_IMPORT_NVKMS_MEMORY,
	DRM_IOCTL_NVIDIA_GEM_IMPORT_USERSPACE_MEMORY,
	DRM_IOCTL_NVIDIA_PRIME_FENCE_CONTEXT_CREATE,
	DRM_IOCTL_NVIDIA_GEM_PRIME_FENCE_ATTACH,
	DRM_IOCTL_NVIDIA_GEM_EXPORT_NVKMS_MEMORY,
	DRM_IOCTL_NVIDIA_GEM_EXPORT_DMABUF_MEMORY,
	DRM_IOCTL_NVIDIA_GEM_ALLOC_NVKMS_MEMORY,
	DRM_IOCTL_NVIDIA_GRANT_PERMISSIONS,
	DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CTX_CREATE,
	DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CREATE,
	DRM_IOCTL_NVIDIA_SEMSURF_FENCE_WAIT,
	DRM_IOCTL_NVIDIA_SEMSURF_FENCE_ATTACH,
};

/* The calls that need the modeset knob on: EOPNOTSUPP when it is off. */
static const unsigned long needs_modeset[] = {
	DRM_IOCTL_NVIDIA_GET_CRTC_CRC32,
	DRM_IOCTL_NVIDIA_GET_CRTC_CRC32_V2,
	DRM_IOCTL_NVIDIA_GEM_IMPORT_NVKMS_MEMORY,
	DRM_IOCTL_NVIDIA_GEM_EXPORT_NVKMS_MEMORY,
	DRM_IOCTL_NVIDIA_GEM_MAP_OFFSET,
	DRM_IOCTL_NVIDIA_GEM_ALLOC_NVKMS_MEMORY,
	DRM_IOCTL_NVIDIA_GEM_EXPORT_DMABUF_MEMORY,
	DRM_IOCTL_NVIDIA_DMABUF_SUPPORTED,
	DRM_IOCTL_NVIDIA_GET_DPY_ID_FOR_CONNECTOR_ID,
	DRM_IOCTL_NVIDIA_GET_CONNECTOR_ID_FOR_DPY_ID,
	DRM_IOCTL_NVIDIA_GRANT_PERMISSIONS,
	DRM_IOCTL_NVIDIA_REVOKE_PERMISSIONS,
	DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CTX_CREATE,
	DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CREATE,
	DRM_IOCTL_NVIDIA_SEMSURF_FENCE_WAIT,
	DRM_IOCTL_NVIDIA_SEMSURF_FENCE_ATTACH,
};

static int
nv_needs_modeset(unsigned long req)
{
	size_t i;

	for (i = 0; i < sizeof(needs_modeset) / sizeof(needs_modeset[0]); i++)
		if (req == needs_modeset[i])
			return (1);
	return (0);
}

static int
nv_crc32(struct drm_nvidia_get_crtc_crc32_params *p)
{
	if (p->crtc_id != FAKE_CRTC_ID)
		return (nv_invalid());
	p->crc32 = 0x12345678u;
	return (0);
}

static int
nv_crc32_v2(struct drm_nvidia_get_crtc_crc32_v2_params *p)
{
	if (p->crtc_id != FAKE_CRTC_ID)
		return (nv_invalid());
	p->crc32.compositorCrc32.value = 0x11111111u;
	p->crc32.compositorCrc32.supported = 1;
	p->crc32.rasterGeneratorCrc32.value = 0x22222222u;
	p->crc32.rasterGeneratorCrc32.supported = 1;
	p->crc32.outputCrc32.value = 0x33333333u;
	p->crc32.outputCrc32.supported = 1;
	return (0);
}

static int
nv_dev_info(struct drm_nvidia_get_dev_info_params *p)
{
	p->gpu_id = 0;
	p->mig_device = 0;
	p->primary_index = 1;
	p->supports_alloc = 1;
	p->generic_page_kind = 6;
	p->page_kind_generation = 2;
	p->sector_layout = 0;
	p->supports_sync_fd = 1;
	p->supports_semsurf = 1;
	return (0);
}

static int
nv_client_capability(const struct fake_fd *f,
    struct drm_nvidia_get_client_capability_params *p)
{
	if (p->capability < 1 || p->capability > FAKE_CAPS)
		return (nv_invalid());
	p->value = f->caps[p->capability - 1];
	return (0);
}

/* A handle of 0 or the bad handle names no object. */
static int
nv_handle_missing(uint32_t handle)
{
	return (handle == 0 || handle == FAKE_BAD_HANDLE);
}

static int
nv_map_offset(struct drm_nvidia_gem_map_offset_params *p)
{
	if (nv_handle_missing(p->handle))
		return (nv_invalid());
	p->offset = FAKE_MAP_BASE + (uint64_t)p->handle * FAKE_MAP_STEP;
	return (0);
}

static int
nv_identify(struct drm_nvidia_gem_identify_object_params *p)
{
	if (nv_handle_missing(p->handle))
		return (nv_invalid());
	p->object_type = NV_GEM_OBJECT_NVKMS;
	return (0);
}

static int
nv_dpy_for_connector(struct drm_nvidia_get_dpy_id_for_connector_id_params *p)
{
	if (p->connectorId != FAKE_CONNECTOR_ID)
		return (nv_invalid());
	p->dpyId = FAKE_DPY_ID;
	return (0);
}

static int
nv_connector_for_dpy(struct drm_nvidia_get_connector_id_for_dpy_id_params *p)
{
	if (p->dpyId != FAKE_DPY_ID)
		return (nv_invalid());
	p->connectorId = FAKE_CONNECTOR_ID;
	return (0);
}

static int
nv_revoke(const struct drm_nvidia_revoke_permissions_params *p)
{
	if (p->dpyId != FAKE_DPY_ID || p->type != NV_DRM_PERMISSIONS_TYPE_MODESET)
		return (nv_invalid());
	return (0);
}

int
fake_nvidia(int fd, unsigned long req, void *arg)
{
	struct fake_fd *f = &fake.fd[fd - FAKE_FD_BASE];
	size_t i;

	if (modeset() != 1 && nv_needs_modeset(req)) {
		errno = EOPNOTSUPP;
		return (-1);
	}
	for (i = 0; i < sizeof(always_invalid) / sizeof(always_invalid[0]); i++)
		if (req == always_invalid[i])
			return (nv_invalid());
	switch (req) {
	case DRM_IOCTL_NVIDIA_GET_CRTC_CRC32:
		return (nv_crc32(arg));
	case DRM_IOCTL_NVIDIA_GET_CRTC_CRC32_V2:
		return (nv_crc32_v2(arg));
	case DRM_IOCTL_NVIDIA_GET_DEV_INFO:
		return (nv_dev_info(arg));
	case DRM_IOCTL_NVIDIA_FENCE_SUPPORTED:
		return (0);
	case DRM_IOCTL_NVIDIA_GET_CLIENT_CAPABILITY:
		return (nv_client_capability(f, arg));
	case DRM_IOCTL_NVIDIA_GEM_MAP_OFFSET:
		return (nv_map_offset(arg));
	case DRM_IOCTL_NVIDIA_GEM_IDENTIFY_OBJECT:
		return (nv_identify(arg));
	case DRM_IOCTL_NVIDIA_DMABUF_SUPPORTED:
		return (0);
	case DRM_IOCTL_NVIDIA_GET_DPY_ID_FOR_CONNECTOR_ID:
		return (nv_dpy_for_connector(arg));
	case DRM_IOCTL_NVIDIA_GET_CONNECTOR_ID_FOR_DPY_ID:
		return (nv_connector_for_dpy(arg));
	case DRM_IOCTL_NVIDIA_REVOKE_PERMISSIONS:
		return (nv_revoke(arg));
	case DRM_IOCTL_NVIDIA_GET_DRM_FILE_UNIQUE_ID:
		((struct drm_nvidia_get_drm_file_unique_id_params *)arg)->id =
		    FAKE_UNIQUE_BASE + (uint64_t)(fd - FAKE_FD_BASE);
		return (0);
	default:
		return (FAKE_NOT_MINE);
	}
}

/* The legacy pre-KMS calls: this module answers every one EOPNOTSUPP. */
static const unsigned long legacy_requests[] = {
	DRM_IOCTL_GET_MAP, DRM_IOCTL_BLOCK, DRM_IOCTL_UNBLOCK,
	DRM_IOCTL_ADD_MAP, DRM_IOCTL_RM_MAP, DRM_IOCTL_ADD_CTX,
	DRM_IOCTL_RM_CTX, DRM_IOCTL_MOD_CTX, DRM_IOCTL_GET_CTX,
	DRM_IOCTL_SWITCH_CTX, DRM_IOCTL_NEW_CTX, DRM_IOCTL_RES_CTX,
	DRM_IOCTL_ADD_DRAW, DRM_IOCTL_RM_DRAW, DRM_IOCTL_DMA,
	DRM_IOCTL_LOCK, DRM_IOCTL_UNLOCK, DRM_IOCTL_FINISH,
	DRM_IOCTL_AGP_ACQUIRE, DRM_IOCTL_AGP_RELEASE, DRM_IOCTL_AGP_ENABLE,
	DRM_IOCTL_AGP_INFO, DRM_IOCTL_AGP_ALLOC, DRM_IOCTL_AGP_FREE,
	DRM_IOCTL_AGP_BIND, DRM_IOCTL_AGP_UNBIND, DRM_IOCTL_SG_ALLOC,
	DRM_IOCTL_SG_FREE,
};

int
fake_legacy(unsigned long req, void *arg)
{
	size_t i;

	(void)arg;
	for (i = 0; i < sizeof(legacy_requests) / sizeof(legacy_requests[0]);
	    i++)
		if (req == legacy_requests[i]) {
			errno = EOPNOTSUPP;
			return (-1);
		}
	return (FAKE_NOT_MINE);
}
