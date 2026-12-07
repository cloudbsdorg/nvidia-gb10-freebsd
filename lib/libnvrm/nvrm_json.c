/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_json.c - the JSON output of nvrm-info (schema nvrm-info/2): the schema
 * version and the emitter.  The emitter walks nvrm_fields[]; the schema
 * generator (nvrm_json_schema.c) walks the same table, so a field added to the
 * table appears in both or in neither: a change to the shape of a record here
 * is a change to the schema there.  Every function returns 0, or -1 when the
 * stream failed (EPIPE included); output is one compact line per call,
 * flushed.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_json_priv.h"

static nvrm_version schema_version;
static pthread_once_t schema_once = PTHREAD_ONCE_INIT;

static void
init_schema_version(void)
{
	(void)nvrm_version_parse(SCHEMA_VERSION, 10, &schema_version);
}

const nvrm_version *
nvrm_schema_version(void)
{
	pthread_once(&schema_once, init_schema_version);
	return (&schema_version);
}

/* ---- emitter ----------------------------------------------------------- */

/*
 * The writers below are shared with the monitor's emitter
 * (nvrm_monitor_json.c):
 * one shape for a value, one shape for a version, one shape for a string.
 */
void
nvrm_json_put_str(FILE *fp, const char *s)
{
	const unsigned char *p;

	fputc('"', fp);
	for (p = (const unsigned char *)s; *p != '\0'; p++) {
		switch (*p) {
		case '"':
			fputs("\\\"", fp);
			break;
		case '\\':
			fputs("\\\\", fp);
			break;
		case '\n':
			fputs("\\n", fp);
			break;
		default:
			if (*p >= 0x80)
				fputs("\\ufffd", fp);	/* not ASCII: say so */
			else if (*p < 0x20 || *p == 0x7f)
				fprintf(fp, "\\u%04x", *p);
			else
				fputc(*p, fp);
		}
	}
	fputc('"', fp);
}

void
nvrm_json_put_unavail(FILE *fp, int reason, int source)
{
	fprintf(fp, "\"available\":false,\"reason_id\":\"%s\","
	    "\"reason\":", nvrm_reason_id(reason));
	nvrm_json_put_str(fp, nvrm_reason_text(reason));
	fprintf(fp, ",\"source\":\"%s\"}", nvrm_source_name(source));
}

void
nvrm_json_put_u64(FILE *fp, const nvrm_u64 *v)
{
	fputc('{', fp);
	if (NVRM_HAVE(*v))
		fprintf(fp, "\"available\":true,\"value\":%ju,"
		    "\"source\":\"%s\"}", (uintmax_t)v->value,
		    nvrm_source_name(v->source));
	else
		nvrm_json_put_unavail(fp, v->reason, v->source);
}

void
nvrm_json_put_strv(FILE *fp, const nvrm_str *v)
{
	fputc('{', fp);
	if (NVRM_HAVE(*v)) {
		fputs("\"available\":true,\"value\":", fp);
		nvrm_json_put_str(fp, v->value);
		fprintf(fp, ",\"source\":\"%s\"}", nvrm_source_name(v->source));
	} else
		nvrm_json_put_unavail(fp, v->reason, v->source);
}

void
nvrm_json_put_version(FILE *fp, const nvrm_version *v, int source)
{
	unsigned i;
	int reason;

	fputc('{', fp);
	if (v->available) {
		fputs("\"available\":true,\"string\":", fp);
		nvrm_json_put_str(fp, v->string);
		fprintf(fp, ",\"major\":%ju,\"minor\":%ju,\"patch\":%ju,"
		    "\"parts\":[", (uintmax_t)v->parts[0],
		    (uintmax_t)v->parts[1], (uintmax_t)v->parts[2]);
		for (i = 0; i < v->nparts; i++)
			fprintf(fp, "%s%ju", i != 0 ? "," : "",
			    (uintmax_t)v->parts[i]);
		fputc(']', fp);
		if (v->suffix[0] != '\0') {
			fputs(",\"suffix\":", fp);
			nvrm_json_put_str(fp, v->suffix);
		}
	} else {
		reason = nvrm_reason_from_id(v->reason);
		if (reason < 0) {
#ifdef NVRM_FAULT_INJECT
			abort();	/* a stored id must name a table row */
#else
			reason = NVRM_R_VERSION_UNPARSED;
#endif
		}
		fputs("\"available\":false,\"string\":", fp);
		nvrm_json_put_str(fp, v->string);
		fprintf(fp, ",\"reason_id\":\"%s\",\"reason\":",
		    nvrm_reason_id(reason));
		nvrm_json_put_str(fp, nvrm_reason_text(reason));
	}
	fprintf(fp, ",\"source\":\"%s\"}", nvrm_source_name(source));
}

static void
put_list(FILE *fp, const nvrm_list *v)
{
	uint32_t i;

	fputc('{', fp);
	if (NVRM_HAVE(*v)) {
		fputs("\"available\":true,\"value\":[", fp);
		for (i = 0; i < v->count; i++)
			fprintf(fp, "%s%ju", i != 0 ? "," : "",
			    (uintmax_t)v->value[i]);
		fprintf(fp, "],\"source\":\"%s\"}",
		    nvrm_source_name(v->source));
	} else
		nvrm_json_put_unavail(fp, v->reason, v->source);
}

static void
put_device(FILE *fp, const nvrm_device *dev, const nvrm_field *tab, unsigned n)
{
	const nvrm_device_info *info = &dev->info;
	const char *base = (const char *)info;
	unsigned g, i, k;

	fprintf(fp, "{\"index\":%u", dev->index);
	for (g = 0; g < nvrm_ngroups; g++) {
		fprintf(fp, ",\"%s\":{", nvrm_group_names[g]);
		for (i = 0, k = 0; i < n; i++) {
			const nvrm_field *f = &tab[i];

			if (strcmp(f->group, nvrm_group_names[g]) != 0)
				continue;
			fprintf(fp, "%s\"%s\":", k++ != 0 ? "," : "", f->name);
			if (f->kind == NVRM_K_U64)
				nvrm_json_put_u64(fp,
				    (const nvrm_u64 *)(base + f->offset));
			else if (f->kind == NVRM_K_STR)
				nvrm_json_put_strv(fp,
				    (const nvrm_str *)(base + f->offset));
			else if (f->kind == NVRM_K_LIST)
				put_list(fp,
				    (const nvrm_list *)(base + f->offset));
			else {
				const nvrm_version_field *v =
				    (const nvrm_version_field *)(base + f->offset);

				nvrm_json_put_version(fp, &v->version,
				    v->source);
			}
		}
		fputc('}', fp);
	}
	fputs(",\"capabilities\":[", fp);
	for (i = 0; i < NVRM_NCAPS_ALL; i++) {
		const nvrm_u64 *c = nvrm_info_cap(info, i);

		fprintf(fp, "%s{\"index\":%u,\"name\":\"%s\",",
		    i != 0 ? "," : "",
		    i, nvrm_cap_name(i));
		if (NVRM_HAVE(*c))
			fprintf(fp, "\"available\":true,\"value\":%s,"
			    "\"source\":\"%s\"}", c->value ? "true" : "false",
			    nvrm_source_name(c->source));
		else
			nvrm_json_put_unavail(fp, c->reason, c->source);
	}
	fputs("],\"decorators\":[", fp);
	for (i = 0; i < info->ndecorators; i++) {
		if (i != 0)
			fputc(',', fp);
		nvrm_json_put_str(fp, info->decorators[i]);
	}
	fputs("]}", fp);
}

static int
finish(FILE *fp)
{
	fputc('\n', fp);
	if (fflush(fp) != 0 || (ferror)(fp))
		return (-1);
	return (0);
}

void
nvrm_json_put_versions(const nvrm_ctx *ctx, FILE *fp)
{
	fputs(",\"versions\":{\"driver\":", fp);
	nvrm_json_put_version(fp, nvrm_driver_version(ctx), NVRM_S_OS);
	fputs(",\"rm_api\":", fp);
	nvrm_json_put_version(fp, nvrm_rm_api_version(ctx), NVRM_S_RM);
	fputs(",\"built_for\":", fp);
	nvrm_json_put_version(fp, nvrm_built_for_version(), NVRM_S_DERIVED);
	fputs(",\"library\":", fp);
	nvrm_json_put_version(fp, nvrm_library_version(), NVRM_S_DERIVED);
	fputs(",\"library_symbols\":", fp);
	nvrm_json_put_version(fp, nvrm_symbol_version(), NVRM_S_DERIVED);
	fputs(",\"schema\":", fp);
	nvrm_json_put_version(fp, nvrm_schema_version(), NVRM_S_DERIVED);
	fputc('}', fp);
}

static void
put_head(const nvrm_ctx *ctx, FILE *fp, const char *kind)
{
	fprintf(fp, "{\"schema\":\"%s\",\"schema_minor\":%d,\"kind\":\"%s\","
	    "\"backend\":\"%s\",\"built_for_rm_version\":\"%s\","
	    "\"running_rm_version\":", SCHEMA_ID, SCHEMA_MINOR, kind,
	    nvrm_backend_name(ctx), NVRM_RM_VERSION);
	nvrm_json_put_strv(fp, nvrm_rm_running_version(ctx));
	nvrm_json_put_versions(ctx, fp);
}

int
nvrm_json_document(const nvrm_ctx *ctx, FILE *fp)
{
	unsigned i;

	put_head(ctx, fp, "document");
	fputs(",\"devices\":[", fp);
	for (i = 0; i < ctx->ndev; i++) {
		if (i != 0)
			fputc(',', fp);
		put_device(fp, &ctx->dev[i], nvrm_fields, nvrm_nfields);
	}
	fputs("]}", fp);
	return (finish(fp));
}

int
nvrm_json_header(const nvrm_ctx *ctx, FILE *fp)
{
	put_head(ctx, fp, "header");
	fputc('}', fp);
	return (finish(fp));
}

int
nvrm_json_device(const nvrm_device *dev, FILE *fp)
{
	fprintf(fp, "{\"schema\":\"%s\",\"schema_minor\":%d,"
	    "\"kind\":\"device\",\"device\":", SCHEMA_ID, SCHEMA_MINOR);
	put_device(fp, dev, nvrm_fields, nvrm_nfields);
	fputc('}', fp);
	return (finish(fp));
}

int
nvrm_json_device_fields(const nvrm_device *dev, FILE *fp, const nvrm_field *tab,
    unsigned n)
{
	put_device(fp, dev, tab, n);
	return (finish(fp));
}

int
nvrm_json_end(unsigned count, FILE *fp)
{
	fprintf(fp, "{\"schema\":\"%s\",\"schema_minor\":%d,\"kind\":\"end\","
	    "\"count\":%u}", SCHEMA_ID, SCHEMA_MINOR, count);
	return (finish(fp));
}

int
nvrm_json_error(const char *code, const char *message, FILE *fp)
{
	fprintf(fp, "{\"schema\":\"%s\",\"schema_minor\":%d,\"kind\":\"error\","
	    "\"error\":{\"code\":", SCHEMA_ID, SCHEMA_MINOR);
	nvrm_json_put_str(fp, code);
	fputs(",\"message\":", fp);
	nvrm_json_put_str(fp, message);
	fputs("}}", fp);
	return (finish(fp));
}
