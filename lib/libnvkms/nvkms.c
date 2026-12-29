/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms.c - the context: the backend selection, the open and the close, the
 *   versions, the GPUs and the accessors of the display model.
 */

#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm_device.h>

#include "nvkms_backend.h"

void
nvkms_set_err(char *buf, size_t len, const char *msg)
{
	if (buf == NULL || len == 0)
		return;
	(void)snprintf(buf, len, "%s", msg);
}

void
nvkms_set_errf(char *buf, size_t len, const char *fmt, ...)
{
	va_list ap;

	if (buf == NULL || len == 0)
		return;
	va_start(ap, fmt);
	(void)vsnprintf(buf, len, fmt, ap);
	va_end(ap);
}

void
nvkms_set_err_errno(char *buf, size_t len, const char *what, int err)
{
	if (buf == NULL || len == 0)
		return;
	(void)snprintf(buf, len, "%s: %s", what, strerror(err));
}

/* Initialise one record per hardware head. Slice 1 only reads capability
 * masks and has no active route data. */
void
nvkms_init_heads(nvkms_disp *disp, unsigned count)
{
	unsigned index;

	disp->nhead = count;
	for (index = 0; index < count; index++) {
		disp->head[index].index = index;
		disp->head[index].dpy_id = NVKMS_DPY_UNKNOWN;
		disp->head[index].connector = NVKMS_CONNECTOR_UNKNOWN;
	}
}

/* The backend named by the options, else NVKMS_BACKEND (not in a set-id
 * process), else the default provider.  NULL, with err set, when none. */
static const nvkms_backend_ops *
choose_backend(const nvkms_open_opts *opts, char *err, size_t errlen)
{
	const nvkms_backend_ops *ops;
	const char *name;
	bool from_env;

	name = opts != NULL ? opts->backend : NULL;
	from_env = name == NULL && !issetugid();
	if (from_env) {
		name = getenv("NVKMS_BACKEND");
		if (name != NULL && name[0] == '\0')
			name = NULL;
	}
	ops = nvkms_backend_select(name);
	if (ops == NULL)
		nvkms_backend_name_error(name, from_env, err, errlen);
	return (ops);
}

static void
free_ctx(nvkms_ctx *ctx)
{
	ctx->ops->close(ctx->be);
	free(ctx);
}

/* What is wrong with the options of nvkms_open(), or NULL. */
static const char *
open_opts_problem(const nvkms_open_opts *opts)
{
	size_t i;

	if (opts == NULL)
		return (NULL);
	if ((opts->flags & ~NVKMS_OPEN_KNOWN_FLAGS) != 0)
		return ("unknown open flags: the options were built for "
		    "another version of libnvkms");
	for (i = 0; i < sizeof(opts->reserved) / sizeof(opts->reserved[0]); i++)
		if (opts->reserved[i] != 0)
			return ("nvkms_open_opts.reserved must be zero: the "
			    "options were built for another version of "
			    "libnvkms");
	return (NULL);
}

int
nvkms_open(nvkms_ctx **ctxp, const nvkms_open_opts *opts, char *err,
    size_t errlen)
{
	const nvkms_backend_ops *ops;
	const char *problem;
	nvkms_ctx *ctx;
	int rc;

	if (ctxp == NULL)
		return (NVKMS_E_INVAL);
	*ctxp = NULL;
	problem = open_opts_problem(opts);
	nvkms_set_err(err, errlen, problem != NULL ? problem : "");
	if (problem != NULL)
		return (NVKMS_E_INVAL);
	ops = choose_backend(opts, err, errlen);
	if (ops == NULL) {
		if (opts != NULL && opts->backend != NULL)
			return (NVKMS_E_INVAL);
		return (NVKMS_E_NOBACKEND);
	}
	ctx = calloc(1, sizeof(*ctx));
	if (ctx == NULL) {
		nvkms_set_err(err, errlen, "out of memory");
		return (NVKMS_E_NOMEM);
	}
	ctx->ops = ops;
	rc = ops->open(&ctx->be, opts, err, errlen);
	if (rc != NVKMS_OK) {
		free(ctx);
		return (rc);
	}
	ops->driver_version(ctx->be, &ctx->driver);
	rc = ops->list_gpus(ctx->be, ctx->gpu, NVKMS_MAX_GPUS, &ctx->ngpu,
	    err, errlen);
	if (rc != NVKMS_OK) {
		free_ctx(ctx);
		return (rc);
	}
	*ctxp = ctx;
	return (NVKMS_OK);
}

void
nvkms_close(nvkms_ctx *ctx)
{
	if (ctx != NULL)
		free_ctx(ctx);
}

const char *
nvkms_backend_name(const nvkms_ctx *ctx)
{
	return (ctx->ops->name);
}

#define NVKMS_STRINGIFY_(x)	#x
#define NVKMS_STRINGIFY(x)	NVKMS_STRINGIFY_(x)
#define NVKMS_LIBRARY_VERSION_STRING \
	NVKMS_STRINGIFY(NVKMS_API_MAJOR) "." NVKMS_STRINGIFY(NVKMS_API_MINOR) ".0"

static nvrm_version built_for_version, library_version;
static pthread_once_t versions_once = PTHREAD_ONCE_INIT;

static void
init_versions(void)
{
	(void)nvrm_version_parse(NVKMS_BUILT_FOR_VERSION, 10,
	    &built_for_version);
	(void)nvrm_version_parse(NVKMS_LIBRARY_VERSION_STRING, 10,
	    &library_version);
}

const nvrm_version *
nvkms_driver_version(const nvkms_ctx *ctx)
{
	return (&ctx->driver);
}

const nvrm_version *
nvkms_built_for_version(void)
{
	pthread_once(&versions_once, init_versions);
	return (&built_for_version);
}

const nvrm_version *
nvkms_library_version(void)
{
	pthread_once(&versions_once, init_versions);
	return (&library_version);
}

unsigned
nvkms_gpu_count(const nvkms_ctx *ctx)
{
	return (ctx->ngpu);
}

static int
check_index(const void *out, unsigned index, unsigned count)
{
	if (out == NULL)
		return (NVKMS_E_INVAL);
	return (index < count ? NVKMS_OK : NVKMS_E_NODEV);
}

int
nvkms_gpu_get(const nvkms_ctx *ctx, unsigned index, nvkms_gpu *out)
{
	int rc = ctx == NULL ? NVKMS_E_INVAL :
	    check_index(out, index, ctx->ngpu);

	if (rc == NVKMS_OK)
		*out = ctx->gpu[index].identity;
	return (rc);
}

/* NVIDIA 580.178.04 rejects an RM GPU device id at or above NV_MAX_DEVICES
 * in the NVKMS device allocation of nvkms-rm.c. */
static bool
rm_instance_usable(const nvkms_gpu_entry *gpu)
{
	return (gpu->have_rm_device_instance &&
	    gpu->rm_device_instance < NVRM_RM_DEVICE_INSTANCE_COUNT);
}

/* The cause first, which names the GPU and the value, then the action and the
 * scope. The text is bounded by the caller's buffer and a short buffer cuts
 * the end, so the cause survives. */
static void
rm_instance_refusal(const nvkms_gpu_entry *gpu, char *err, size_t errlen)
{
	const char scope[] = "display allocation was skipped for this GPU only; "
	    "see nvkms(3)";

	if (!gpu->have_rm_device_instance)
		nvkms_set_errf(err, errlen,
		    "RM GPU ID 0x%08x (%u) has no RM device instance: the RM "
		    "provider reports none; %s",
		    gpu->identity.rm_gpu_id, gpu->identity.rm_gpu_id, scope);
	else
		nvkms_set_errf(err, errlen,
		    "RM reported instance %u for RM GPU ID 0x%08x (%u), "
		    "outside the NVKMS range 0-%u; %s",
		    gpu->rm_device_instance, gpu->identity.rm_gpu_id,
		    gpu->identity.rm_gpu_id, NVRM_RM_DEVICE_INSTANCE_COUNT - 1,
		    scope);
}

int
nvkms_device_alloc(nvkms_ctx *ctx, unsigned gpu_index, nvkms_device **devp,
    char *err, size_t errlen)
{
	nvkms_device *dev;
	int rc;

	nvkms_set_err(err, errlen, "");
	if (devp == NULL) {
		nvkms_set_err(err, errlen, "a device output pointer is needed");
		return (NVKMS_E_INVAL);
	}
	*devp = NULL;
	if (ctx == NULL) {
		nvkms_set_err(err, errlen, "a context is needed");
		return (NVKMS_E_INVAL);
	}
	if (gpu_index >= ctx->ngpu) {
		nvkms_set_err(err, errlen, "no such GPU");
		return (NVKMS_E_NODEV);
	}
	if (!rm_instance_usable(&ctx->gpu[gpu_index])) {
		rm_instance_refusal(&ctx->gpu[gpu_index], err, errlen);
		return (NVKMS_E_BADINSTANCE);
	}
	rc = ctx->ops->alloc_device(ctx->be, &ctx->gpu[gpu_index], &dev, err,
	    errlen);
	if (rc != NVKMS_OK)
		return (rc);
	dev->ctx = ctx;
	dev->rm_gpu_id = ctx->gpu[gpu_index].identity.rm_gpu_id;
	*devp = dev;
	return (NVKMS_OK);
}

int
nvkms_device_free(nvkms_device *dev)
{
	if (dev == NULL)
		return (NVKMS_E_INVAL);
	dev->ctx->ops->free_device(dev->ctx->be, dev);
	return (NVKMS_OK);
}

unsigned
nvkms_device_disp_count(const nvkms_device *dev)
{
	return (dev->ndisp);
}

int
nvkms_device_disp_get(const nvkms_device *dev, unsigned index,
    nvkms_disp **dispp)
{
	int rc = dev == NULL ? NVKMS_E_INVAL :
	    check_index(dispp, index, dev->ndisp);

	if (rc == NVKMS_OK)
		*dispp = &dev->disp[index];
	return (rc);
}

uint32_t
nvkms_disp_handle(const nvkms_disp *disp)
{
	return (disp->handle);
}

const char *
nvkms_disp_gpu_string(const nvkms_disp *disp)
{
	return (disp->gpu_string);
}

unsigned
nvkms_disp_connector_count(const nvkms_disp *disp)
{
	return (disp->nconn);
}

int
nvkms_disp_connector_get(const nvkms_disp *disp, unsigned index,
    nvkms_connector **connp)
{
	int rc = disp == NULL ? NVKMS_E_INVAL :
	    check_index(connp, index, disp->nconn);

	if (rc == NVKMS_OK)
		*connp = &disp->conn[index];
	return (rc);
}

unsigned
nvkms_disp_head_count(const nvkms_disp *disp)
{
	return (disp->nhead);
}

int
nvkms_disp_head_get(const nvkms_disp *disp, unsigned index,
    nvkms_head **headp)
{
	int rc = disp == NULL ? NVKMS_E_INVAL :
	    check_index(headp, index, disp->nhead);

	if (rc == NVKMS_OK)
		*headp = &disp->head[index];
	return (rc);
}

const char *
nvkms_disp_display_scope(const nvkms_disp *disp)
{
	(void)disp;
	return (NVKMS_DISPLAY_SCOPE_STATIC);
}

uint32_t
nvkms_connector_possible_heads(const nvkms_connector *conn)
{
	return (conn->possible_heads);
}

uint32_t
nvkms_connector_handle(const nvkms_connector *conn)
{
	return (conn->handle);
}

int
nvkms_connector_type(const nvkms_connector *conn)
{
	return (conn->type);
}

int
nvkms_connector_signal_format(const nvkms_connector *conn)
{
	return (conn->signal_format);
}

int
nvkms_connector_connected(const nvkms_connector *conn)
{
	return (conn->connected);
}

const nvkms_edid *
nvkms_connector_edid(const nvkms_connector *conn)
{
	return (&conn->edid);
}

unsigned
nvkms_connector_mode_count(const nvkms_connector *conn)
{
	return (conn->nmode);
}

int
nvkms_connector_mode_get(const nvkms_connector *conn, unsigned index,
    nvkms_mode *out)
{
	int rc = conn == NULL ? NVKMS_E_INVAL :
	    check_index(out, index, conn->nmode);

	if (rc == NVKMS_OK)
		*out = conn->mode[index];
	return (rc);
}

int
nvkms_connector_preferred_mode(const nvkms_connector *conn, nvkms_mode *out)
{
	unsigned i;

	if (conn == NULL || out == NULL)
		return (NVKMS_E_INVAL);
	for (i = 0; i < conn->nmode; i++) {
		if (conn->mode[i].preferred) {
			*out = conn->mode[i];
			return (NVKMS_OK);
		}
	}
	return (NVKMS_E_NOENT);
}

unsigned
nvkms_head_index(const nvkms_head *head)
{
	return (head->index);
}

uint32_t
nvkms_head_dpy_id(const nvkms_head *head)
{
	return (head->dpy_id);
}

unsigned
nvkms_head_connector_index(const nvkms_head *head)
{
	return (head->connector);
}
