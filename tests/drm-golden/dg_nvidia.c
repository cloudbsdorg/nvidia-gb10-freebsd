/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_nvidia.c - probe each of the 24 DRM_NVIDIA_* ioctls of driver 580.178.04
 * for drm-golden(8) (Track #2381): the good answer where the call needs no
 * NVIDIA userspace, and the EINVAL/EOPNOTSUPP answers to a bad pad, a bad
 * handle and a module whose modeset knob is off.
 */

#include "dg.h"
#include "nvidia-drm-ioctl.h"

#include <errno.h>
#include <stddef.h>
#include <string.h>

#define BAD_HANDLE	0xffffffffu
#define BAD_PAD		0xdeadbeefu
#define BAD_PAD16	0xbeefu
#define NO_FD		0xffffffffu	/* an int fd of -1 */
#define ARGS_MAX	256
#define NOT_MADE	(-2)	/* the rc of a probe that was not made */
#define NV_NR_GRANT	0x12
#define NV_NR_REVOKE	0x13

#define PARAMS(type)	struct drm_nvidia_ ## type ## _params

/* The argument block: the largest params struct is under ARGS_MAX bytes. */
union nv_args {
	uint64_t	align;
	unsigned char	raw[ARGS_MAX];
};

typedef char nv_args_fit_crc32[sizeof(PARAMS(get_crtc_crc32_v2)) <=
    ARGS_MAX ? 1 : -1];
typedef char nv_args_fit_dev_info[sizeof(PARAMS(get_dev_info)) <=
    ARGS_MAX ? 1 : -1];

struct nv_row {
	uint32_t	nr;
	const char	*name;
	const char	*flags;
	int		needs_modeset;
	unsigned long	request;
	int		has_good_call;
	void		(*report)(struct djv *p, const union nv_args *args);
};

/* Where the value written into an argument field comes from. */
enum nv_source {
	SRC_CONST,
	SRC_CRTC_ID,
	SRC_CONNECTOR_ID,
	SRC_DPY_ID
};

/* Which probe a field setting belongs to. */
enum nv_mode {
	MODE_GOOD,
	MODE_PAD,
	MODE_HANDLE
};

/* One field of the argument struct of ioctl NR, set before the call. */
struct nv_field {
	enum nv_mode	mode;
	uint32_t	nr;
	size_t		offset;
	size_t		size;
	enum nv_source	source;
	uint32_t	value;
};

#define MEMBER_SIZE(type, member)	sizeof(((PARAMS(type) *)0)->member)
#define FIELD(mode, nr, type, member, source, value)			\
	{ mode, nr, offsetof(PARAMS(type), member),				\
	    MEMBER_SIZE(type, member), source, value }
#define BAD_PAD_FIELD(nr, type, member)					\
	FIELD(MODE_PAD, nr, type, member, SRC_CONST, BAD_PAD)
#define BAD_PAD16_FIELD(nr, type, member)				\
	FIELD(MODE_PAD, nr, type, member, SRC_CONST, BAD_PAD16)
#define BAD_HANDLE_FIELD(nr, type, member)				\
	FIELD(MODE_HANDLE, nr, type, member, SRC_CONST, BAD_HANDLE)
#define NO_FD_FIELD(nr, type, member)					\
	FIELD(MODE_HANDLE, nr, type, member, SRC_CONST, NO_FD)

/*
 * The fields each call sets before it is made; every other field is zero.
 * A good call sets the first group, a bad_pad call the second, a bad_handle
 * call the third.
 */
static const struct nv_field fields[] = {
	FIELD(MODE_GOOD, 0x00, get_crtc_crc32, crtc_id, SRC_CRTC_ID, 0),
	FIELD(MODE_GOOD, 0x0c, get_crtc_crc32_v2, crtc_id, SRC_CRTC_ID, 0),
	FIELD(MODE_GOOD, 0x08, get_client_capability, capability, SRC_CONST,
	    DRM_CLIENT_CAP_UNIVERSAL_PLANES),
	FIELD(MODE_GOOD, 0x10, get_dpy_id_for_connector_id, connectorId,
	    SRC_CONNECTOR_ID, 0),
	FIELD(MODE_GOOD, 0x11, get_connector_id_for_dpy_id, dpyId, SRC_DPY_ID, 0),
	BAD_PAD_FIELD(0x06, gem_prime_fence_attach, __pad),
	BAD_PAD_FIELD(0x09, gem_export_nvkms_memory, __pad),
	BAD_PAD_FIELD(0x0a, gem_map_offset, __pad),
	BAD_PAD16_FIELD(0x0b, gem_alloc_nvkms_memory, __pad0),
	BAD_PAD_FIELD(0x0b, gem_alloc_nvkms_memory, __pad1),
	BAD_PAD_FIELD(0x0d, gem_export_dmabuf_memory, __pad),
	BAD_PAD_FIELD(0x14, semsurf_fence_ctx_create, __pad),
	BAD_PAD_FIELD(0x15, semsurf_fence_create, __pad),
	BAD_HANDLE_FIELD(0x06, gem_prime_fence_attach, handle),
	BAD_HANDLE_FIELD(0x06, gem_prime_fence_attach, fence_context_handle),
	BAD_HANDLE_FIELD(0x09, gem_export_nvkms_memory, handle),
	BAD_HANDLE_FIELD(0x0a, gem_map_offset, handle),
	BAD_HANDLE_FIELD(0x0d, gem_export_dmabuf_memory, handle),
	BAD_HANDLE_FIELD(0x0e, gem_identify_object, handle),
	BAD_HANDLE_FIELD(0x16, semsurf_fence_wait, fence_context_handle),
	NO_FD_FIELD(0x16, semsurf_fence_wait, fd),
	NO_FD_FIELD(0x12, grant_permissions, fd),
	FIELD(MODE_HANDLE, 0x12, grant_permissions, dpyId, SRC_DPY_ID, 0),
	FIELD(MODE_HANDLE, 0x12, grant_permissions, type, SRC_CONST,
	    NV_DRM_PERMISSIONS_TYPE_MODESET),
	BAD_HANDLE_FIELD(0x13, revoke_permissions, dpyId),
	FIELD(MODE_HANDLE, 0x13, revoke_permissions, type, SRC_CONST,
	    NV_DRM_PERMISSIONS_TYPE_MODESET),
	BAD_HANDLE_FIELD(0x17, semsurf_fence_attach, handle),
	BAD_HANDLE_FIELD(0x17, semsurf_fence_attach, fence_context_handle),
};

/* The answer fields of each good call, recorded under the driver's names. */

#define ARGS_AS(type, args)	((const PARAMS(type) *)(const void *)(args))

/* A report of one unsigned member of TYPE, or of two. */
#define REPORT_UINT1(fn, type, m1, n1)					\
static void								\
fn(struct djv *p, const union nv_args *args)				\
{									\
	djv_put_uint(p, n1, ARGS_AS(type, args)->m1);			\
}

#define REPORT_UINT2(fn, type, m1, n1, m2, n2)				\
static void								\
fn(struct djv *p, const union nv_args *args)				\
{									\
	djv_put_uint(p, n1, ARGS_AS(type, args)->m1);			\
	djv_put_uint(p, n2, ARGS_AS(type, args)->m2);			\
}

REPORT_UINT2(report_crc32, get_crtc_crc32, crtc_id, "crtc_id", crc32, "crc32")
REPORT_UINT1(report_import_nvkms, gem_import_nvkms_memory, handle, "handle")
REPORT_UINT1(report_import_user, gem_import_userspace_memory, handle, "handle")
REPORT_UINT1(report_prime_ctx, prime_fence_context_create, handle, "handle")
REPORT_UINT2(report_client_cap, get_client_capability, capability,
    "capability", value, "value")
REPORT_UINT2(report_map_offset, gem_map_offset, handle, "handle", offset,
    "offset")
REPORT_UINT2(report_identify, gem_identify_object, handle, "handle",
    object_type, "object_type")
REPORT_UINT2(report_dpy_for_connector, get_dpy_id_for_connector_id,
    connectorId, "connector_id", dpyId, "dpy_id")
REPORT_UINT2(report_connector_for_dpy, get_connector_id_for_dpy_id, dpyId,
    "dpy_id", connectorId, "connector_id")
REPORT_UINT1(report_semsurf_ctx, semsurf_fence_ctx_create, handle, "handle")

static void
report_dev_ids(struct djv *p, const PARAMS(get_dev_info) *a)
{
	djv_put_uint(p, "gpu_id", a->gpu_id);
	djv_put_uint(p, "mig_device", a->mig_device);
	djv_put_uint(p, "primary_index", a->primary_index);
	djv_put_uint(p, "supports_alloc", a->supports_alloc);
}

/* Valid only when supports_alloc is set. */
static void
report_dev_page_kind(struct djv *p, const PARAMS(get_dev_info) *a)
{
	djv_put_uint(p, "generic_page_kind", a->generic_page_kind);
	djv_put_uint(p, "page_kind_generation", a->page_kind_generation);
	djv_put_uint(p, "sector_layout", a->sector_layout);
}

static void
report_dev_info(struct djv *p, const union nv_args *args)
{
	const PARAMS(get_dev_info) *a = ARGS_AS(get_dev_info, args);

	report_dev_ids(p, a);
	report_dev_page_kind(p, a);
	djv_put_uint(p, "supports_sync_fd", a->supports_sync_fd);
	djv_put_uint(p, "supports_semsurf", a->supports_semsurf);
}

static void
report_crc32_v2(struct djv *p, const union nv_args *args)
{
	const PARAMS(get_crtc_crc32_v2) *a = ARGS_AS(get_crtc_crc32_v2, args);

	djv_put_uint(p, "crtc_id", a->crtc_id);
	djv_put_uint(p, "compositor_crc32", a->crc32.compositorCrc32.value);
	djv_put_bool(p, "compositor_supported",
	    a->crc32.compositorCrc32.supported != 0);
	djv_put_uint(p, "raster_crc32", a->crc32.rasterGeneratorCrc32.value);
	djv_put_bool(p, "raster_supported",
	    a->crc32.rasterGeneratorCrc32.supported != 0);
	djv_put_uint(p, "output_crc32", a->crc32.outputCrc32.value);
	djv_put_bool(p, "output_supported",
	    a->crc32.outputCrc32.supported != 0);
}





static void
report_semsurf_create(struct djv *p, const union nv_args *args)
{
	djv_put_int(p, "fd", ARGS_AS(semsurf_fence_create, args)->fd);
}

static void
report_unique_id(struct djv *p, const union nv_args *args)
{
	/* The id is per open; a fixture records that it is nonzero. */
	djv_put_bool(p, "nonzero", ARGS_AS(get_drm_file_unique_id, args)->id != 0);
}

/* The driver's table, in number order; 0x07 is unused by the driver. */
static const struct nv_row rows[] = {
	{ 0x00, "get_crtc_crc32", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GET_CRTC_CRC32, 1, report_crc32 },
	{ 0x01, "gem_import_nvkms_memory", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GEM_IMPORT_NVKMS_MEMORY, 1, report_import_nvkms },
	{ 0x02, "gem_import_userspace_memory", "render_allow", 0,
	    DRM_IOCTL_NVIDIA_GEM_IMPORT_USERSPACE_MEMORY, 1, report_import_user },
	{ 0x03, "get_dev_info", "render_allow", 0,
	    DRM_IOCTL_NVIDIA_GET_DEV_INFO, 1, report_dev_info },
	{ 0x04, "fence_supported", "render_allow", 0,
	    DRM_IOCTL_NVIDIA_FENCE_SUPPORTED, 1, NULL },
	{ 0x05, "prime_fence_context_create", "render_allow", 0,
	    DRM_IOCTL_NVIDIA_PRIME_FENCE_CONTEXT_CREATE, 1, report_prime_ctx },
	{ 0x06, "gem_prime_fence_attach", "render_allow", 0,
	    DRM_IOCTL_NVIDIA_GEM_PRIME_FENCE_ATTACH, 0, NULL },
	{ 0x08, "get_client_capability", "none", 0,
	    DRM_IOCTL_NVIDIA_GET_CLIENT_CAPABILITY, 1, report_client_cap },
	{ 0x09, "gem_export_nvkms_memory", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GEM_EXPORT_NVKMS_MEMORY, 0, NULL },
	{ 0x0a, "gem_map_offset", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GEM_MAP_OFFSET, 1, report_map_offset },
	{ 0x0b, "gem_alloc_nvkms_memory", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GEM_ALLOC_NVKMS_MEMORY, 0, NULL },
	{ 0x0c, "get_crtc_crc32_v2", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GET_CRTC_CRC32_V2, 1, report_crc32_v2 },
	{ 0x0d, "gem_export_dmabuf_memory", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GEM_EXPORT_DMABUF_MEMORY, 0, NULL },
	{ 0x0e, "gem_identify_object", "render_allow", 0,
	    DRM_IOCTL_NVIDIA_GEM_IDENTIFY_OBJECT, 1, report_identify },
	{ 0x0f, "dmabuf_supported", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_DMABUF_SUPPORTED, 1, NULL },
	{ 0x10, "get_dpy_id_for_connector_id", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GET_DPY_ID_FOR_CONNECTOR_ID, 1, report_dpy_for_connector },
	{ 0x11, "get_connector_id_for_dpy_id", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_GET_CONNECTOR_ID_FOR_DPY_ID, 1, report_connector_for_dpy },
	{ 0x12, "grant_permissions", "master", 1,
	    DRM_IOCTL_NVIDIA_GRANT_PERMISSIONS, 1, NULL },
	{ 0x13, "revoke_permissions", "master", 1,
	    DRM_IOCTL_NVIDIA_REVOKE_PERMISSIONS, 1, NULL },
	{ 0x14, "semsurf_fence_ctx_create", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CTX_CREATE, 1, report_semsurf_ctx },
	{ 0x15, "semsurf_fence_create", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CREATE, 1, report_semsurf_create },
	{ 0x16, "semsurf_fence_wait", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_SEMSURF_FENCE_WAIT, 1, NULL },
	{ 0x17, "semsurf_fence_attach", "render_allow", 1,
	    DRM_IOCTL_NVIDIA_SEMSURF_FENCE_ATTACH, 1, NULL },
	{ 0x18, "get_drm_file_unique_id", "render_allow", 0,
	    DRM_IOCTL_NVIDIA_GET_DRM_FILE_UNIQUE_ID, 1, report_unique_id },
};

static struct djv *
probe(const char *name, int rc, int errnum)
{
	struct djv *obj = djv_obj();

	djv_put_str(obj, "probe", name);
	djv_put_int(obj, "rc", rc);
	djv_put_int(obj, "errno", errnum);
	djv_put_str(obj, "errno_name", dg_errno_name(errnum));
	return (obj);
}

static uint32_t
source_value(enum nv_source source, uint32_t value,
    const struct dg_graph_ids *ids)
{
	switch (source) {
	case SRC_CRTC_ID:
		return (ids->have_crtc ? ids->crtc_id : 0);
	case SRC_CONNECTOR_ID:
		return (ids->have_connector ? ids->connector_id : 0);
	case SRC_DPY_ID:
		return (ids->have_connector ? ids->dpy_id : 0);
	default:
		return (value);
	}
}

/* Store the low SIZE bytes of VALUE at OFFSET of the argument block. */
static void
store_field(union nv_args *args, size_t offset, size_t size, uint64_t value)
{
	memcpy(args->raw + offset, &value, size);
}

/* Fill the argument block from the rows of FIELDS that belong to NR. */
static int
fill_args(union nv_args *args, uint32_t nr, enum nv_mode mode,
    const struct dg_graph_ids *ids)
{
	size_t i;
	int found = 0;

	memset(args, 0, sizeof(*args));
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		if (fields[i].nr != nr || fields[i].mode != mode)
			continue;
		store_field(args, fields[i].offset, fields[i].size,
		    source_value(fields[i].source, fields[i].value, ids));
		found = 1;
	}
	return (found);
}

/* One call of ROW with ARGS, recorded as a probe of KIND. */
static struct djv *
call_probe(int fd, const struct nv_row *row, union nv_args *args,
    const char *kind)
{
	void *arg = IOCPARM_LEN(row->request) == 0 ? NULL : args;
	int rc = dg_ops_call(fd, row->request, arg);

	return (probe(kind, rc, rc < 0 ? errno : 0));
}

/* A probe that was not made, and why: rc -2, as the dumb entries say it. */
static struct djv *
skipped(const char *reason)
{
	struct djv *obj = probe("skipped", NOT_MADE, 0);

	djv_put_str(obj, "reason", reason);
	return (obj);
}

/*
 * Why a row's call is never made.  A call that changes the modeset permission
 * of a real client must not be made on a host that is in use; the other rows
 * of the table are safe to make whatever the knob says.
 */
static const char *
unsafe_reason(const struct nv_row *row)
{
	if (row->nr == NV_NR_GRANT || row->nr == NV_NR_REVOKE)
		return ("never made: it would change the modeset permission "
		    "of a real client");
	return (NULL);
}

/* Why a row has no good call: it needs an object NVIDIA userspace makes. */
static const char *
no_argument_reason(const struct nv_row *row)
{
	if (!row->has_good_call)
		return ("needs a GEM handle or fence context that only NVIDIA "
		    "userspace can create");
	return (NULL);
}

static void
probe_good(int fd, const struct nv_row *row, struct djv *probes,
    const struct dg_graph_ids *ids)
{
	union nv_args args;
	struct djv *p;

	fill_args(&args, row->nr, MODE_GOOD, ids);
	p = call_probe(fd, row, &args, "good");
	if (row->report != NULL)
		row->report(p, &args);
	djv_push(probes, p);
}

/* A call with the bad fields of MODE set; none for ROW, no probe. */
static void
probe_bad(int fd, const struct nv_row *row, struct djv *probes,
    const char *kind, enum nv_mode mode, const struct dg_graph_ids *ids)
{
	union nv_args args;

	if (!fill_args(&args, row->nr, mode, ids))
		return;
	djv_push(probes, call_probe(fd, row, &args, kind));
}

/*
 * With the modeset knob off a modeset call is refused before its arguments are
 * read, so one call with the good arguments records that answer and the pad
 * and handle probes, which the refusal would hide, are not made.
 */
static void
probe_no_modeset(int fd, const struct nv_row *row, struct djv *probes,
    const struct dg_graph_ids *ids)
{
	union nv_args args;

	fill_args(&args, row->nr, MODE_GOOD, ids);
	djv_push(probes, call_probe(fd, row, &args, "modeset"));
}

/* The display id of the first connector, learned once for every probe. */
static void
resolve_dpy_id(int fd, struct dg_graph_ids *ids)
{
	struct drm_nvidia_get_dpy_id_for_connector_id_params p;

	if (!ids->have_connector)
		return;
	memset(&p, 0, sizeof(p));
	p.connectorId = ids->connector_id;
	if (dg_ops_call(fd, DRM_IOCTL_NVIDIA_GET_DPY_ID_FOR_CONNECTOR_ID, &p) == 0)
		ids->dpy_id = p.dpyId;
}

static void
probe_row(int fd, const struct nv_row *row, struct djv *probes,
    const struct dg_graph_ids *ids, int modeset)
{
	int no_modeset = modeset != 1 && row->needs_modeset;
	const char *why = unsafe_reason(row);

	if (why == NULL && !no_modeset)
		why = no_argument_reason(row);
	if (why != NULL)
		djv_push(probes, skipped(why));
	else if (no_modeset)
		probe_no_modeset(fd, row, probes, ids);
	else
		probe_good(fd, row, probes, ids);
	if (no_modeset)
		return;
	probe_bad(fd, row, probes, "bad_pad", MODE_PAD, ids);
	probe_bad(fd, row, probes, "bad_handle", MODE_HANDLE, ids);
}

struct djv *
dg_record_nvidia(int fd, const struct dg_graph_ids *found, int modeset)
{
	struct dg_graph_ids ids = *found;
	struct djv *array = djv_arr();
	size_t i;

	if (modeset == 1)
		resolve_dpy_id(fd, &ids);

	for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
		struct djv *entry = djv_obj();
		struct djv *probes = djv_put_arr(entry, "probes");

		djv_put_uint(entry, "nr", rows[i].nr);
		djv_put_str(entry, "name", rows[i].name);
		djv_put_str(entry, "flags", rows[i].flags);
		djv_put_bool(entry, "needs_modeset", rows[i].needs_modeset);
		djv_put_int(entry, "modeset", modeset);
		probe_row(fd, &rows[i], probes, &ids, modeset);
		djv_push(array, entry);
	}
	return (array);
}
