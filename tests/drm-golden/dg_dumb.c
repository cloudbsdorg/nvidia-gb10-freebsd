/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_dumb.c - dumb buffer creation, mapping and mmap read-back, for
 * drm-golden(8) (Track #2381).  A table of sizes shows the driver's pitch
 * rounding, the size it reports and what a mapped buffer reads back as.
 */

#include "dg.h"

#include <sys/mman.h>

#include <errno.h>
#include <string.h>

struct dumb_size {
	uint32_t	width;
	uint32_t	height;
	uint32_t	bpp;
};

static const struct dumb_size sizes[DG_DUMB_SIZES] = {
	{ 64, 64, 32 },
	{ 100, 100, 16 },
	{ 1920, 1080, 32 },
	{ 1, 1, 32 },
};

struct djv *
dg_record_dumb(int fd)
{
	struct djv *array = djv_arr();
	int i;

	for (i = 0; i < DG_DUMB_SIZES; i++) {
		struct drm_mode_create_dumb create;
		struct drm_mode_map_dumb map;
		struct drm_mode_destroy_dumb destroy;
		struct djv *entry = djv_obj();
		struct djv *readback;
		unsigned char *mapped;
		size_t want;
		int rc, errnum, zero = 1;
		size_t k;

		memset(&create, 0, sizeof(create));
		create.width = sizes[i].width;
		create.height = sizes[i].height;
		create.bpp = sizes[i].bpp;
		rc = dg_ops_call(fd, DRM_IOCTL_MODE_CREATE_DUMB, &create);
		errnum = rc < 0 ? errno : 0;
		djv_put_uint(entry, "width", sizes[i].width);
		djv_put_uint(entry, "height", sizes[i].height);
		djv_put_uint(entry, "bpp", sizes[i].bpp);
		djv_put_int(entry, "create_rc", rc);
		djv_put_int(entry, "create_errno", errnum);
		djv_put_str(entry, "create_errno_name", dg_errno_name(errnum));
		djv_put_uint(entry, "handle", create.handle);
		djv_put_uint(entry, "pitch", create.pitch);
		djv_put_uint(entry, "size", create.size);
		djv_put_null(entry, "readback");
		djv_put_int(entry, "map_rc", -2);
		djv_put_int(entry, "map_errno", 0);
		djv_put_str(entry, "map_errno_name", "0");
		djv_put_uint(entry, "offset", 0);
		djv_put_int(entry, "mmap_rc", -2);
		djv_put_int(entry, "mmap_errno", 0);
		djv_put_int(entry, "destroy_rc", -2);
		djv_put_int(entry, "destroy_errno", 0);
		if (rc == 0 && create.size > 0) {
			memset(&map, 0, sizeof(map));
			map.handle = create.handle;
			rc = dg_ops_call(fd, DRM_IOCTL_MODE_MAP_DUMB, &map);
			errnum = rc < 0 ? errno : 0;
			djv_put_int(entry, "map_rc", rc);
			djv_put_int(entry, "map_errno", errnum);
			djv_put_str(entry, "map_errno_name",
			    dg_errno_name(errnum));
			djv_put_uint(entry, "offset", map.offset);
			if (rc == 0) {
				want = create.size < DG_READBACK_BYTES ?
				    create.size : DG_READBACK_BYTES;
				mapped = dg_ops_now->mmap(NULL, create.size,
				    PROT_READ | PROT_WRITE, MAP_SHARED, fd,
				    map.offset);
				if (mapped == NULL || mapped == MAP_FAILED) {
					djv_put_int(entry, "mmap_rc", -1);
					djv_put_int(entry, "mmap_errno", errno);
					djv_put_str(entry, "mmap_errno_name",
					    dg_errno_name(errno));
				} else {
					djv_put_int(entry, "mmap_rc", 0);
					djv_put_int(entry, "mmap_errno", 0);
					for (k = 0; k < want; k++)
						if (mapped[k] != 0)
							zero = 0;
					readback = djv_obj();
					djv_put_uint(readback, "bytes", want);
					djv_put_uint(readback, "fnv1a32",
					    dg_fnv1a32(mapped, want));
					djv_put_bool(readback, "zero", zero);
					djv_put(entry, "readback", readback);
					dg_ops_now->munmap(mapped, create.size);
				}
			} else {
				djv_put_int(entry, "mmap_rc", -2);
				djv_put_int(entry, "mmap_errno", 0);
			}
			memset(&destroy, 0, sizeof(destroy));
			destroy.handle = create.handle;
			rc = dg_ops_call(fd, DRM_IOCTL_MODE_DESTROY_DUMB,
			    &destroy);
			djv_put_int(entry, "destroy_rc", rc);
			djv_put_int(entry, "destroy_errno",
			    rc < 0 ? errno : 0);
		}
		djv_push(array, entry);
	}
	return (array);
}
