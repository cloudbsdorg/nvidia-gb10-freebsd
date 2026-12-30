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
#include "nvkms_text.h"

/* See NvKmsDeviceId: zero selects the physical GPU without a MIG device. */
#define NVKMS_NO_MIG_DEVICE	0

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

static int
query_children(unsigned count, unsigned limit, const char *overflow,
    size_t item_size, void **items, char *err, size_t errlen)
{
	if (count > limit) {
		nvkms_set_err(err, errlen, overflow);
		return (NVKMS_E_IO);
	}
	*items = query_array(count, item_size, err, errlen);
	if (count > 0 && *items == NULL)
		return (NVKMS_E_NOMEM);
	return (NVKMS_OK);
}

/* The version handshake and the device allocation: the handle of the NVKMS
 * device and the disps it has. */
static int
query_alloc_device(struct nvkms_real *r, uint32_t rm_device_instance,
    nvkms_device *dev, char *err, size_t errlen)
{
	struct NvKmsAllocDeviceParams p;
	void *items;
	unsigned i, n;
	int rc;

	memset(&p, 0, sizeof(p));
	(void)snprintf(p.request.versionString,
	    sizeof(p.request.versionString), "%s", NVKMS_BUILT_FOR_VERSION);
	p.request.deviceId.rmDeviceId = rm_device_instance;
	p.request.deviceId.migDevice = NVKMS_NO_MIG_DEVICE;
	p.request.sliMosaic = NV_FALSE;
	p.request.tryInferSliMosaicFromExistingDevice = NV_FALSE;
	p.request.no3d = NV_FALSE;
	/* Preserve the driver's existing console hotplug handling. */
	p.request.enableConsoleHotplugHandling = NV_FALSE;
	rc = nvkms_ioctl(r->fd, NVKMS_IOCTL_ALLOC_DEVICE, &p, sizeof(p));
	/* FreeBSD can copy out a refusal and still return an ioctl error.
	 * A reply left at its zero-initialized success value supplies no
	 * refusal status, so propagate the system error in that case. */
	if (p.reply.status != NVKMS_ALLOC_DEVICE_STATUS_SUCCESS) {
		nvkms_set_err(err, errlen, alloc_status_text(p.reply.status));
		return (p.reply.status ==
		    NVKMS_ALLOC_DEVICE_STATUS_VERSION_MISMATCH ?
		    NVKMS_E_VERSION : NVKMS_E_IO);
	}
	if (rc != 0) {
		nvkms_set_err_errno(err, errlen,
		    "the NVKMS device allocation failed", rc);
		return (NVKMS_E_IO);
	}
	dev->handle = p.reply.deviceHandle;
	/* The allocation reply specifies the number of heads on each disp. */
	if (p.reply.numHeads > NVKMS_MAX_HEADS) {
		if (err != NULL && errlen > 0)
			(void)snprintf(err, errlen,
			    "NVKMS reported %u heads, limit %u (upgrade libnvkms)",
			    p.reply.numHeads, (unsigned)NVKMS_MAX_HEADS);
		return (NVKMS_E_IO);
	}
	n = p.reply.numDisps;
	rc = query_children(n, NVKMS_MAX_DISPS_PER_GPU,
	    "too many displays (upgrade libnvkms)", sizeof(*dev->disp),
	    &items, err, errlen);
	if (rc != NVKMS_OK)
		return (rc);
	dev->disp = items;
	dev->ndisp = n;
	for (i = 0; i < n; i++) {
		dev->disp[i].handle = p.reply.dispHandles[i];
		dev->disp[i].nhead = p.reply.numHeads;
	}
	return (NVKMS_OK);
}

/* The disps of the device: their connectors and their displays. */
static int
query_disp(struct nvkms_real *r, nvkms_disp *disp, uint32_t *dpys, char *err,
    size_t errlen)
{
	struct NvKmsQueryDispParams p;
	void *items;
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
	rc = query_children(n, NVKMS_MAX_CONNS_PER_DISP,
	    "too many connectors (upgrade libnvkms)", sizeof(*disp->conn),
	    &items, err, errlen);
	if (rc != NVKMS_OK)
		return (rc);
	disp->conn = items;
	disp->nconn = n;
	for (i = 0; i < n; i++) {
		disp->conn[i].disp = disp;
		disp->conn[i].handle = p.reply.connectorHandles[i];
	}
	nvkms_copy_printable(disp->gpu_string, sizeof(disp->gpu_string),
	    p.reply.gpuString, sizeof(p.reply.gpuString));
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
	conn->dpy_id = nvDpyIdToNvU32(p.reply.dpyId);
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
	for (index = 0; index <= NVKMS_MAX_MODES_PER_CONNECTOR; index++) {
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
		if (index == NVKMS_MAX_MODES_PER_CONNECTOR) {
			free(modes);
			nvkms_set_err(err, errlen, "too many modes (upgrade libnvkms)");
			return (NVKMS_E_IO);
		}
		if (!p.reply.valid)
			continue;
		modes[n].width = p.reply.mode.timings.hVisible;
		modes[n].height = p.reply.mode.timings.vVisible;
		modes[n].pixel_clock_hz = p.reply.mode.timings.pixelClockHz;
		modes[n].refresh_mhz = p.reply.mode.timings.RRx1k;
		modes[n].refresh_hz = p.reply.mode.timings.RRx1k / NVKMS_MILLIHZ_PER_HZ;
		modes[n].h_total = p.reply.mode.timings.hTotal;
		modes[n].h_sync_start = p.reply.mode.timings.hSyncStart;
		modes[n].h_sync_end = p.reply.mode.timings.hSyncEnd;
		modes[n].v_total = p.reply.mode.timings.vTotal;
		modes[n].v_sync_start = p.reply.mode.timings.vSyncStart;
		modes[n].v_sync_end = p.reply.mode.timings.vSyncEnd;
		modes[n].interlaced = p.reply.mode.timings.interlaced;
		modes[n].preferred = p.reply.preferredMode;
		modes[n].source = (int)p.reply.source;
		nvkms_copy_printable(modes[n].name, sizeof(modes[n].name),
		    p.reply.mode.name, sizeof(p.reply.mode.name));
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
	if (size > NVKMS_EDID_MAX) {
		nvkms_set_err(err, errlen, "too many EDID bytes (upgrade libnvkms)");
		return (NVKMS_E_IO);
	}
	conn->edid.size = size;
	conn->edid.valid = p.reply.edid.valid;
	conn->edid.present = size > 0;
	if (size > 0)
		memcpy(conn->edid.buffer, p.reply.edid.buffer, size);
	nvkms_edid_parse(&conn->edid);
	return (NVKMS_OK);
}

/* Query the connector's static display. A static mask represents possible
 * routes; the driver does not report the live association here. */
static int
query_dpy(struct nvkms_real *r, nvkms_connector *conn, char *err, size_t errlen)
{
	struct NvKmsQueryDpyStaticDataParams p = {0};
	int rc;

	p.request.deviceHandle = conn->disp->dev->handle;
	p.request.dispHandle = conn->disp->handle;
	p.request.dpyId = nvNvU32ToDpyId(conn->dpy_id);
	rc = nvkms_ioctl(r->fd, NVKMS_IOCTL_QUERY_DPY_STATIC_DATA, &p, sizeof(p));
	if (rc != 0) {
		nvkms_set_err_errno(err, errlen, "the NVKMS display query failed",
		    rc);
		return (NVKMS_E_IO);
	}
	if (p.reply.connectorHandle != conn->handle) {
		nvkms_set_err(err, errlen, "the NVKMS display and connector disagree");
		return (NVKMS_E_IO);
	}
	if (!nvkms_possible_heads_valid(conn->disp, p.reply.headMask)) {
		if (err != NULL && errlen > 0)
			(void)snprintf(err, errlen,
			    "connector handle %#x advertises mask %#x for %u heads "
			    "(retry the inventory)",
			    (unsigned)conn->handle, (unsigned)p.reply.headMask,
			    conn->disp->nhead);
		return (NVKMS_E_IO);
	}
	conn->possible_heads = p.reply.headMask;
	rc = query_dpy_dynamic(r, conn, conn->dpy_id, err, errlen);
	if (rc != NVKMS_OK)
		return (rc);
	if (conn->connected)
		return (query_modes(r, conn, conn->dpy_id, err, errlen));
	return (NVKMS_OK);
}

int
nvkms_query_device(struct nvkms_real *r, uint32_t rm_device_instance,
    nvkms_device *dev, char *err, size_t errlen)
{
	unsigned d, c, nhead;
	int rc;

	rc = query_alloc_device(r, rm_device_instance, dev, err, errlen);
	if (rc != NVKMS_OK)
		return (rc);
	for (d = 0; d < dev->ndisp; d++) {
		nvkms_disp *disp = &dev->disp[d];
		uint32_t dpys = 0;

		disp->dev = dev;
		rc = query_disp(r, disp, &dpys, err, errlen);
		if (rc != NVKMS_OK)
			return (rc);
		nhead = disp->nhead;
		disp->head = query_array(nhead, sizeof(*disp->head), err, errlen);
		if (nhead > 0 && disp->head == NULL)
			return (NVKMS_E_NOMEM);
		nvkms_init_heads(disp, nhead);
		for (c = 0; c < disp->nconn; c++) {
			nvkms_connector *conn = &disp->conn[c];

			rc = query_connector_static(r, conn, err, errlen);
			if (rc != NVKMS_OK)
				return (rc);
			if ((dpys & conn->dpy_id) == 0) {
				conn->dpy_id = NVKMS_DPY_UNKNOWN;
				continue;
			}
			rc = query_dpy(r, conn, err, errlen);
			if (rc != NVKMS_OK)
				return (rc);
		}
	}
	return (NVKMS_OK);
}

/* Release what was read and the driver's handle.  NVKMS_E_IO when the driver refused the handle: the
 * memory is released all the same. */
int
nvkms_query_free(struct nvkms_real *r, nvkms_device *dev)
{
	struct NvKmsFreeDeviceParams p;
	unsigned d, c;
	int rc = NVKMS_OK;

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
		if (nvkms_ioctl(r->fd, NVKMS_IOCTL_FREE_DEVICE, &p, sizeof(p)) != 0)
			rc = NVKMS_E_IO;
		dev->handle = 0;
	}
	return (rc);
}
