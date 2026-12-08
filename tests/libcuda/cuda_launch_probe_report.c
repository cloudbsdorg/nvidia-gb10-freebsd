/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_launch_probe_report.c - the records of the steps and the summary.
 *
 * One record per step of one kernel: the text form ("PASS kernel step:
 * detail"), the jsonl form (one record per line) and the json document
 * (every record and the counts).  The clock that measures the steps is
 * here too, because the time of a step is part of its record.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cuda_launch_probe_internal.h"

static void
json_str(FILE *f, const char *s)
{
	fputc('"', f);
	for (; *s != '\0'; s++) {
		unsigned char c = (unsigned char)*s;

		if (c == '"' || c == '\\')
			fprintf(f, "\\%c", c);
		else if (c < 0x20 || c >= 0x7f)
			fprintf(f, "\\u%04x", c);
		else
			fputc(c, f);
	}
	fputc('"', f);
}

static void
json_record(FILE *f, const struct record *r)
{
	fprintf(f, "{\"schema_version\":%d,\"kernel\":", SCHEMA_VERSION);
	json_str(f, r->kernel);
	fputs(",\"step\":", f);
	json_str(f, r->step);
	fputs(",\"status\":", f);
	json_str(f, r->status);
	fputs(",\"detail\":", f);
	json_str(f, r->detail);
	if (r->ms >= 0)
		fprintf(f, ",\"us\":%lld", (long long)(r->ms * 1000.0 + 0.5));
	fputc('}', f);
}

/* One step of one kernel: kept for the end, printed now in text and jsonl. */
int
step(const char *kernel, const char *name, const char *status, double ms,
    const char *fmt, ...)
{
	struct record *r;
	va_list ap;

	if (P.nrec == MAX_RECORDS)
		return (0);
	r = &P.rec[P.nrec++];
	snprintf(r->kernel, sizeof(r->kernel), "%s", kernel);
	snprintf(r->step, sizeof(r->step), "%s", name);
	snprintf(r->status, sizeof(r->status), "%s", status);
	r->ms = ms;
	va_start(ap, fmt);
	vsnprintf(r->detail, sizeof(r->detail), fmt, ap);
	va_end(ap);
	if (strcmp(status, "fail") == 0)
		P.nfail++;
	else if (strcmp(status, "not-run") == 0)
		P.nnotrun++;
	if (P.jsonl) {
		json_record(stdout, r);
		fputc('\n', stdout);
	} else if (!P.json) {
		printf("%s %s %s: %s", strcmp(status, "pass") == 0 ? "PASS" :
		    strcmp(status, "fail") == 0 ? "FAIL" : "NOTRUN",
		    kernel, name, r->detail);
		if (ms >= 0)
			printf(" (%.3f ms)", ms);
		fputc('\n', stdout);
	}
	return (strcmp(status, "fail") != 0);
}

void
finish(void)
{
	int i;

	if (P.json) {
		printf("{\"schema_version\":%d,\"tool\":\"cuda-launch-probe\","
		    "\"version\":{\"string\":\"%d.%d.%d\",\"major\":%d,"
		    "\"minor\":%d,\"patch\":%d},\"sm\":%u,\"elements\":%u,"
		    "\"compiler\":", SCHEMA_VERSION, VERSION_MAJOR,
		    VERSION_MINOR, VERSION_PATCH, VERSION_MAJOR, VERSION_MINOR,
		    VERSION_PATCH, P.sm, P.count);
		json_str(stdout, P.compiler != NULL ? P.compiler : "");
		printf(",\"device\":");
		json_str(stdout, P.gpu);
		printf(",\"passed\":%d,\"failed\":%d,\"not_run\":%d,\"records\":[",
		    P.nrec - P.nfail - P.nnotrun, P.nfail, P.nnotrun);
		for (i = 0; i < P.nrec; i++) {
			if (i > 0)
				fputc(',', stdout);
			json_record(stdout, &P.rec[i]);
		}
		printf("]}\n");
	} else if (P.jsonl) {
		printf("{\"schema_version\":%d,\"summary\":true,"
		    "\"tool\":\"cuda-launch-probe\",\"version\":{\"string\":"
		    "\"%d.%d.%d\",\"major\":%d,\"minor\":%d,\"patch\":%d},"
		    "\"passed\":%d,\"failed\":%d,\"not_run\":%d}\n",
		    SCHEMA_VERSION, VERSION_MAJOR, VERSION_MINOR, VERSION_PATCH,
		    VERSION_MAJOR, VERSION_MINOR, VERSION_PATCH,
		    P.nrec - P.nfail - P.nnotrun, P.nfail, P.nnotrun);
	} else {
		printf("SUMMARY: %d passed, %d failed, %d not run (device %s)\n",
		    P.nrec - P.nfail - P.nnotrun, P.nfail, P.nnotrun,
		    P.gpu[0] != '\0' ? P.gpu : "none");
	}
}

/* The clock of the steps, in milliseconds. */
double
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6);
}
