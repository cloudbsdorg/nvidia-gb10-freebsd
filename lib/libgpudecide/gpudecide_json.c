/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpudecide_json.c - the JSON output of gpu-decide (schema gpu-decision/1).
 *
 * --json prints one document on one line: the header fields, the
 * enumeration, the devices and the exit code.  --jsonl prints a header
 * record, one record per device and an end record, one line each, flushed
 * per line.
 *
 * A version is an object: the string and its parts, or the string and the
 * reason it could not be read.  The "english" field of a device is the
 * bytes of its text line.
 */
#include <sys/cdefs.h>

#include <stdio.h>
#include <string.h>

#include "gpudecide_internal.h"

void
gpudecide_json_str(FILE *fp, const char *s)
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
		case '\r':
			fputs("\\r", fp);
			break;
		case '\t':
			fputs("\\t", fp);
			break;
		default:
			if (*p >= 0x80)
				fputs("\\ufffd", fp);	/* not ASCII */
			else if (*p < 0x20 || *p == 0x7f)
				fprintf(fp, "\\u%04x", *p);
			else
				fputc(*p, fp);
		}
	}
	fputc('"', fp);
}

void
gpudecide_json_ver(FILE *fp, const struct gpudecide_ver *v)
{
	fputc('{', fp);
	if (!v->available) {
		fputs("\"string\":\"\",\"available\":false,\"reason\":", fp);
		gpudecide_json_str(fp, v->reason != NULL ? v->reason :
		    "the version could not be read");
		fputc('}', fp);
		return;
	}
	fputs("\"string\":", fp);
	gpudecide_json_str(fp, v->string);
	fprintf(fp, ",\"major\":%u,\"minor\":%u,\"patch\":%u", (unsigned)v->major,
	    (unsigned)v->minor, (unsigned)v->patch);
	if (v->suffix[0] != '\0') {
		fputs(",\"suffix\":", fp);
		gpudecide_json_str(fp, v->suffix);
	}
	fputc('}', fp);
}

/* The version of a provider's record. */
static void
put_dev_ver(FILE *fp, const struct dev_version *v)
{
	struct gpudecide_ver ver;

	gpudecide_ver_from_dev(&ver, v);
	gpudecide_json_ver(fp, &ver);
}

/* A string, or null when there is none. */
static void
put_opt_str(FILE *fp, const char *s)
{
	if (s == NULL)
		fputs("null", fp);
	else
		gpudecide_json_str(fp, s);
}

static void
put_host(FILE *fp, const struct gpudecide_host *host)
{
	struct gpudecide_ver os;

	gpudecide_ver_parse(&os, host->os_release);
	fputs("{\"arch\":", fp);
	gpudecide_json_str(fp, host->arch);
	fputs(",\"os\":", fp);
	gpudecide_json_str(fp, host->os);
	fputs(",\"os_release\":", fp);
	gpudecide_json_ver(fp, &os);
	fputc('}', fp);
}

static void
put_enumeration(FILE *fp, const struct gpudecide_run *run)
{
	size_t i;

	fputc('[', fp);
	for (i = 0; i < run->ndevices; i++) {
		const struct gpudecide_device *d = &run->devices[i];

		if (i > 0)
			fputc(',', fp);
		fputs("{\"selector\":", fp);
		gpudecide_json_str(fp, d->id.selector);
		fputs(",\"label\":", fp);
		gpudecide_json_str(fp, d->label);
		fprintf(fp, ",\"vendor\":\"0x%04x\",\"device\":\"0x%04x\","
		    "\"subvendor\":\"0x%04x\",\"subdevice\":\"0x%04x\","
		    "\"class\":\"0x%06x\",\"revision\":\"0x%04x\"}",
		    (unsigned)d->id.vendor, (unsigned)d->id.device,
		    (unsigned)d->id.subvendor, (unsigned)d->id.subdevice,
		    (unsigned)d->id.pci_class, (unsigned)d->id.revision);
	}
	fputc(']', fp);
}

static void
put_features(FILE *fp, const struct gpudecide_device *d)
{
	size_t i;

	fputc('[', fp);
	for (i = 0; i < d->nfeatures; i++) {
		const struct dev_feature *f = &d->features[i];

		if (i > 0)
			fputc(',', fp);
		fprintf(fp, "{\"index\":%u,\"name\":", (unsigned)f->index);
		gpudecide_json_str(fp, f->name != NULL ? f->name : "unknown");
		fprintf(fp, ",\"available\":%s",
		    f->available ? "true" : "false");
		if (!f->available) {
			fputs(",\"reason\":", fp);
			gpudecide_json_str(fp, f->reason != NULL ? f->reason :
			    "the feature could not be determined");
		}
		if (f->value != NULL) {
			fputs(",\"value\":", fp);
			gpudecide_json_str(fp, f->value);
		}
		fputc('}', fp);
	}
	fputc(']', fp);
}

static void
put_firmware(FILE *fp, const struct gpudecide_device *d)
{
	size_t i, j;

	fputc('[', fp);
	for (i = 0; i < d->nfirmware; i++) {
		const struct dev_firmware *f = &d->firmware[i];

		if (i > 0)
			fputc(',', fp);
		fputs("{\"image\":", fp);
		gpudecide_json_str(fp, f->image != NULL ? f->image : "unknown");
		fputs(",\"archs\":[", fp);
		for (j = 0; j < f->narchs; j++) {
			if (j > 0)
				fputc(',', fp);
			gpudecide_json_str(fp, f->archs[j] != NULL ?
			    f->archs[j] : "unknown");
		}
		fputs("]}", fp);
	}
	fputc(']', fp);
}

static void
put_device(FILE *fp, const struct gpudecide_device *d)
{
	size_t i;

	fputs("{\"label\":", fp);
	gpudecide_json_str(fp, d->label);
	fputs(",\"selector\":", fp);
	gpudecide_json_str(fp, d->id.selector);
	fputs(",\"decision\":", fp);
	gpudecide_json_str(fp, d->decision);
	fputs(",\"provider\":", fp);
	put_opt_str(fp, d->provider);
	fputs(",\"family\":", fp);
	put_opt_str(fp, d->family);
	fputs(",\"generation\":", fp);
	put_opt_str(fp, d->generation);
	fprintf(fp, ",\"generation_rank\":%d", d->generation_rank);
	fputs(",\"backend\":", fp);
	put_opt_str(fp, d->backend);
	fputs(",\"record_version\":", fp);
	put_dev_ver(fp, &d->record_version);
	fputs(",\"warnings\":[", fp);
	for (i = 0; i < d->nwarnings; i++) {
		if (i > 0)
			fputc(',', fp);
		gpudecide_json_str(fp, d->warnings[i]);
	}
	fputs("],\"english\":", fp);
	gpudecide_json_str(fp, d->english);
	fputs(",\"reason\":", fp);
	if (d->reason_code[0] != '\0') {
		fputs("{\"code\":", fp);
		gpudecide_json_str(fp, d->reason_code);
		fputs(",\"text\":", fp);
		gpudecide_json_str(fp, d->reason);
		fputc('}', fp);
	} else {
		fputs("null", fp);
	}
	fputs(",\"next\":", fp);
	if (d->next[0] != '\0')
		gpudecide_json_str(fp, d->next);
	else
		fputs("null", fp);
	fputs(",\"firmware\":", fp);
	put_firmware(fp, d);
	fputs(",\"driver\":[],\"features\":", fp);
	put_features(fp, d);
	fputc('}', fp);
}

static void
put_schema_version(FILE *fp)
{
	struct gpudecide_ver v;

	gpudecide_ver_parse(&v, GPUDECIDE_SCHEMA_VERSION);
	gpudecide_json_ver(fp, &v);
}

int
gpudecide_write_json(const struct gpudecide_run *run, FILE *fp)
{
	size_t i;

	fputs("{\"schema_version\":", fp);
	put_schema_version(fp);
	fputs(",\"tool\":\"gpu-decide\",\"host\":", fp);
	put_host(fp, &run->host);
	fputs(",\"enumeration\":", fp);
	put_enumeration(fp, run);
	fputs(",\"devices\":[", fp);
	for (i = 0; i < run->ndevices; i++) {
		if (i > 0)
			fputc(',', fp);
		put_device(fp, &run->devices[i]);
	}
	fprintf(fp, "],\"exit\":%d}\n", run->exit_code);
	if (ferror(fp))
		return (-1);
	return (0);
}

int
gpudecide_write_jsonl(const struct gpudecide_run *run, FILE *fp)
{
	size_t i;

	/* the header record */
	fputs("{\"schema_version\":", fp);
	put_schema_version(fp);
	fputs(",\"tool\":\"gpu-decide\",\"host\":", fp);
	put_host(fp, &run->host);
	fputs(",\"enumeration\":", fp);
	put_enumeration(fp, run);
	fputs("}\n", fp);
	if (fflush(fp) != 0)
		return (-1);

	/* one record per device */
	for (i = 0; i < run->ndevices; i++) {
		put_device(fp, &run->devices[i]);
		fputc('\n', fp);
		if (fflush(fp) != 0)
			return (-1);
	}

	/* the end record */
	fprintf(fp, "{\"exit\":%d}\n", run->exit_code);
	if (fflush(fp) != 0)
		return (-1);
	if (ferror(fp))
		return (-1);
	return (0);
}
