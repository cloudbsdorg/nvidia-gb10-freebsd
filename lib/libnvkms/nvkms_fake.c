/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_fake.c - the fake backend: a made-up driver that answers the same
 *   requests from the fixtures the build links.
 */

#include <sys/param.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvkms_backend.h"
#include "nvkms_fake_priv.h"

/* The fault the run injects (NVKMS_FAKE_FAIL), or the empty string. */
static const char *
fake_fail(void)
{
	const char *fail = getenv("NVKMS_FAKE_FAIL");

	return (fail != NULL ? fail : "");
}

static const char *const fail_names[] = {
	NVKMS_FAKE_FAIL_OPEN,
	NVKMS_FAKE_FAIL_LIST,
	NVKMS_FAKE_FAIL_NOGPU,
	NVKMS_FAKE_FAIL_VERSION,
	NVKMS_FAKE_FAIL_ALLOC,
	NVKMS_FAKE_FAIL_DISP,
	NVKMS_FAKE_FAIL_CONNECTOR,
	NVKMS_FAKE_FAIL_DPY,
	NVKMS_FAKE_FAIL_MODES,
	NVKMS_FAKE_FAIL_FREE,
};

void
nvkms_fake_fail_names(char *buf, size_t len)
{
	unsigned i;

	buf[0] = '\0';
	for (i = 0; i < sizeof(fail_names) / sizeof(fail_names[0]); i++) {
		if (i != 0)
			(void)strlcat(buf, ", ", len);
		(void)strlcat(buf, fail_names[i], len);
	}
}

/* Is the fault the one named? */
static int
failed(const char *name)
{
	return (strcmp(fake_fail(), name) == 0);
}

/* Is the fault one the fake backend knows? */
static int
known_fault(const char *name)
{
	unsigned i;

	for (i = 0; i < sizeof(fail_names) / sizeof(fail_names[0]); i++)
		if (strcmp(fail_names[i], name) == 0)
			return (1);
	return (0);
}

static int
fake_open(nvkms_backend **bep, const nvkms_open_opts *opts, char *err,
    size_t errlen)
{
	const char *fail = fake_fail();
	char names[256];
	char msg[512];

	(void)opts;
	*bep = NULL;
	if (fail[0] == '\0')
		return (NVKMS_OK);
	if (strcmp(fail, NVKMS_FAKE_FAIL_OPEN) == 0) {
		nvkms_set_err(err, errlen,
		    "the fake backend cannot open the display device "
		    "(injected)");
		return (NVKMS_E_OPEN);
	}
	/* The other faults happen later: the open itself is fine. */
	if (known_fault(fail))
		return (NVKMS_OK);
	nvkms_fake_fail_names(names, sizeof(names));
	(void)snprintf(msg, sizeof(msg),
	    "the fake backend does not know that fault (the exact names: %s)",
	    names);
	nvkms_set_err(err, errlen, msg);
	return (NVKMS_E_INVAL);
}

static void
fake_close(nvkms_backend *be)
{
	free(be);
}

static void
fake_driver_version(nvkms_backend *be, nvrm_version *out)
{
	(void)be;
	memset(out, 0, sizeof(*out));
	(void)nvrm_version_parse(nvkms_fake_driver_version, 10, out);
}

static int
fake_list_gpus(nvkms_backend *be, nvkms_gpu_entry *list, unsigned max,
    unsigned *n, char *err, size_t errlen)
{
	unsigned count, i;

	(void)be;
	*n = 0;
	if (failed(NVKMS_FAKE_FAIL_LIST)) {
		nvkms_set_err(err, errlen,
		    "the fake backend cannot list the GPUs (injected)");
		return (NVKMS_E_IO);
	}
	if (failed(NVKMS_FAKE_FAIL_NOGPU))
		return (NVKMS_OK);
	count = MIN(max, nvkms_fake_gpu_total);
	for (i = 0; i < count; i++) {
		const nvkms_fake_gpu *g = &nvkms_fake_gpus[i];
		nvkms_gpu *gpu = &list[i].identity;

		list[i] = (nvkms_gpu_entry){
			.rm_device_instance = g->rm_device_instance,
			.have_rm_device_instance = true,
		};
		gpu->rm_gpu_id = g->rm_gpu_id;
		(void)snprintf(gpu->name, sizeof(gpu->name), "%s", g->name);
		(void)snprintf(gpu->uuid, sizeof(gpu->uuid), "%s", g->uuid);
	}
	*n = count;
	return (NVKMS_OK);
}

/* One connector of a made-up disp: its type, its signal format, whether a
 * display is attached to it, its EDID and its modes. */
static int
fake_connector(nvkms_disp *disp, const nvkms_fake_connector *fc, char *err,
    size_t errlen)
{
	nvkms_connector *conn = &disp->conn[disp->nconn];
	unsigned i;

	if (!nvkms_possible_heads_valid(disp, fc->head_mask)) {
		nvkms_set_err(err, errlen, "the fixture connector names an unknown head");
		return (NVKMS_E_IO);
	}
	conn->disp = disp;
	conn->handle = fc->handle;
	conn->type = fc->type;
	conn->signal_format = fc->signal_format;
	conn->connected = fc->connected;
	conn->dpy_id = fc->dpy_id;
	if (fc->edid_size > 0 && fc->edid != NULL) {
		unsigned size = fc->edid_size;

		if (size > NVKMS_EDID_MAX)
			size = NVKMS_EDID_MAX;
		conn->edid.size = size;
		conn->edid.valid = fc->edid_valid;
		conn->edid.present = 1;
		memcpy(conn->edid.buffer, fc->edid, size);
		nvkms_edid_parse(&conn->edid);
	}
	if (fc->nmode > 0 && fc->mode != NULL) {
		conn->mode = calloc(fc->nmode, sizeof(*conn->mode));
		if (conn->mode == NULL) {
			nvkms_set_err(err, errlen, "out of memory");
			return (NVKMS_E_NOMEM);
		}
		for (i = 0; i < fc->nmode; i++) {
			conn->mode[i].width = fc->mode[i].width;
			conn->mode[i].height = fc->mode[i].height;
			conn->mode[i].pixel_clock_hz =
			    fc->mode[i].pixel_clock_hz;
			conn->mode[i].refresh_mhz = fc->mode[i].refresh_mhz;
			conn->mode[i].refresh_hz =
			    fc->mode[i].refresh_mhz / NVKMS_MILLIHZ_PER_HZ;
			conn->mode[i].preferred = fc->mode[i].preferred;
			conn->mode[i].source = fc->mode[i].source;
			(void)snprintf(conn->mode[i].name,
			    sizeof(conn->mode[i].name), "%s", fc->mode[i].name);
		}
		conn->nmode = fc->nmode;
	}
	conn->possible_heads = fc->head_mask;
	disp->nconn++;
	return (NVKMS_OK);
}

/* Free a device that is only half built: the modes, the connectors, the
 * heads and the disps, in the reverse order they were made. */
static void
fake_free_partial(nvkms_device *dev)
{
	unsigned d, c;

	for (d = 0; d < dev->ndisp; d++) {
		nvkms_disp *disp = &dev->disp[d];

		for (c = 0; c < disp->nconn; c++)
			free(disp->conn[c].mode);
		free(disp->conn);
		free(disp->head);
	}
	free(dev->disp);
	free(dev);
}

static int
fake_query_fault(char *err, size_t errlen)
{
	static const struct {
		const char *name;
		const char *message;
	} faults[] = {
		{ NVKMS_FAKE_FAIL_DISP,
		  "the fake backend cannot read the disp (injected)" },
		{ NVKMS_FAKE_FAIL_CONNECTOR,
		  "the fake backend cannot read the connector (injected)" },
		{ NVKMS_FAKE_FAIL_DPY,
		  "the fake backend cannot read the display (injected)" },
		{ NVKMS_FAKE_FAIL_MODES,
		  "the fake backend cannot read the modes (injected)" },
	};
	unsigned i;

	for (i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
		if (failed(faults[i].name)) {
			nvkms_set_err(err, errlen, faults[i].message);
			return (NVKMS_E_IO);
		}
	}
	return (NVKMS_OK);
}

static int
fake_build_disp(nvkms_device *dev, unsigned index, const nvkms_fake_disp *fd,
    char *err, size_t errlen)
{
	nvkms_disp *disp = &dev->disp[index];
	unsigned c;
	int rc;

	disp->dev = dev;
	disp->handle = fd->handle;
	(void)snprintf(disp->gpu_string, sizeof(disp->gpu_string), "%s",
	    fd->gpu_string);
	if (fd->nhead > NVKMS_MAX_HEADS) {
		nvkms_set_err(err, errlen,
		    "the fixture head count exceeds the inventory limit");
		return (NVKMS_E_IO);
	}
	disp->head = fd->nhead > 0 ? calloc(fd->nhead, sizeof(*disp->head)) : NULL;
	if (fd->nhead > 0 && disp->head == NULL)
		goto nomem;
	nvkms_init_heads(disp, fd->nhead);
	disp->conn = fd->nconn > 0 ? calloc(fd->nconn, sizeof(*disp->conn)) : NULL;
	if (fd->nconn > 0 && disp->conn == NULL)
		goto nomem;
	for (c = 0; c < fd->nconn; c++) {
		rc = fake_query_fault(err, errlen);
		if (rc != NVKMS_OK)
			return (rc);
		rc = fake_connector(disp, &fd->conn[c], err, errlen);
		if (rc != NVKMS_OK)
			return (rc);
	}
	return (NVKMS_OK);

nomem:
	nvkms_set_err(err, errlen, "out of memory");
	return (NVKMS_E_NOMEM);
}

static int
fake_alloc_device(nvkms_backend *be, const nvkms_gpu_entry *gpu,
    nvkms_device **devp, char *err, size_t errlen)
{
	const nvkms_fake_gpu *fg = NULL;
	nvkms_device *dev;
	unsigned d;
	int rc;

	*devp = NULL;
	(void)be;
	if (failed(NVKMS_FAKE_FAIL_VERSION)) {
		nvkms_set_err(err, errlen,
		    "the fake backend refused the version handshake "
		    "(injected)");
		return (NVKMS_E_VERSION);
	}
	if (failed(NVKMS_FAKE_FAIL_ALLOC)) {
		nvkms_set_err(err, errlen,
		    "the fake backend cannot allocate the display device "
		    "(injected)");
		return (NVKMS_E_IO);
	}
	for (d = 0; d < nvkms_fake_gpu_total; d++) {
		if (nvkms_fake_gpus[d].rm_device_instance ==
		    gpu->rm_device_instance) {
			fg = &nvkms_fake_gpus[d];
			break;
		}
	}
	if (fg == NULL) {
		nvkms_set_errf(err, errlen,
		    "the fake backend has no GPU with RM device instance %u",
		    gpu->rm_device_instance);
		return (NVKMS_E_NODEV);
	}
	dev = calloc(1, sizeof(*dev));
	if (dev == NULL) {
		nvkms_set_err(err, errlen, "out of memory");
		return (NVKMS_E_NOMEM);
	}
	dev->rm_gpu_id = fg->rm_gpu_id;
	dev->handle = 1;
	dev->ndisp = fg->ndisp;
	dev->disp = fg->ndisp > 0 ?
	    calloc(fg->ndisp, sizeof(*dev->disp)) : NULL;
	if (fg->ndisp > 0 && dev->disp == NULL) {
		nvkms_set_err(err, errlen, "out of memory");
		free(dev);
		return (NVKMS_E_NOMEM);
	}
	for (d = 0; d < fg->ndisp; d++) {
		rc = fake_build_disp(dev, d, &fg->disp[d], err, errlen);
		if (rc != NVKMS_OK) {
			fake_free_partial(dev);
			return (rc);
		}
	}
	*devp = dev;
	return (NVKMS_OK);
}

static int
fake_free_device(nvkms_backend *be, nvkms_device *dev)
{
	(void)be;
	fake_free_partial(dev);
	/* the driver that refuses the release: the object is gone all the same */
	return (failed(NVKMS_FAKE_FAIL_FREE) ? NVKMS_E_IO : NVKMS_OK);
}

const nvkms_backend_ops nvkms_fake_ops = {
	.name = "fake",
	.open = fake_open,
	.close = fake_close,
	.driver_version = fake_driver_version,
	.list_gpus = fake_list_gpus,
	.alloc_device = fake_alloc_device,
	.free_device = fake_free_device,
};
