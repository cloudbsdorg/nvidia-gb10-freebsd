/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_monitor_json.c - the JSON output of gpu-smi (schema gpu-smi.v1) and
 * the schema itself.  The emitter walks nvrm_monitor_fields[]; the schema
 * generator walks the same table, so a value added to the table appears in
 * both or in neither.
 *
 * The output is a contract for a machine, not for a person: one document
 * (--json), or a stream of records (--jsonl).  Every record names its
 * schema and its kind, so a consumer dispatches on the kind and never has
 * to guess.  Every function returns 0, or -1 when the stream failed (EPIPE
 * included); a record is one compact line, flushed.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_internal.h"

#define MONITOR_SCHEMA_ID	"gpu-smi.v1"
#define MONITOR_SCHEMA_MINOR	0
#define MONITOR_SCHEMA_VERSION	"1." NVRM_STRINGIFY(MONITOR_SCHEMA_MINOR)
#define MONITOR_TOOL		"gpu-smi"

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

/* ---- schema generator -------------------------------------------------- */

/* One value: available with a number, or unavailable with a reason. */
static void
schema_u64(FILE *fp)
{
	nvrm_json_schema_value(fp, "u64",
	    "{ \"type\": \"integer\", \"minimum\": 0 }", 0);
}

/* One group of the monitor: the values of that group. */
static void
schema_group(FILE *fp, const char *group)
{
	unsigned i, n = 0;

	nvrm_json_schema_group_begin(fp, group);
	for (i = 0; i < nvrm_monitor_nfields; i++)
		if (strcmp(nvrm_monitor_fields[i].group, group) == 0)
			nvrm_json_schema_group_name(fp, n++,
			    nvrm_monitor_fields[i].name);
	nvrm_json_schema_group_props(fp);
	for (i = 0, n = 0; i < nvrm_monitor_nfields; i++)
		if (strcmp(nvrm_monitor_fields[i].group, group) == 0)
			nvrm_json_schema_group_prop(fp, n++,
			    nvrm_monitor_fields[i].name, "u64",
			    nvrm_monitor_fields[i].desc);
	nvrm_json_schema_group_end(fp);
}

/* The header of the schema, the enums and the unavailable shape. */
static void
schema_prelude(FILE *fp)
{
	fprintf(fp, "{\n"
	    "  \"$schema\": \"https://json-schema.org/draft/2020-12/schema\",\n"
	    "  \"$id\": \"urn:cloudbsd:nvrm:schema:%s\",\n"
	    "  \"title\": \"gpu-smi output, major version 1, minor %d\",\n"
	    "  \"description\": \"One schema for every gpu-smi mode: --json "
	    "prints one document; --jsonl prints a header, one sample record "
	    "per reading and an end record; a failure prints an error. "
	    "Generated by gpu-smi --schema from the library's monitor field "
	    "table; do not edit.\",\n"
	    "  \"oneOf\": [\n"
	    "    { \"$ref\": \"#/$defs/document\" },\n"
	    "    { \"$ref\": \"#/$defs/header\" },\n"
	    "    { \"$ref\": \"#/$defs/sample\" },\n"
	    "    { \"$ref\": \"#/$defs/end\" },\n"
	    "    { \"$ref\": \"#/$defs/error\" }\n"
	    "  ],\n"
	    "  \"$defs\": {\n", MONITOR_SCHEMA_ID, MONITOR_SCHEMA_MINOR);
	nvrm_json_schema_common(fp);
}

/* One process of a GPU. */
static void
schema_process(FILE *fp)
{
	fputs("    \"process\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"pid\", \"name\", \"engine\", "
	    "\"utilization\"],\n"
	    "      \"properties\": {\n"
	    "        \"pid\": { \"type\": \"integer\", \"minimum\": 0 },\n"
	    "        \"name\": { \"type\": \"string\" },\n"
	    "        \"engine\": { \"type\": \"string\" },\n"
	    "        \"utilization\": { \"$ref\": \"#/$defs/u64\" }\n"
	    "      }\n"
	    "    },\n", fp);
}

/* One GPU: its identity, every group of the monitor and its processes. */
static void
schema_gpu(FILE *fp)
{
	unsigned i;

	fprintf(fp, "    \"gpu\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"index\", \"uuid\"");
	for (i = 0; i < nvrm_monitor_ngroups; i++)
		fprintf(fp, ", \"%s\"", nvrm_monitor_group_names[i]);
	fputs(", \"processes\"],\n"
	    "      \"properties\": {\n"
	    "        \"index\": { \"type\": \"integer\", \"minimum\": 0 },\n"
	    "        \"uuid\": { \"$ref\": \"#/$defs/text\" },\n", fp);
	for (i = 0; i < nvrm_monitor_ngroups; i++)
		fprintf(fp, "        \"%s\": { \"$ref\": \"#/$defs/group_%s\" },\n",
		    nvrm_monitor_group_names[i], nvrm_monitor_group_names[i]);
	fprintf(fp, "        \"processes\": {\n"
	    "          \"type\": \"array\",\n"
	    "          \"maxItems\": %d,\n"
	    "          \"items\": { \"$ref\": \"#/$defs/process\" }\n"
	    "        }\n"
	    "      }\n"
	    "    },\n", NVRM_MONITOR_MAX_PROCESSES);
}

/* The document, the header and the sample record. */
static void
schema_documents(FILE *fp)
{
	fprintf(fp, "    \"document\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_version\", "
	    "\"schema_version_major\", \"schema_version_minor\", \"tool\", "
	    "\"kind\", \"backend\", \"built_for_rm_version\", "
	    "\"running_rm_version\", \"versions\", \"gpus\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_version\": { \"const\": \"%s\" },\n"
	    "        \"schema_version_major\": { \"const\": 1 },\n"
	    "        \"schema_version_minor\": { \"const\": %d },\n"
	    "        \"tool\": { \"const\": \"%s\" },\n"
	    "        \"kind\": { \"const\": \"document\" },\n"
	    "        \"backend\": { \"type\": \"string\" },\n"
	    "        \"built_for_rm_version\": { \"type\": \"string\" },\n"
	    "        \"running_rm_version\": { \"$ref\": \"#/$defs/text\" },\n"
	    "        \"versions\": { \"$ref\": \"#/$defs/versions\" },\n"
	    "        \"gpus\": {\n"
	    "          \"type\": \"array\",\n"
	    "          \"minItems\": 0,\n"
	    "          \"maxItems\": %d,\n"
	    "          \"items\": { \"$ref\": \"#/$defs/gpu\" }\n"
	    "        }\n"
	    "      }\n"
	    "    },\n", MONITOR_SCHEMA_ID, MONITOR_SCHEMA_VERSION,
	    MONITOR_SCHEMA_MINOR, MONITOR_TOOL, NVRM_MAX_GPUS);
	fprintf(fp, "    \"header\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_version\", "
	    "\"schema_version_major\", \"schema_version_minor\", \"tool\", "
	    "\"kind\", \"backend\", \"built_for_rm_version\", "
	    "\"running_rm_version\", \"versions\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_version\": { \"const\": \"%s\" },\n"
	    "        \"schema_version_major\": { \"const\": 1 },\n"
	    "        \"schema_version_minor\": { \"const\": %d },\n"
	    "        \"tool\": { \"const\": \"%s\" },\n"
	    "        \"kind\": { \"const\": \"header\" },\n"
	    "        \"backend\": { \"type\": \"string\" },\n"
	    "        \"built_for_rm_version\": { \"type\": \"string\" },\n"
	    "        \"running_rm_version\": { \"$ref\": \"#/$defs/text\" },\n"
	    "        \"versions\": { \"$ref\": \"#/$defs/versions\" }\n"
	    "      }\n"
	    "    },\n", MONITOR_SCHEMA_ID, MONITOR_SCHEMA_VERSION,
	    MONITOR_SCHEMA_MINOR, MONITOR_TOOL);
	fprintf(fp, "    \"sample\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_version\", "
	    "\"schema_version_major\", \"schema_version_minor\", \"tool\", "
	    "\"kind\", \"backend\", \"built_for_rm_version\", "
	    "\"running_rm_version\", \"versions\", \"sequence\", \"gpus\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_version\": { \"const\": \"%s\" },\n"
	    "        \"schema_version_major\": { \"const\": 1 },\n"
	    "        \"schema_version_minor\": { \"const\": %d },\n"
	    "        \"tool\": { \"const\": \"%s\" },\n"
	    "        \"kind\": { \"const\": \"sample\" },\n"
	    "        \"backend\": { \"type\": \"string\" },\n"
	    "        \"built_for_rm_version\": { \"type\": \"string\" },\n"
	    "        \"running_rm_version\": { \"$ref\": \"#/$defs/text\" },\n"
	    "        \"versions\": { \"$ref\": \"#/$defs/versions\" },\n"
	    "        \"sequence\": { \"type\": \"integer\", \"minimum\": 0 },\n"
	    "        \"gpus\": {\n"
	    "          \"type\": \"array\",\n"
	    "          \"minItems\": 0,\n"
	    "          \"maxItems\": %d,\n"
	    "          \"items\": { \"$ref\": \"#/$defs/gpu\" }\n"
	    "        }\n"
	    "      }\n"
	    "    },\n", MONITOR_SCHEMA_ID, MONITOR_SCHEMA_VERSION,
	    MONITOR_SCHEMA_MINOR, MONITOR_TOOL, NVRM_MAX_GPUS);
}

/* The end and error records, and the close of the schema. */
static void
schema_closing(FILE *fp)
{
	unsigned i;

	fprintf(fp, "    \"end\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_version\", "
	    "\"schema_version_major\", \"schema_version_minor\", \"tool\", "
	    "\"kind\", \"count\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_version\": { \"const\": \"%s\" },\n"
	    "        \"schema_version_major\": { \"const\": 1 },\n"
	    "        \"schema_version_minor\": { \"const\": %d },\n"
	    "        \"tool\": { \"const\": \"%s\" },\n"
	    "        \"kind\": { \"const\": \"end\" },\n"
	    "        \"count\": { \"type\": \"integer\", \"minimum\": 0 }\n"
	    "      }\n"
	    "    },\n", MONITOR_SCHEMA_ID, MONITOR_SCHEMA_VERSION,
	    MONITOR_SCHEMA_MINOR, MONITOR_TOOL);
	fprintf(fp, "    \"error\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_version\", "
	    "\"schema_version_major\", \"schema_version_minor\", \"tool\", "
	    "\"kind\", \"error\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_version\": { \"const\": \"%s\" },\n"
	    "        \"schema_version_major\": { \"const\": 1 },\n"
	    "        \"schema_version_minor\": { \"const\": %d },\n"
	    "        \"tool\": { \"const\": \"%s\" },\n"
	    "        \"kind\": { \"const\": \"error\" },\n"
	    "        \"error\": {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"code\", \"message\"],\n"
	    "          \"properties\": {\n"
	    "            \"code\": { \"enum\": [", MONITOR_SCHEMA_ID,
	    MONITOR_SCHEMA_VERSION, MONITOR_SCHEMA_MINOR, MONITOR_TOOL);
	for (i = 1; i < NVRM_E__COUNT; i++)
		fprintf(fp, "%s\"%s\"", i != 1 ? ", " : "", nvrm_error_id(i));
	fputs("] },\n"
	    "            \"message\": { \"type\": \"string\" }\n"
	    "          }\n"
	    "        }\n"
	    "      }\n"
	    "    }\n"
	    "  }\n"
	    "}\n", fp);
}

int
nvrm_monitor_json_schema(FILE *fp)
{
	unsigned i;

	schema_prelude(fp);
	schema_u64(fp);
	fputs("    \"text\": {\n"
	    "      \"oneOf\": [\n"
	    "        {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"available\", \"value\", \"source\"],\n"
	    "          \"properties\": {\n"
	    "            \"available\": { \"const\": true },\n"
	    "            \"value\": { \"type\": \"string\" },\n"
	    "            \"source\": { \"$ref\": \"#/$defs/source\" }\n"
	    "          }\n"
	    "        },\n"
	    "        { \"$ref\": \"#/$defs/unavailable\" }\n"
	    "      ]\n"
	    "    },\n", fp);
	for (i = 0; i < nvrm_monitor_ngroups; i++)
		schema_group(fp, nvrm_monitor_group_names[i]);
	schema_process(fp);
	schema_gpu(fp);
	schema_documents(fp);
	schema_closing(fp);
	if (fflush(fp) != 0 || (ferror)(fp))
		return (-1);
	return (0);
}
