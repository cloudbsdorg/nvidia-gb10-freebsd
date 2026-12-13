/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptxas_report.c - what ptxas says besides the cubin: the usage, the
 * version (the third line is the de-facto interface build systems parse),
 * the resource lines of -v, and the JSONL trace CUDA_NATIVE_TRACE names.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "cntool.h"
#include "ptxas.h"

#define TRACE_ENV "CUDA_NATIVE_TRACE"
/* The version of the record of the trace (nvptxas-trace-2). */
#define TRACE_SCHEMA 2
/* The product name of ptxas, which has its own: nvcc names itself otherwise. */
#define PRODUCT "BSD Native CUDA PTX assembler"

/* Time: O(1).  Space: O(1). */
void
ptxas_usage(FILE *stream)
{
	fprintf(stream, "usage: %s [-m64] [-O0|-O1|-O2|-O3] [-g] [-lineinfo]\n",
	    ptxas_name);
	fprintf(stream, "       %s [--dont-merge-basicblocks] "
	    "[--return-at-end] [-v]\n", ptxas_name);
	fprintf(stream, "       %s [-maxrregcount N] [--warn-on-spills] "
	    "[--ptx-only-on-refusal]\n", ptxas_name);
	fprintf(stream, "       %s --gpu-name ARCH [--output-file FILE] "
	    "[--] INPUT.ptx\n", ptxas_name);
	fprintf(stream, "       %s --version [--json]\n", ptxas_name);
	fprintf(stream, "       %s -h|--help\n", ptxas_name);
}

/* Time: O(1).  Space: O(1). */
void
ptxas_print_version(int json)
{
	if (json) {
		printf("{\"tool\":\"nvptxas\",\"system\":\"BSD\","
		    "\"product\":\"" PRODUCT "\",\"version\":\"%s\","
		    "\"version_major\":%d,\"version_minor\":%d,"
		    "\"version_patch\":%d,\"cuda_version\":\"%d.%d.%d\","
		    "\"cuda_major\":%d,\"cuda_minor\":%d,\"cuda_patch\":%d,"
		    "\"cubin_format\":%u}\n",
		    PTXAS_VERSION_TEXT, PTXAS_VERSION_MAJOR,
		    PTXAS_VERSION_MINOR, PTXAS_VERSION_PATCH,
		    PTXAS_CUDA_MAJOR, PTXAS_CUDA_MINOR, PTXAS_CUDA_BUILD,
		    PTXAS_CUDA_MAJOR, PTXAS_CUDA_MINOR, PTXAS_CUDA_BUILD,
		    CNCUBIN_FORMAT_VERSION);
		return;
	}
	printf(PRODUCT " %s\n", PTXAS_VERSION_TEXT);
	printf("Cuda compilation tools, release %d.%d, V%d.%d.%d\n",
	    PTXAS_CUDA_MAJOR, PTXAS_CUDA_MINOR, PTXAS_CUDA_MAJOR,
	    PTXAS_CUDA_MINOR, PTXAS_CUDA_BUILD);
	printf("Build cuda-native_%s\n", PTXAS_VERSION_TEXT);
}

/* The resource lines of -v, one group per kernel, on the standard error as
 * the manual of the tool they stand for documents.  Time: O(kernels). */
void
ptxas_print_resources(const struct ptxas_options *options,
    const struct cncubin_entry *entries, size_t count)
{
	size_t i;

	for (i = 0; i < count; i++) {
		const struct cncubin_entry *e = &entries[i];

		fprintf(stderr, "ptxas info    : Compiling entry function "
		    "'%s' for '%s'\n", e->name, options->gpu_name);
		fprintf(stderr, "ptxas info    : Function properties for %s\n",
		    e->name);
		fprintf(stderr, "ptxas info    : Used %lu registers, %lu bytes "
		    "smem, %lu bytes lmem\n", e->gprs, e->shared_bytes,
		    e->local_bytes);
	}
}

/* Write a string as the inside of a JSON string.  Time: O(length). */
static void
json_string(FILE *stream, const char *s)
{
	cntool_json_escape(stream, s);
}

/* Time: O(1).  Space: O(1). */
void
ptxas_trace(const struct ptxas_options *options, size_t kernels,
    size_t kernel_code_bytes, int ptx_only)
{
	const char *path = getenv(TRACE_ENV);
	FILE *stream;

	if (path == NULL || *path == '\0')
		return;
	stream = fopen(path, "a");
	if (stream == NULL)
		ptxas_fail(PTXAS_EXIT_FAILED, "cannot append trace: %s", path);
	fprintf(stream, "{\"tool\":\"nvptxas\",\"schema\":%d,\"arch\":",
	    TRACE_SCHEMA);
	json_string(stream, options->gpu_name);
	fputs(",\"input\":", stream);
	json_string(stream, options->input);
	fputs(",\"output\":", stream);
	json_string(stream, options->output);
	fprintf(stream, ",\"kernels\":%zu,\"kernel_code_bytes\":%zu,\"ptx_only\":%s}\n",
	    kernels, kernel_code_bytes, ptx_only ? "true" : "false");
	if (fclose(stream) != 0)
		ptxas_fail(PTXAS_EXIT_FAILED, "cannot append trace: %s", path);
}
