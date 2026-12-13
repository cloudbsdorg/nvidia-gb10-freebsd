/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The trace of the registration and launch calls of the runtime: one JSON
 * object per event, in the shape of the schema cuda-native-stub-trace-1.
 * CUDA_NATIVE_STUB_TRACE is 1 for standard error or the path of a file the
 * lines are appended to; the name is the one the trace has always had, from
 * the link-only runtime this runtime replaced.  A set-id program never reads
 * the variable.  A file that cannot be opened is said once, with what it
 * costs and what to do, and the trace is off.
 */
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cudart_internal.h"

#define CUDART_TRACE_VARIABLE "CUDA_NATIVE_STUB_TRACE"
/* The value that means standard error. */
#define CUDART_TRACE_STDERR "1"

static atomic_int open_failed;

static FILE *
trace_open(void)
{
	const char *value;
	FILE *stream;

	/* A path that could not be opened turned the trace off for good. */
	if (atomic_load_explicit(&open_failed, memory_order_relaxed) != 0)
		return (NULL);
	if (issetugid())
		return (NULL);
	value = getenv(CUDART_TRACE_VARIABLE);
	if (value == NULL || *value == '\0')
		return (NULL);
	if (strcmp(value, CUDART_TRACE_STDERR) == 0) {
		flockfile(stderr);
		return (stderr);
	}
	stream = fopen(value, "a");
	if (stream == NULL) {
		int error = errno;

		if (atomic_exchange_explicit(&open_failed, 1,
		    memory_order_relaxed) == 0)
			fprintf(stderr, "libcudart: cannot open trace file "
			    "%s: %s; tracing is disabled; set "
			    CUDART_TRACE_VARIABLE " to a writable path or "
			    "unset it\n", value, strerror(error));
		return (NULL);
	}
	flockfile(stream);
	return (stream);
}

/* The stream is locked from the first piece of a line to its end, so two
 * threads never interleave their lines. */
static void
trace_close(FILE *stream)
{
	if (stream == NULL)
		return;
	funlockfile(stream);
	if (stream != stderr)
		fclose(stream);
}

/* The text as the inside of a JSON string.  Time: O(length).  Space: O(1). */
static void
trace_string(FILE *stream, const char *text)
{
	const unsigned char *p = (const unsigned char *)(text != NULL ? text : "");

	fputc('"', stream);
	for (; *p != '\0'; p++) {
		if (*p == '"')
			fputs("\\\"", stream);
		else if (*p == '\\')
			fputs("\\\\", stream);
		else if (*p < 0x20)
			fprintf(stream, "\\u%04x", (unsigned int)*p);
		else
			fputc(*p, stream);
	}
	fputc('"', stream);
}

void
cudart_trace_fatbin(unsigned members)
{
	FILE *stream = trace_open();

	if (stream == NULL)
		return;
	fprintf(stream, "{\"event\":\"register_fatbin\",\"members\":%u}\n",
	    members);
	trace_close(stream);
}

void
cudart_trace_refused(const char *reason)
{
	FILE *stream = trace_open();

	if (stream == NULL)
		return;
	fputs("{\"event\":\"register_fatbin\",\"refused\":true,\"reason\":",
	    stream);
	trace_string(stream, reason);
	fputs("}\n", stream);
	trace_close(stream);
}

void
cudart_trace_function(const char *event, const char *name, int with_handle)
{
	FILE *stream = trace_open();

	if (stream == NULL)
		return;
	fprintf(stream, "{\"event\":\"%s\",", event);
	if (!with_handle)
		fputs("\"handle\":null,", stream);
	fputs("\"name\":", stream);
	trace_string(stream, name);
	fputs("}\n", stream);
	trace_close(stream);
}

void
cudart_trace_handle(const char *event, const void *handle)
{
	FILE *stream = trace_open();

	if (stream == NULL)
		return;
	fprintf(stream, "{\"event\":\"%s\"", event);
	if (handle == NULL)
		fputs(",\"handle\":null", stream);
	fputs("}\n", stream);
	trace_close(stream);
}

void
cudart_trace_launch(int status)
{
	FILE *stream = trace_open();

	if (stream == NULL)
		return;
	fprintf(stream, "{\"event\":\"launch\",\"status\":%d}\n", status);
	trace_close(stream);
}
