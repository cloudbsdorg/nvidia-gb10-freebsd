/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm.c - enumeration, the context, the versions and the device accessors.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_core_priv.h"

/* ---- enumeration ------------------------------------------------------- */

/* 1 when any value failed because the system call itself failed. */
static int
info_has_call_failure(nvrm_device_info *info)
{
	unsigned i;

	for (i = 0; i < nvrm_nfields; i++) {
		if (nvrm_fields[i].kind == NVRM_K_VERSION) {
			const nvrm_version_field *v = (const nvrm_version_field *)
			    ((const char *)info + nvrm_fields[i].offset);

			if (!v->version.available && strcmp(v->version.reason,
			    nvrm_reason_id(NVRM_R_OS_CALL_FAILED)) == 0)
				return (1);
		} else if (*nvrm_field_reason(info, &nvrm_fields[i]) ==
		    NVRM_R_OS_CALL_FAILED)
			return (1);
	}
	for (i = 0; i < NVRM_NCAPS; i++)
		if (info->caps[i].reason == NVRM_R_OS_CALL_FAILED)
			return (1);
	return (0);
}

static void
free_ctx(nvrm_ctx *ctx)
{
	unsigned i;

	for (i = 0; i < ctx->ndev; i++)
		ctx->ops->gpu_close(ctx->dev[i].gpu);
	ctx->ops->close(ctx->be);
	free(ctx);
}

/* The backend named by the options, else NVRM_BACKEND (not in a set-id
 * process), else the best usable one.  NULL, with err set, when none. */
static const nvrm_backend_ops *
choose_backend(const nvrm_enum_opts *opts, char *err, size_t errlen)
{
	const nvrm_backend_ops *ops;
	const char *name;
	int tainted;

	name = opts != NULL ? opts->backend : NULL;
	if (name == NULL) {
		tainted = nvrm_issetugid_hook != NULL ?
		    nvrm_issetugid_hook() : issetugid();
		if (!tainted)
			name = getenv("NVRM_BACKEND");
	}
	if (name != NULL && name[0] == '\0')
		name = NULL;
	ops = nvrm_backend_select(name);
	if (ops == NULL)
		nvrm_core_set_err(err, errlen, name != NULL ?
		    "no such backend (known: rm, fake)" :
		    "no usable backend: /dev/nvidiactl is missing, so the "
		    "NVIDIA kernel module is not loaded (kldload nvidia); for "
		    "tests without hardware select the fake backend "
		    "(opts->backend = \"fake\", or NVRM_BACKEND=fake unless "
		    "the process is set-user-ID)");
	return (ops);
}

/* Attach the GPUs the backend lists and query each one. */
static int
open_devices(nvrm_ctx *ctx, char *err, size_t errlen)
{
	uint32_t ids[NVRM_MAX_GPUS];
	char msg[96];
	unsigned n, i;
	int rc;

	rc = ctx->ops->list_gpus(ctx->be, ids, NVRM_MAX_GPUS, &n, err, errlen);
	/* No GPU is a result, not an error: the context holds zero devices. */
	for (i = 0; rc == NVRM_OK && i < n; i++) {
		rc = ctx->ops->gpu_open(ctx->be, ids[i], &ctx->dev[i].gpu, err,
		    errlen);
		if (rc != NVRM_OK)
			break;
		ctx->dev[i].ctx = ctx;
		ctx->dev[i].index = i;
		ctx->ndev = i + 1;
		nvrm_query_device(ctx->ops, ctx->dev[i].gpu, &ctx->dev[i].info);
		if (info_has_call_failure(&ctx->dev[i].info)) {
			snprintf(msg, sizeof(msg), "a system call to the "
			    "driver failed while reading GPU %u", i);
			nvrm_core_set_err(err, errlen, msg);
			rc = NVRM_E_IO;
		}
	}
	return (rc);
}

int
nvrm_enumerate(nvrm_ctx **ctxp, const nvrm_enum_opts *opts, char *err,
    size_t errlen)
{
	const nvrm_backend_ops *ops;
	nvrm_ctx *ctx;
	int rc;

	*ctxp = NULL;
	nvrm_core_set_err(err, errlen, "");
	if (opts != NULL && (opts->flags & ~NVRM_ENUM_KNOWN_FLAGS) != 0) {
		nvrm_core_set_err(err, errlen,
		    "unknown enumeration flags: the options "
		    "were built for another version of libnvrm");
		return (NVRM_E_INVAL);
	}
	if (opts != NULL && (opts->reserved[0] | opts->reserved[1] |
	    opts->reserved[2] | opts->reserved[3]) != 0) {
		nvrm_core_set_err(err, errlen,
		    "nvrm_enum_opts.reserved must be zero: "
		    "the options were built for another version of libnvrm");
		return (NVRM_E_INVAL);
	}
	ops = choose_backend(opts, err, errlen);
	if (ops == NULL)
		return (NVRM_E_NOBACKEND);
	ctx = NVRM_CALLOC(1, sizeof(*ctx));
	if (ctx == NULL) {
		nvrm_core_set_err(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	ctx->ops = ops;
	rc = ops->open(&ctx->be, err, errlen);
	if (rc != NVRM_OK) {
		free(ctx);
		return (rc);
	}
	ops->running_version(ctx->be, &ctx->running);
	ops->driver_version(ctx->be, &ctx->driver);
	ops->rm_api_version(ctx->be, &ctx->rm_api);
	rc = open_devices(ctx, err, errlen);
	if (rc == NVRM_OK)
		rc = ops->limit(ctx->be, opts != NULL &&
		    (opts->flags & NVRM_ENUM_ALLOW_ALLOC) != 0);
	if (rc == NVRM_E_CAPSICUM)
		nvrm_core_set_err(err, errlen,
		    "cannot limit the descriptors for capability mode");
	if (rc != NVRM_OK) {
		free_ctx(ctx);
		return (rc);
	}
	/* Before the tool enters capability mode: see nvrm_monitor.c. */
	nvrm_monitor_names_snapshot();
	*ctxp = ctx;
	return (NVRM_OK);
}

void
nvrm_close(nvrm_ctx *ctx)
{
	if (ctx != NULL)
		free_ctx(ctx);
}

const char *
nvrm_backend_name(const nvrm_ctx *ctx)
{
	return (ctx->ops->name);
}

const nvrm_str *
nvrm_rm_running_version(const nvrm_ctx *ctx)
{
	return (&ctx->running);
}

#define NVRM_LIBRARY_VERSION_STRING \
	NVRM_STRINGIFY(NVRM_API_MAJOR) "." NVRM_STRINGIFY(NVRM_API_MINOR) ".0"
#define NVRM_SYMBOL_VERSION_STRING \
	"NVRM_" NVRM_STRINGIFY(NVRM_API_MAJOR) "." NVRM_STRINGIFY(NVRM_API_MINOR)

static nvrm_version built_for_version, library_version, symbol_version;
static pthread_once_t versions_once = PTHREAD_ONCE_INIT;

static void
init_versions(void)
{
	(void)nvrm_version_parse(NVRM_RM_VERSION, 10, &built_for_version);
	(void)nvrm_version_parse(NVRM_LIBRARY_VERSION_STRING, 10,
	    &library_version);
	memset(&symbol_version, 0, sizeof(symbol_version));
	snprintf(symbol_version.string, sizeof(symbol_version.string), "%s",
	    NVRM_SYMBOL_VERSION_STRING);
	symbol_version.parts[0] = NVRM_API_MAJOR;
	symbol_version.parts[1] = NVRM_API_MINOR;
	symbol_version.width[0] = symbol_version.width[1] = 1;
	symbol_version.nparts = 2;
	symbol_version.available = 1;
}

const nvrm_version *
nvrm_driver_version(const nvrm_ctx *ctx)
{
	return (&ctx->driver);
}

const nvrm_version *
nvrm_rm_api_version(const nvrm_ctx *ctx)
{
	return (&ctx->rm_api);
}

const nvrm_version *
nvrm_built_for_version(void)
{
	pthread_once(&versions_once, init_versions);
	return (&built_for_version);
}

const nvrm_version *
nvrm_library_version(void)
{
	pthread_once(&versions_once, init_versions);
	return (&library_version);
}

const nvrm_version *
nvrm_symbol_version(void)
{
	pthread_once(&versions_once, init_versions);
	return (&symbol_version);
}

unsigned
nvrm_device_count(const nvrm_ctx *ctx)
{
	return (ctx->ndev);
}

nvrm_device *
nvrm_device_get(const nvrm_ctx *ctx, unsigned index)
{
	if (index >= ctx->ndev)
		return (NULL);
	return ((nvrm_device *)&ctx->dev[index]);
}

const nvrm_device_info *
nvrm_device_info_get(const nvrm_device *dev)
{
	return (&dev->info);
}

bool
nvrm_device_rm_instance(const nvrm_device *dev, uint32_t *instance)
{
	const nvrm_backend_ops *ops = dev->ctx->ops;

	if (instance == NULL || ops->gpu_rm_instance == NULL)
		return (false);
	return (ops->gpu_rm_instance(dev->gpu, instance));
}

int
nvrm_device_refresh(nvrm_device *dev)
{
	nvrm_query_device(dev->ctx->ops, dev->gpu, &dev->info);
	return (info_has_call_failure(&dev->info) ? NVRM_E_IO : NVRM_OK);
}
