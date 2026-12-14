/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: MIT
 *
 * dg_legacy.h - the legacy pre-KMS DRM set drm-golden(8) records the errnos
 * of (Track #2381): maps, contexts, AGP, scatter-gather, locks, DMA and
 * BLOCK/UNBLOCK.  The layouts and numbers are the MIT uAPI of libdrm's drm.h.
 */

#ifndef DG_LEGACY_H
#define DG_LEGACY_H

#include "dg_drm.h"

struct drm_map {
	unsigned long	offset;
	unsigned long	size;
	int		type;
	int		flags;
	void		*handle;
	int		mtrr;
};

struct drm_block {
	int		unused;
};

struct drm_ctx {
	unsigned int	handle;
	unsigned int	flags;
};

struct drm_ctx_res {
	int		count;
	struct drm_ctx	*contexts;
};

struct drm_draw {
	unsigned int	handle;
};

struct drm_lock {
	int		context;
	int		flags;
};

struct drm_dma {
	int		context;
	int		send_count;
	int		*send_indices;
	int		*send_sizes;
	int		flags;
	int		request_count;
	int		request_size;
	int		*request_indices;
	int		*request_sizes;
	int		granted_count;
};

struct drm_agp_mode {
	unsigned long	mode;
};

struct drm_agp_buffer {
	unsigned long	size;
	unsigned long	handle;
	unsigned long	type;
	unsigned long	physical;
};

struct drm_agp_binding {
	unsigned long	handle;
	unsigned long	offset;
};

struct drm_agp_info {
	int		agp_version_major;
	int		agp_version_minor;
	unsigned long	mode;
	unsigned long	aperture_base;
	unsigned long	aperture_size;
	unsigned long	memory_allowed;
	unsigned long	memory_used;
	unsigned short	id_vendor;
	unsigned short	id_device;
};

struct drm_scatter_gather {
	unsigned long	size;
	unsigned long	handle;
};

#define DRM_IOCTL_GET_MAP		DRM_IOWR(0x04, struct drm_map)
#define DRM_IOCTL_BLOCK			DRM_IOWR(0x12, struct drm_block)
#define DRM_IOCTL_UNBLOCK		DRM_IOWR(0x13, struct drm_block)
#define DRM_IOCTL_ADD_MAP		DRM_IOWR(0x15, struct drm_map)
#define DRM_IOCTL_RM_MAP		DRM_IOW(0x1b, struct drm_map)
#define DRM_IOCTL_ADD_CTX		DRM_IOWR(0x20, struct drm_ctx)
#define DRM_IOCTL_RM_CTX		DRM_IOWR(0x21, struct drm_ctx)
#define DRM_IOCTL_MOD_CTX		DRM_IOW(0x22, struct drm_ctx)
#define DRM_IOCTL_GET_CTX		DRM_IOWR(0x23, struct drm_ctx)
#define DRM_IOCTL_SWITCH_CTX		DRM_IOW(0x24, struct drm_ctx)
#define DRM_IOCTL_NEW_CTX		DRM_IOW(0x25, struct drm_ctx)
#define DRM_IOCTL_RES_CTX		DRM_IOWR(0x26, struct drm_ctx_res)
#define DRM_IOCTL_ADD_DRAW		DRM_IOWR(0x27, struct drm_draw)
#define DRM_IOCTL_RM_DRAW		DRM_IOWR(0x28, struct drm_draw)
#define DRM_IOCTL_DMA			DRM_IOWR(0x29, struct drm_dma)
#define DRM_IOCTL_LOCK			DRM_IOW(0x2a, struct drm_lock)
#define DRM_IOCTL_UNLOCK		DRM_IOW(0x2b, struct drm_lock)
#define DRM_IOCTL_FINISH		DRM_IOW(0x2c, struct drm_lock)
#define DRM_IOCTL_AGP_ACQUIRE		DRM_IO(0x30)
#define DRM_IOCTL_AGP_RELEASE		DRM_IO(0x31)
#define DRM_IOCTL_AGP_ENABLE		DRM_IOW(0x32, struct drm_agp_mode)
#define DRM_IOCTL_AGP_INFO		DRM_IOR(0x33, struct drm_agp_info)
#define DRM_IOCTL_AGP_ALLOC		DRM_IOWR(0x34, struct drm_agp_buffer)
#define DRM_IOCTL_AGP_FREE		DRM_IOW(0x35, struct drm_agp_buffer)
#define DRM_IOCTL_AGP_BIND		DRM_IOW(0x36, struct drm_agp_binding)
#define DRM_IOCTL_AGP_UNBIND		DRM_IOW(0x37, struct drm_agp_binding)
#define DRM_IOCTL_SG_ALLOC		DRM_IOWR(0x38, struct drm_scatter_gather)
#define DRM_IOCTL_SG_FREE		DRM_IOW(0x39, struct drm_scatter_gather)

#endif /* DG_LEGACY_H */
