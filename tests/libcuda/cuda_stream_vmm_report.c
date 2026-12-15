/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_stream_vmm_report.c - the output of cuda_stream_vmm_probe: one JSON
 * line per step and a last summary line.
 */
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#include "cuda_stream_vmm_probe.h"

struct probe P;

static const char *const status_name[] = { "pass", "fail", "not-run" };

static void
json_str(const char *s)
{
	putchar('"');
	for (; *s != '\0'; s++) {
		unsigned char c = (unsigned char)*s;

		if (c == '"' || c == '\\')
			printf("\\%c", c);
		else if (c < 0x20 || c >= 0x7f)
			printf("\\u%04x", c);
		else
			putchar(c);
	}
	putchar('"');
}

double
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((double)ts.tv_sec * MSEC_PER_SEC +
	    (double)ts.tv_nsec / NSEC_PER_MS);
}

/* One step: counted, and printed now as one JSON line.  ms < 0: no time. */
int
step(const char *kernel, const char *name, enum status st, double ms,
    const char *fmt, ...)
{
	char detail[DETAIL_MAX];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(detail, sizeof(detail), fmt, ap);
	va_end(ap);
	if (st == ST_PASS)
		P.passed++;
	else if (st == ST_FAIL)
		P.failed++;
	else
		P.not_run++;
	printf("{\"schema_version\":%d,\"kernel\":", SCHEMA_VERSION);
	json_str(kernel);
	fputs(",\"step\":", stdout);
	json_str(name);
	printf(",\"status\":\"%s\",\"detail\":", status_name[st]);
	json_str(detail);
	if (ms >= 0)
		printf(",\"us\":%lld", (long long)(ms * USEC_PER_MS + 0.5));
	puts("}");
	fflush(stdout);
	return (st != ST_FAIL);
}

void
finish(void)
{
	printf("{\"schema_version\":%d,\"summary\":true,\"tool\":\"%s\","
	    "\"version\":{\"string\":\"%d.%d.%d\",\"major\":%d,\"minor\":%d,"
	    "\"patch\":%d},\"passed\":%d,\"failed\":%d,\"not_run\":%d}\n",
	    SCHEMA_VERSION, TOOL_NAME, VERSION_MAJOR, VERSION_MINOR,
	    VERSION_PATCH, VERSION_MAJOR, VERSION_MINOR, VERSION_PATCH,
	    P.passed, P.failed, P.not_run);
}

/* A driver call that failed, as one FAIL record. */
int
cu_fail(const char *kernel, const char *what, CUresult r)
{
	const char *name = NULL, *text = NULL;

	if (cuGetErrorName(r, &name) != CUDA_SUCCESS || name == NULL)
		name = "CUDA_ERROR_UNKNOWN";
	if (cuGetErrorString(r, &text) != CUDA_SUCCESS || text == NULL)
		text = "no text";
	return (FAIL(kernel, what, "%s returned %s (%d): %s", what, name,
	    (int)r, text));
}
