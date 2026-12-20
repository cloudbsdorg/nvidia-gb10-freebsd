/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_query.c - the NVKMS requests: the version handshake, the device
 *   allocation, the disps, the connectors, the heads, the EDID and the modes.
 *
 * Every request here reads.  The library sends no modeset, no ownership
 * request and no surface request: it asks the driver what the display is and
 * nothing else.  The NVKMS interface is NVIDIA's own (MIT); the request
 * structures are its headers'.
 */

#include <sys/types.h>
#include <sys/ioccom.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvkms-api.h>
#include <nvkms-ioctl.h>

#include "nvkms_real_priv.h"

/* The number of display identifiers of a disp: the driver names a display
 * with a bit of a 32-bit mask. */
#define NVKMS_DPY_ID_BITS	32

/* The ioctl of the NVKMS interface: the command and the address of the
 * parameters of the request, in one structure the driver copies in. */
static int
nvkms_ioctl(int fd, uint32_t cmd, void *params, size_t size)
{
	struct NvKmsIoctlParams p;

	memset(&p, 0, sizeof(p));
	p.cmd = cmd;
	p.size = (uint32_t)size;
	p.address = (uint64_t)(uintptr_t)params;
	if (ioctl(fd, NVKMS_IOCTL_IOWR, &p) != 0)
		return (errno);
	return (0);
}

/* The name of an allocation status, for the message about a refusal. */
static const char *
alloc_status_text(enum NvKmsAllocDeviceStatus status)
{
	switch (status) {
	case NVKMS_ALLOC_DEVICE_STATUS_SUCCESS:
		return ("success");
	case NVKMS_ALLOC_DEVICE_STATUS_VERSION_MISMATCH:
		return ("the driver refused the version handshake");
	case NVKMS_ALLOC_DEVICE_STATUS_BAD_REQUEST:
		return ("the driver refused the request");
	case NVKMS_ALLOC_DEVICE_STATUS_FATAL_ERROR:
		return ("the driver reported a fatal error");
	case NVKMS_ALLOC_DEVICE_STATUS_NO_HARDWARE_AVAILABLE:
		return ("the driver found no hardware for the GPU");
	case NVKMS_ALLOC_DEVICE_STATUS_CORE_CHANNEL_ALLOC_FAILED:
		return ("the driver could not allocate a core channel");
	}
	return ("an unknown status");
}

static void *
query_array(unsigned count, size_t item_size, char *err, size_t errlen)
{
	void *items;

	if (count == 0)
		return (NULL);
	items = calloc(count, item_size);
	if (items == NULL)
		nvkms_set_err(err, errlen, "out of memory");
	return (items);
}

/* The version handshake and the device allocation: the handle of the NVKMS
 * device and the disps it has. */
static int
query_alloc_device(struct nvkms_real *r, uint32_t rm_gpu_id, nvkms_device *dev,
    char *err, size_t errlen)
{
	struct NvKmsAllocDeviceParams p;
	unsigned i, n;
	int rc;

	memset(&p, 0, sizeof(p));
	(void)snprintf(p.request.versionString,
	    sizeof(p.request.versionString), "%s", NVKMS_BUILT_FOR_VERSION);
	p.request.deviceId.rmDeviceId = rm_gpu_id;
	p.request.deviceId.migDevice = 0;	/* NO_MIG_DEVICE */
	p.request.sliMosaic = NV_FALSE;
	p.request.tryInferSliMosaicFromExistingDevice = NV_FALSE;
	p.request.no3d = NV_FALSE;
	/* Preserve the driver's existing console hotplug handling. */
	p.request.enableConsoleHotplugHandling = NV_FALSE;
	rc = nvkms_ioctl(r->fd, NVKMS_IOCTL_ALLOC_DEVICE, &p, sizeof(p));
	if (rc != 0) {
		nvkms_set_err_errno(err, errlen,
		    "the NVKMS device allocation failed", rc);
		return (NVKMS_E_IO);
	}
	if (p.reply.status != NVKMS_ALLOC_DEVICE_STATUS_SUCCESS) {
		nvkms_set_err(err, errlen, alloc_status_text(p.reply.status));
		return (p.reply.status ==
		    NVKMS_ALLOC_DEVICE_STATUS_VERSION_MISMATCH ?
		    NVKMS_E_VERSION : NVKMS_E_IO);
	}
	dev->handle = p.reply.deviceHandle;
	n = p.reply.numDisps;
	if (n > NVKMS_MAX_DISPS_PER_GPU)
		n = NVKMS_MAX_DISPS_PER_GPU;
	dev->disp = query_array(n, sizeof(*dev->disp), err, errlen);
	if (n > 0 && dev->disp == NULL)
		return (NVKMS_E_NOMEM);
	dev->ndisp = n;
	for (i = 0; i < n; i++)
		dev->disp[i].handle = p.reply.dispHandles[i];
	return (NVKMS_OK);
}

/* The disps of the device: their connectors and their displays. */
static int
query_disp(struct nvkms_real *r, nvkms_disp *disp, uint32_t *dpys, char *err,
    size_t errlen)
{
	struct NvKmsQueryDispParams p;
	unsigned i, n;
	int rc;

	memset(&p, 0, sizeof(p));
	p.request.deviceHandle = disp->dev->handle;
	p.request.dispHandle = disp->handle;
	rc = nvkms_ioctl(r->fd, NVKMS_IOCTL_QUERY_DISP, &p, sizeof(p));
	if (rc != 0) {
		nvkms_set_err_errno(err, errlen, "the NVKMS disp query failed",
		    rc);
		return (NVKMS_E_IO);
	}
	n = p.reply.numConnectors;
	if (n > NVKMS_MAX_CONNS_PER_DISP)
		n = NVKMS_MAX_CONNS_PER_DISP;
	disp->conn = query_array(n, sizeof(*disp->conn), err, errlen);
	if (n > 0 && disp->conn == NULL)
		return (NVKMS_E_NOMEM);
	disp->nconn = n;
	for (i = 0; i < n; i++) {
		disp->conn[i].disp = disp;
		disp->conn[i].handle = p.reply.connectorHandles[i];
	}
	(void)snprintf(disp->gpu_string, sizeof(disp->gpu_string), "%s",
	    p.reply.gpuString);
	*dpys = nvDpyIdListToNvU32(p.reply.validDpys);
	return (NVKMS_OK);
}

/* What a connector is: its type and the signal format it carries. */
static int
query_connector_static(struct nvkms_real *r, nvkms_connector *conn, char *err,
    size_t errlen)
{
	struct NvKmsQueryConnectorStaticDataParams p;
	int rc;

	memset(&p, 0, sizeof(p));
	p.request.deviceHandle = conn->disp->dev->handle;
	p.request.dispHandle = conn->disp->handle;
	p.request.connectorHandle = conn->handle;
	rc = nvkms_ioctl(r->fd, NVKMS_IOCTL_QUERY_CONNECTOR_STATIC_DATA, &p,
	    sizeof(p));
	if (rc != 0) {
		nvkms_set_err_errno(err, errlen,
		    "the NVKMS connector query failed", rc);
		return (NVKMS_E_IO);
	}
	conn->type = (int)p.reply.type;
	conn->signal_format = (int)p.reply.signalFormat;
	return (NVKMS_OK);
}

/* The modes of a display: the candidates the driver offers, and which of
 * them the EDID marks preferred. */
static int
query_modes(struct nvkms_real *r, nvkms_connector *conn, uint32_t dpy_id,
    char *err, size_t errlen)
{
	char info[NVKMS_MODE_VALIDATION_MAX_INFO_STRING_LENGTH];
	nvkms_mode *modes;
	unsigned n = 0, index;
	int rc;

	modes = calloc(NVKMS_MAX_MODES_PER_CONNECTOR, sizeof(*modes));
	if (modes == NULL) {
		nvkms_set_err(err, errlen, "out of memory");
		return (NVKMS_E_NOMEM);
	}
	for (index = 0; index < NVKMS_MAX_MODES_PER_CONNECTOR; index++) {
		struct NvKmsValidateModeIndexParams p;

		memset(&p, 0, sizeof(p));
		p.request.deviceHandle = conn->disp->dev->handle;
		p.request.dispHandle = conn->disp->handle;
		p.request.dpyId = nvNvU32ToDpyId(dpy_id);
		p.request.modeIndex = index;
		p.request.pInfoString = nvKmsPointerToNvU64(info);
		p.request.infoStringSize = sizeof(info);
		rc = nvkms_ioctl(r->fd, NVKMS_IOCTL_VALIDATE_MODE_INDEX, &p,
		    sizeof(p));
		if (rc != 0) {
			nvkms_set_err_errno(err, errlen,
			    "the NVKMS mode query failed", rc);
			free(modes);
			return (NVKMS_E_IO);
		}
		if (p.reply.end)
			break;
		if (!p.reply.valid)
			continue;
		modes[n].width = p.reply.mode.timings.hVisible;
		modes[n].height = p.reply.mode.timings.vVisible;
		modes[n].pixel_clock_hz = p.reply.mode.timings.pixelClockHz;
		modes[n].refresh_mhz = p.reply.mode.timings.RRx1k;
		modes[n].refresh_hz = p.reply.mode.timings.RRx1k / 1000;
		modes[n].h_total = p.reply.mode.timings.hTotal;
		modes[n].h_sync_start = p.reply.mode.timings.hSyncStart;
		modes[n].h_sync_end = p.reply.mode.timings.hSyncEnd;
		modes[n].v_total = p.reply.mode.timings.vTotal;
		modes[n].v_sync_start = p.reply.mode.timings.vSyncStart;
		modes[n].v_sync_end = p.reply.mode.timings.vSyncEnd;
		modes[n].interlaced = p.reply.mode.timings.interlaced;
		modes[n].preferred = p.reply.preferredMode;
		modes[n].source = (int)p.reply.source;
		(void)snprintf(modes[n].name, sizeof(modes[n].name), "%s",
		    p.reply.mode.name);
		n++;
	}
	conn->nmode = n;
	conn->mode = n > 0 ? modes : NULL;
	if (n == 0)
		free(modes);
	return (NVKMS_OK);
}

/* The display a connector drives: whether a display is attached to it, its
 * EDID and the modes it offers. */
static int
query_dpy_dynamic(struct nvkms_real *r, nvkms_connector *conn, uint32_t dpy_id,
    char *err, size_t errlen)
{
	struct NvKmsQueryDpyDynamicDataParams p;
	unsigned size;
	int rc;

	memset(&p, 0, sizeof(p));
	p.request.deviceHandle = conn->disp->dev->handle;
	p.request.dispHandle = conn->disp->handle;
	p.request.dpyId = nvNvU32ToDpyId(dpy_id);
	rc = nvkms_ioctl(r->fd, NVKMS_IOCTL_QUERY_DPY_DYNAMIC_DATA, &p,
	    sizeof(p));
	if (rc != 0) {
		nvkms_set_err_errno(err, errlen,
		    "the NVKMS display query failed", rc);
		return (NVKMS_E_IO);
	}
	conn->connected = p.reply.connected;
	size = p.reply.edid.bufferSize;
	if (size > NVKMS_EDID_MAX)
		size = NVKMS_EDID_MAX;
	conn->edid.size = size;
	conn->edid.valid = p.reply.edid.valid;
	conn->edid.present = size > 0;
	if (size > 0)
		memcpy(conn->edid.buffer, p.reply.edid.buffer, size);
	nvkms_edid_parse(&conn->edid);
	return (NVKMS_OK);
}

/* The static data of a display: the connector that drives it and the heads
 * it can drive.  The connector is looked up in the disp: the index is
 * returned with it, and NVKMS_NO_CONNECTOR when the disp has no such
 * connector. */
#define NVKMS_NO_CONNECTOR	((unsigned)-1)

static int
query_dpy_static(struct nvkms_real *r, nvkms_disp *disp, uint32_t dpy_id,
    unsigned *connector_index, uint32_t *head_mask, char *err, size_t errlen)
{
	struct NvKmsQueryDpyStaticDataParams p;
	unsigned i;
	int rc;

	memset(&p, 0, sizeof(p));
	p.request.deviceHandle = disp->dev->handle;
	p.request.dispHandle = disp->handle;
	p.request.dpyId = nvNvU32ToDpyId(dpy_id);
	rc = nvkms_ioctl(r->fd, NVKMS_IOCTL_QUERY_DPY_STATIC_DATA, &p,
	    sizeof(p));
	if (rc != 0) {
		nvkms_set_err_errno(err, errlen,
		    "the NVKMS display query failed", rc);
		return (NVKMS_E_IO);
	}
	*head_mask = p.reply.headMask;
	*connector_index = NVKMS_NO_CONNECTOR;
	for (i = 0; i < disp->nconn; i++) {
		if (disp->conn[i].handle == p.reply.connectorHandle) {
			*connector_index = i;
			break;
		}
	}
	return (NVKMS_OK);
}

/* One display of a disp: the connector that drives it, its EDID, its modes
 * and the heads it drives. */
static int
query_dpy(struct nvkms_real *r, nvkms_disp *disp, uint32_t dpy_id, char *err,
    size_t errlen)
{
	uint32_t head_mask = 0;
	unsigned connector_index;
	int rc;

	rc = query_dpy_static(r, disp, dpy_id, &connector_index, &head_mask,
	    err, errlen);
	if (rc != NVKMS_OK)
		return (rc);
	if (connector_index != NVKMS_NO_CONNECTOR) {
		nvkms_connector *conn = &disp->conn[connector_index];

		conn->dpy_id = dpy_id;
		rc = query_dpy_dynamic(r, conn, dpy_id, err, errlen);
		if (rc != NVKMS_OK)
			return (rc);
		rc = query_modes(r, conn, dpy_id, err, errlen);
		if (rc != NVKMS_OK)
			return (rc);
	}
	/* A display with no connector of the disp has no EDID and no modes,
	 * but its heads are still heads of the disp. */
	nvkms_add_heads(disp, dpy_id, head_mask,
	    connector_index == NVKMS_NO_CONNECTOR ? 0 : connector_index);
	return (NVKMS_OK);
}

int
nvkms_query_device(struct nvkms_real *r, uint32_t rm_gpu_id, nvkms_device *dev,
    char *err, size_t errlen)
{
	unsigned d, c, h;
	int rc;

	rc = query_alloc_device(r, rm_gpu_id, dev, err, errlen);
	if (rc != NVKMS_OK)
		return (rc);
	for (d = 0; d < dev->ndisp; d++) {
		nvkms_disp *disp = &dev->disp[d];
		uint32_t dpys = 0;

		disp->dev = dev;
		rc = query_disp(r, disp, &dpys, err, errlen);
		if (rc != NVKMS_OK)
			return (rc);
		for (c = 0; c < disp->nconn; c++) {
			rc = query_connector_static(r, &disp->conn[c], err,
			    errlen);
			if (rc != NVKMS_OK)
				return (rc);
		}
		disp->head = calloc(NVKMS_MAX_HEADS,
		    sizeof(*disp->head));
		if (disp->head == NULL) {
			nvkms_set_err(err, errlen, "out of memory");
			return (NVKMS_E_NOMEM);
		}
		for (h = 0; h < NVKMS_DPY_ID_BITS; h++) {
			uint32_t dpy_id = 1U << h;

			if ((dpys & dpy_id) == 0)
				continue;
			rc = query_dpy(r, disp, dpy_id, err, errlen);
			if (rc != NVKMS_OK)
				return (rc);
		}
	}
	return (NVKMS_OK);
}

void
nvkms_query_free(struct nvkms_real *r, nvkms_device *dev)
{
	struct NvKmsFreeDeviceParams p;
	unsigned d, c;

	for (d = dev->ndisp; d > 0; d--) {
		nvkms_disp *disp = &dev->disp[d - 1];

		for (c = disp->nconn; c > 0; c--)
			free(disp->conn[c - 1].mode);
		free(disp->head);
		free(disp->conn);
	}
	free(dev->disp);
	dev->disp = NULL;
	dev->ndisp = 0;
	if (dev->handle != 0) {
		memset(&p, 0, sizeof(p));
		p.request.deviceHandle = dev->handle;
		(void)nvkms_ioctl(r->fd, NVKMS_IOCTL_FREE_DEVICE, &p, sizeof(p));
		dev->handle = 0;
	}
}
