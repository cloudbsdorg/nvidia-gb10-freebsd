/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_legacy.c - record the errnos of the legacy pre-KMS DRM set, for
 * drm-golden(8) (Track #2381).  Nothing here is meant to work: the golden
 * fixture records exactly what today's core answers, so the native core can
 * answer the same thing instead of crashing or guessing.
 */

#include "dg.h"
#include "dg_legacy.h"

#include <errno.h>
#include <string.h>

#define LEGACY_ARG_MAX	256

struct legacy_row {
	const char	*name;
	unsigned long	req;
	int		no_arg;
};

static const struct legacy_row rows[] = {
	{ "get_map", DRM_IOCTL_GET_MAP, 0 },
	{ "block", DRM_IOCTL_BLOCK, 0 },
	{ "unblock", DRM_IOCTL_UNBLOCK, 0 },
	{ "add_map", DRM_IOCTL_ADD_MAP, 0 },
	{ "rm_map", DRM_IOCTL_RM_MAP, 0 },
	{ "add_ctx", DRM_IOCTL_ADD_CTX, 0 },
	{ "rm_ctx", DRM_IOCTL_RM_CTX, 0 },
	{ "mod_ctx", DRM_IOCTL_MOD_CTX, 0 },
	{ "get_ctx", DRM_IOCTL_GET_CTX, 0 },
	{ "switch_ctx", DRM_IOCTL_SWITCH_CTX, 0 },
	{ "new_ctx", DRM_IOCTL_NEW_CTX, 0 },
	{ "res_ctx", DRM_IOCTL_RES_CTX, 0 },
	{ "add_draw", DRM_IOCTL_ADD_DRAW, 0 },
	{ "rm_draw", DRM_IOCTL_RM_DRAW, 0 },
	{ "dma", DRM_IOCTL_DMA, 0 },
	{ "lock", DRM_IOCTL_LOCK, 0 },
	{ "unlock", DRM_IOCTL_UNLOCK, 0 },
	{ "finish", DRM_IOCTL_FINISH, 0 },
	{ "agp_acquire", DRM_IOCTL_AGP_ACQUIRE, 1 },
	{ "agp_release", DRM_IOCTL_AGP_RELEASE, 1 },
	{ "agp_enable", DRM_IOCTL_AGP_ENABLE, 0 },
	{ "agp_info", DRM_IOCTL_AGP_INFO, 0 },
	{ "agp_alloc", DRM_IOCTL_AGP_ALLOC, 0 },
	{ "agp_free", DRM_IOCTL_AGP_FREE, 0 },
	{ "agp_bind", DRM_IOCTL_AGP_BIND, 0 },
	{ "agp_unbind", DRM_IOCTL_AGP_UNBIND, 0 },
	{ "sg_alloc", DRM_IOCTL_SG_ALLOC, 0 },
	{ "sg_free", DRM_IOCTL_SG_FREE, 0 },
};

struct djv *
dg_record_legacy(int fd)
{
	struct djv *array = djv_arr();
	unsigned char arg[LEGACY_ARG_MAX];
	size_t i;

	for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
		struct djv *entry = djv_obj();
		int rc;

		memset(arg, 0, sizeof(arg));
		rc = dg_ops_call(fd, rows[i].req,
		    rows[i].no_arg ? NULL : (void *)arg);
		djv_put_str(entry, "name", rows[i].name);
		djv_put_uint(entry, "request", rows[i].req);
		djv_put_int(entry, "rc", rc);
		djv_put_int(entry, "errno", rc < 0 ? errno : 0);
		djv_put_str(entry, "errno_name",
		    dg_errno_name(rc < 0 ? errno : 0));
		djv_push(array, entry);
	}
	return (array);
}
