/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_device.h - libnvkms: the context, the GPUs, and the display model:
 *   the devices, the disps, the connectors, the heads, the EDID and the modes.
 */
#ifndef _NVKMS_NVKMS_DEVICE_H_
#define _NVKMS_NVKMS_DEVICE_H_

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm_version.h>

#include <nvkms/nvkms_info.h>

typedef struct nvkms_ctx nvkms_ctx;
typedef struct nvkms_device nvkms_device;
typedef struct nvkms_disp nvkms_disp;
typedef struct nvkms_connector nvkms_connector;
typedef struct nvkms_head nvkms_head;

/* The flags of nvkms_open_opts. */
#define NVKMS_OPEN_READONLY	0x1	/* open the device node read-only */
#define NVKMS_OPEN_KNOWN_FLAGS	NVKMS_OPEN_READONLY

typedef struct nvkms_open_opts {
	const char	*backend;	/* NULL: NVKMS_BACKEND, else default provider */
	/* NULL: use the selected backend's default node. */
	const char	*device_path;
	/*
	 * Zero-initialize the structure: nvkms_open_opts o = { 0 };.
	 * NVKMS_OPEN_READONLY opens the device node read-only: a reader that
	 * asks for nothing else never writes to the display.
	 */
	unsigned	flags;
	/* Room for later options.  Must be zero: a nonzero value is refused
	 * with NVKMS_E_INVAL, so a caller built for a later meaning of these
	 * members cannot silently get this version's behaviour. */
	uint32_t	reserved[4];
} nvkms_open_opts;

__BEGIN_DECLS
/*
 * Open the display device, check the NVKMS version and list the GPUs.  On
 * failure *ctxp is NULL and err (if not NULL) holds a one-line message.  No
 * GPU is not a failure: it returns NVKMS_OK with nvkms_gpu_count() 0.
 *
 * The library never changes the display: it allocates no mode, it takes no
 * ownership and it sets no mode.  A caller that wants the display changed
 * asks the driver for it, through its own calls.
 */
int		nvkms_open(nvkms_ctx **ctxp, const nvkms_open_opts *opts,
		    char *err, size_t errlen);
void		nvkms_close(nvkms_ctx *ctx);

const char	*nvkms_backend_name(const nvkms_ctx *ctx);
/* The version the driver speaks (the handshake is made against it), the
 * version this library was built for, and the version of the library: each
 * as a string and as its integer parts. */
const nvrm_version *nvkms_driver_version(const nvkms_ctx *ctx);
const nvrm_version *nvkms_built_for_version(void);
const nvrm_version *nvkms_library_version(void);

/* The GPUs the backend found.  nvkms_gpu_get() refuses an index out of
 * range with NVKMS_E_NODEV. */
unsigned	nvkms_gpu_count(const nvkms_ctx *ctx);
int		nvkms_gpu_get(const nvkms_ctx *ctx, unsigned index,
		    nvkms_gpu *out);

/*
 * Allocate the display device of a GPU (the NVKMS device of the driver) and
 * read its disps, its connectors, its heads, the EDID and the modes of every
 * connector.  Nothing on the display changes: the allocation asks the driver
 * for a handle and reads; it takes no ownership.
 *
 * On failure *devp is NULL and err (if not NULL) holds a one-line
 * message.  nvkms_device_free() releases the device and everything read
 * from it, in the reverse order; it returns NVKMS_E_IO when the driver refused
 * to release its handle (the device object is gone all the same).
 */
int		nvkms_device_alloc(nvkms_ctx *ctx, unsigned gpu_index,
		    nvkms_device **devp, char *err, size_t errlen);
int		nvkms_device_free(nvkms_device *dev);

unsigned	nvkms_device_disp_count(const nvkms_device *dev);
int		nvkms_device_disp_get(const nvkms_device *dev, unsigned index,
		    nvkms_disp **dispp);

/* What a disp is: the handle the driver gave it and the string it names
 * the GPU of the disp by. */
uint32_t	nvkms_disp_handle(const nvkms_disp *disp);
const char	*nvkms_disp_gpu_string(const nvkms_disp *disp);
unsigned	nvkms_disp_connector_count(const nvkms_disp *disp);
int		nvkms_disp_connector_get(const nvkms_disp *disp,
		    unsigned index, nvkms_connector **connp);
/* "static" covers the physical connectors and their static displays.
 * Dynamic DisplayPort MST displays are outside this inventory. */
const char	*nvkms_disp_display_scope(const nvkms_disp *disp);
unsigned	nvkms_disp_head_count(const nvkms_disp *disp);
int		nvkms_disp_head_get(const nvkms_disp *disp, unsigned index,
		    nvkms_head **headp);

/* What a connector is: the handle the driver gave it, its type, the signal
 * format it carries, whether a display is attached to it, its EDID and its
 * modes. */
uint32_t	nvkms_connector_handle(const nvkms_connector *conn);
int		nvkms_connector_type(const nvkms_connector *conn);
int		nvkms_connector_signal_format(const nvkms_connector *conn);
int		nvkms_connector_connected(const nvkms_connector *conn);
/* Each set bit is one head index that can drive the static display. */
uint32_t	nvkms_connector_possible_heads(const nvkms_connector *conn);
const nvkms_edid *nvkms_connector_edid(const nvkms_connector *conn);
unsigned	nvkms_connector_mode_count(const nvkms_connector *conn);
int		nvkms_connector_mode_get(const nvkms_connector *conn,
		    unsigned index, nvkms_mode *out);
/* The mode the EDID marks preferred.  NVKMS_E_NOENT when the connector has
 * no mode, or none of its modes is marked preferred. */
int		nvkms_connector_preferred_mode(const nvkms_connector *conn,
		    nvkms_mode *out);

/* A head is a display pipeline indexed within its disp. The inventory
 * reports possible routes. Active display and connector associations are
 * unknown, so the accessors return these values. */
#define NVKMS_DPY_UNKNOWN		UINT32_C(0)
#define NVKMS_CONNECTOR_UNKNOWN		UINT_MAX
unsigned	nvkms_head_index(const nvkms_head *head);
uint32_t	nvkms_head_dpy_id(const nvkms_head *head);
unsigned	nvkms_head_connector_index(const nvkms_head *head);
__END_DECLS

#endif /* _NVKMS_NVKMS_DEVICE_H_ */
