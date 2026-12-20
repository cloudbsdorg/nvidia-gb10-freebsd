/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_json.c - the JSON document of nvkms-info: the GPUs, the disps, the
 *   connectors, the heads, the EDID, the modes and the versions.
 *
 * The host suite validates the document against the embedded schema.
 */

#include <stdio.h>
#include <string.h>

#include <nvkms/nvkms_json.h>

#include "nvkms_backend.h"

/* The first character that has to be escaped in a JSON string: the control
 * characters below it. */
#define JSON_CONTROL_FIRST	0x20

/* A string in the document: the quotes, the backslash and the control
 * characters are escaped. */
static void
put_string(FILE *fp, const char *s)
{
	const unsigned char *p;

	(void)fputc('"', fp);
	for (p = (const unsigned char *)s; *p != '\0'; p++) {
		switch (*p) {
		case '"':
			(void)fputs("\\\"", fp);
			break;
		case '\\':
			(void)fputs("\\\\", fp);
			break;
		case '\b':
			(void)fputs("\\b", fp);
			break;
		case '\f':
			(void)fputs("\\f", fp);
			break;
		case '\n':
			(void)fputs("\\n", fp);
			break;
		case '\r':
			(void)fputs("\\r", fp);
			break;
		case '\t':
			(void)fputs("\\t", fp);
			break;
		default:
			if (*p < JSON_CONTROL_FIRST)
				(void)fprintf(fp, "\\u%04x", *p);
			else
				(void)fputc(*p, fp);
			break;
		}
	}
	(void)fputc('"', fp);
}

/* A version: the string and its integer parts. */
void
nvkms_json_version(FILE *fp, const nvrm_version *v)
{
	unsigned i;

	(void)fputs("{\"string\": ", fp);
	put_string(fp, v->available ? v->string : "");
	(void)fputs(", \"parts\": [", fp);
	for (i = 0; i < v->nparts; i++)
		(void)fprintf(fp, "%s%u", i != 0 ? ", " : "", v->parts[i]);
	(void)fputs("]}", fp);
}

void
nvkms_json_header(FILE *fp, const nvkms_ctx *ctx)
{
	(void)fputs("{\n", fp);
	(void)fputs("  \"tool\": \"nvkms-info\",\n", fp);
	(void)fputs("  \"schema\": \"nvkms-info/1\",\n", fp);
	(void)fputs("  \"backend\": ", fp);
	put_string(fp, nvkms_backend_name(ctx));
	(void)fputs(",\n", fp);
	(void)fputs("  \"versions\": {\n", fp);
	(void)fputs("    \"library\": ", fp);
	nvkms_json_version(fp, nvkms_library_version());
	(void)fputs(",\n", fp);
	(void)fputs("    \"built_for\": ", fp);
	nvkms_json_version(fp, nvkms_built_for_version());
	(void)fputs(",\n", fp);
	(void)fputs("    \"driver\": ", fp);
	nvkms_json_version(fp, nvkms_driver_version(ctx));
	(void)fputs("\n", fp);
	(void)fputs("  },\n", fp);
	(void)fputs("  \"gpus\": [", fp);
}

void
nvkms_json_gpu(FILE *fp, unsigned index, const nvkms_gpu *gpu, int allocated,
    const char *error)
{
	(void)fprintf(fp, "%s\n    {\n", index != 0 ? "," : "");
	(void)fprintf(fp, "      \"index\": %u,\n", index);
	(void)fprintf(fp, "      \"rm_gpu_id\": %u,\n", gpu->rm_gpu_id);
	(void)fputs("      \"name\": ", fp);
	put_string(fp, gpu->name);
	(void)fputs(",\n", fp);
	(void)fputs("      \"uuid\": ", fp);
	put_string(fp, gpu->uuid);
	(void)fprintf(fp, ",\n      \"allocated\": %s,\n",
	    allocated ? "true" : "false");
	(void)fputs("      \"error\": ", fp);
	put_string(fp, error != NULL ? error : "");
	(void)fputs(",\n      \"disps\": [", fp);
}

void
nvkms_json_edid(FILE *fp, const nvkms_edid *edid)
{
	(void)fputs("              \"edid\": {\n", fp);
	(void)fprintf(fp, "                \"present\": %s,\n",
	    edid->present ? "true" : "false");
	(void)fprintf(fp, "                \"valid\": %s,\n",
	    edid->valid ? "true" : "false");
	(void)fprintf(fp, "                \"size\": %u,\n", edid->size);
	(void)fputs("                \"manufacturer\": ", fp);
	put_string(fp, edid->manufacturer);
	(void)fputs(",\n                \"product\": ", fp);
	put_string(fp, edid->product);
	(void)fprintf(fp, ",\n                \"product_id\": %u,\n",
	    edid->product_id);
	(void)fprintf(fp, "                \"serial\": %u,\n", edid->serial);
	(void)fprintf(fp, "                \"year\": %u,\n", edid->year);
	(void)fprintf(fp, "                \"week\": %u\n", edid->week);
	(void)fputs("              },", fp);
}

void
nvkms_json_preferred_mode(FILE *fp, const nvkms_connector *conn)
{
	nvkms_mode mode;

	(void)fputs("              \"preferred_mode\": ", fp);
	if (nvkms_connector_preferred_mode(conn, &mode) != NVKMS_OK) {
		(void)fputs("null", fp);
		return;
	}
	(void)fputs("{\n", fp);
	(void)fprintf(fp, "                \"width\": %u,\n", mode.width);
	(void)fprintf(fp, "                \"height\": %u,\n", mode.height);
	(void)fprintf(fp, "                \"refresh_hz\": %u,\n",
	    mode.refresh_hz);
	(void)fprintf(fp, "                \"refresh_mhz\": %u,\n",
	    mode.refresh_mhz);
	(void)fputs("                \"name\": ", fp);
	put_string(fp, mode.name);
	(void)fputs("\n              }", fp);
}

static void
put_connector(FILE *fp, unsigned index, const nvkms_connector *conn)
{
	(void)fprintf(fp, "%s\n            {\n", index != 0 ? "," : "");
	(void)fprintf(fp, "              \"index\": %u,\n", index);
	(void)fprintf(fp, "              \"handle\": %u,\n", conn->handle);
	(void)fputs("              \"type\": ", fp);
	put_string(fp, nvkms_connector_type_name(conn->type));
	(void)fputs(",\n              \"signal_format\": ", fp);
	put_string(fp, nvkms_signal_format_name(conn->signal_format));
	(void)fprintf(fp, ",\n              \"connected\": %s,\n",
	    conn->connected ? "true" : "false");
	(void)fprintf(fp, "              \"dpy_id\": %u,\n", conn->dpy_id);
	nvkms_json_edid(fp, &conn->edid);
	nvkms_json_preferred_mode(fp, conn);
	(void)fprintf(fp, ",\n              \"mode_count\": %u\n", conn->nmode);
	(void)fputs("            }", fp);
}

static void
put_head(FILE *fp, unsigned index, const nvkms_head *head)
{
	(void)fprintf(fp, "%s\n            {\n", index != 0 ? "," : "");
	(void)fprintf(fp, "              \"index\": %u,\n", head->index);
	(void)fprintf(fp, "              \"dpy_id\": %u,\n", head->dpy_id);
	(void)fprintf(fp, "              \"connector\": %u\n", head->connector);
	(void)fputs("            }", fp);
}

void
nvkms_json_disp(FILE *fp, unsigned index, const nvkms_disp *disp)
{
	unsigned c, h;

	(void)fprintf(fp, "%s\n        {\n", index != 0 ? "," : "");
	(void)fprintf(fp, "          \"index\": %u,\n", index);
	(void)fprintf(fp, "          \"handle\": %u,\n", disp->handle);
	(void)fputs("          \"gpu_string\": ", fp);
	put_string(fp, disp->gpu_string);
	(void)fputs(",\n          \"connectors\": [", fp);
	for (c = 0; c < disp->nconn; c++)
		put_connector(fp, c, &disp->conn[c]);
	(void)fputs("\n          ],\n          \"heads\": [", fp);
	for (h = 0; h < disp->nhead; h++)
		put_head(fp, h, &disp->head[h]);
	(void)fputs("\n          ]\n        }", fp);
}

void
nvkms_json_gpu_end(FILE *fp)
{
	(void)fputs("\n      ]\n    }", fp);
}

void
nvkms_json_end(FILE *fp)
{
	(void)fputs("\n  ]\n}\n", fp);
}

void
nvkms_json_error(FILE *fp, int err, const char *msg)
{
	(void)fputs("{\"kind\": \"error\", \"error\": ", fp);
	put_string(fp, nvkms_error_id(err));
	(void)fputs(", \"message\": ", fp);
	put_string(fp, msg != NULL ? msg : "");
	(void)fputs("}\n", fp);
}
