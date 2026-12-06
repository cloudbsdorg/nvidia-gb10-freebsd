/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_monitor_json.c - the JSON output of gpu-smi (schema gpu-smi.v1): the
 * emitter.  It walks nvrm_monitor_fields[]; the schema generator
 * (nvrm_monitor_schema.c) walks the same table, so a value added to the table
 * appears in both or in neither.
 *
 * The output is a contract for a machine, not for a person: one document
 * (--json), or a stream of records (--jsonl).  Every record names its schema
 * and its kind, so a consumer dispatches on the kind and never has to guess.
 * Every function returns 0, or -1 when the stream failed (EPIPE included); a
 * record is one compact line, flushed.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_monitor_json_priv.h"

/* ---- emitter ----------------------------------------------------------- */

static void
put_head(const nvrm_ctx *ctx, FILE *fp, const char *kind)
{
	fprintf(fp, "{\"schema\":\"%s\",\"schema_version\":\"%s\","
	    "\"schema_version_major\":%d,\"schema_version_minor\":%d,"
	    "\"tool\":\"%s\",\"kind\":\"%s\",\"backend\":\"%s\","
	    "\"built_for_rm_version\":\"%s\",\"running_rm_version\":",
	    MONITOR_SCHEMA_ID, MONITOR_SCHEMA_VERSION, 1, MONITOR_SCHEMA_MINOR,
	    MONITOR_TOOL, kind, nvrm_backend_name(ctx), NVRM_RM_VERSION);
	nvrm_json_put_strv(fp, nvrm_rm_running_version(ctx));
	nvrm_json_put_versions(ctx, fp);
}

/* What the provider told about one GPU. */
struct gpu_read {
	nvrm_monitor_stats	st;
	nvrm_monitor_process	list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned		nproc;
};

/*
 * Read one GPU: the statistics and the processes.  Returns 0, or the error
 * of the provider: a provider that failed has not seen "no process", and an
 * empty list would say so.  A provider with no monitor (NVRM_E_NOTSUP) is
 * not a failure: every value says why it is not there.
 */
static int
read_gpu(const nvrm_device *dev, struct gpu_read *r)
{
	int reason = NVRM_R_NOT_QUERIED, rc;

	memset(r, 0, sizeof(*r));
	rc = nvrm_monitor_query(dev, &r->st);
	if (rc != NVRM_OK && rc != NVRM_E_NOTSUP)
		return (rc);
	rc = nvrm_monitor_processes(dev, r->list, NVRM_MONITOR_MAX_PROCESSES,
	    &r->nproc, &reason);
	if (rc != NVRM_OK && rc != NVRM_E_NOTSUP)
		return (rc);
	return (0);
}

/* The processes of one GPU. */
static void
put_processes(const struct gpu_read *r, FILE *fp)
{
	unsigned i;

	fputs("\"processes\":[", fp);
	for (i = 0; i < r->nproc; i++) {
		fprintf(fp, "%s{\"pid\":%d,\"name\":", i != 0 ? "," : "",
		    (int)r->list[i].pid);
		nvrm_json_put_str(fp, r->list[i].name);
		fputs(",\"engine\":", fp);
		nvrm_json_put_str(fp, nvrm_engine_name(r->list[i].engine) !=
		    NULL ? nvrm_engine_name(r->list[i].engine) : "unknown");
		fputs(",\"utilization\":", fp);
		nvrm_json_put_u64(fp, &r->list[i].utilization);
		fputc('}', fp);
	}
	fputc(']', fp);
}

/* One GPU: its identity and every value of the monitor. */
static void
put_gpu(const nvrm_device *dev, const struct gpu_read *r, FILE *fp)
{
	const nvrm_device_info *info = nvrm_device_info_get(dev);
	const nvrm_monitor_stats *st = &r->st;
	unsigned g, i, k;

	fprintf(fp, "{\"index\":%u,\"uuid\":", dev->index);
	nvrm_json_put_strv(fp, &info->uuid);
	for (g = 0; g < nvrm_monitor_ngroups; g++) {
		fprintf(fp, ",\"%s\":{", nvrm_monitor_group_names[g]);
		for (i = 0, k = 0; i < nvrm_monitor_nfields; i++) {
			const nvrm_monitor_field *f = &nvrm_monitor_fields[i];

			if (strcmp(f->group, nvrm_monitor_group_names[g]) != 0)
				continue;
			fprintf(fp, "%s\"%s\":", k++ != 0 ? "," : "", f->name);
			nvrm_json_put_u64(fp, (const nvrm_u64 *)
			    ((const char *)st + f->offset));
		}
		fputc('}', fp);
	}
	fputc(',', fp);
	put_processes(r, fp);
	fputc('}', fp);
}

/*
 * Read every GPU before the first byte of the record is written: when the
 * provider fails on one, nothing of the record reaches the stream and the
 * caller reports the failure.  Returns 0 (*out holds one entry per GPU),
 * -1 for an error of ours (memory), or NVRM_MONITOR_JSON_PROVIDER when the
 * provider failed to read.
 */
static int
read_gpus(const nvrm_ctx *ctx, struct gpu_read **out)
{
	unsigned i, n = nvrm_device_count(ctx);
	struct gpu_read *r = NVRM_CALLOC(n != 0 ? n : 1, sizeof(*r));
	int rc;

	if (r == NULL)
		return (-1);
	for (i = 0; i < n; i++) {
		rc = read_gpu(nvrm_device_get(ctx, i), &r[i]);
		if (rc != 0) {
			free(r);
			/* Only a failed read is the provider's: running out
			 * of memory or a bad call is ours. */
			return (rc == NVRM_E_IO ? NVRM_MONITOR_JSON_PROVIDER :
			    -1);
		}
	}
	*out = r;
	return (0);
}

/* Every GPU, as read. */
static void
put_gpus(const nvrm_ctx *ctx, const struct gpu_read *r, FILE *fp)
{
	unsigned i;

	fputs("\"gpus\":[", fp);
	for (i = 0; i < nvrm_device_count(ctx); i++) {
		if (i != 0)
			fputc(',', fp);
		put_gpu(nvrm_device_get(ctx, i), &r[i], fp);
	}
	fputc(']', fp);
}

static int
finish(FILE *fp)
{
	fputc('\n', fp);
	if (fflush(fp) != 0 || (ferror)(fp))
		return (-1);
	return (0);
}

/* A record with the GPUs in it (a sample has a sequence number). */
static int
put_record(const nvrm_ctx *ctx, FILE *fp, const char *kind, int has_seq,
    unsigned long seq)
{
	struct gpu_read *r;
	int rc = read_gpus(ctx, &r);

	if (rc != 0)
		return (rc);
	put_head(ctx, fp, kind);
	if (has_seq)
		fprintf(fp, ",\"sequence\":%lu", seq);
	fputc(',', fp);
	put_gpus(ctx, r, fp);
	fputc('}', fp);
	free(r);
	return (finish(fp));
}

int
nvrm_monitor_json_document(const nvrm_ctx *ctx, FILE *fp)
{
	return (put_record(ctx, fp, "document", 0, 0));
}

int
nvrm_monitor_json_header(const nvrm_ctx *ctx, FILE *fp)
{
	put_head(ctx, fp, "header");
	fputc('}', fp);
	return (finish(fp));
}

int
nvrm_monitor_json_sample(const nvrm_ctx *ctx, FILE *fp, unsigned long seq)
{
	return (put_record(ctx, fp, "sample", 1, seq));
}

int
nvrm_monitor_json_end(unsigned count, FILE *fp)
{
	fprintf(fp, "{\"schema\":\"%s\",\"schema_version\":\"%s\","
	    "\"schema_version_major\":%d,\"schema_version_minor\":%d,"
	    "\"tool\":\"%s\",\"kind\":\"end\",\"count\":%u}",
	    MONITOR_SCHEMA_ID, MONITOR_SCHEMA_VERSION, 1, MONITOR_SCHEMA_MINOR,
	    MONITOR_TOOL, count);
	return (finish(fp));
}

int
nvrm_monitor_json_error(const char *code, const char *message, FILE *fp)
{
	fprintf(fp, "{\"schema\":\"%s\",\"schema_version\":\"%s\","
	    "\"schema_version_major\":%d,\"schema_version_minor\":%d,"
	    "\"tool\":\"%s\",\"kind\":\"error\",\"error\":{\"code\":",
	    MONITOR_SCHEMA_ID, MONITOR_SCHEMA_VERSION, 1, MONITOR_SCHEMA_MINOR,
	    MONITOR_TOOL);
	nvrm_json_put_str(fp, code);
	fputs(",\"message\":", fp);
	nvrm_json_put_str(fp, message);
	fputs("}}", fp);
	return (finish(fp));
}
