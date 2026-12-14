/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda-objdump-cubin.c - list a cuda-native cubin: its header, its two
 * digests and the kernels of its answer with the resources the compiler
 * gave them, or write its PTX or its code to a file.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cncubin.h"
#include "cntool.h"
#include "cuda-objdump-cubin.h"
#include "cuda-objdump-elf.h"

#define SCHEMA_NAME TOOL_NAME "/1"

/* The text listing: the header, the two parts, one line per kernel. */
static void
print_text(const char *path, const struct cncubin_info *info,
    const struct cncubin_entry *entries, size_t count)
{
	size_t i;

	cntool_write_text(stdout, path);
	printf(": cubin, format %u, arch %s, PTX %u.%u, compiler ",
	    CNCUBIN_FORMAT_VERSION, info->arch, info->ptx_major,
	    info->ptx_minor);
	cntool_write_text(stdout, info->compiler);
	printf(", opt-level %u, debug %d, lineinfo %d\n", info->opt_level,
	    info->debug, info->lineinfo);
	printf("ptx size=%zu sha256=%s\n", info->ptx_bytes, info->ptx_sha256);
	printf("code size=%zu sha256=%s kernels=%zu%s\n", info->code_bytes,
	    info->code_sha256, count, info->code_bytes == 0 ?
	    " (PTX only: the loader compiles it)" : "");
	for (i = 0; i < count; i++) {
		printf("[%zu] entry ", i);
		cntool_write_text(stdout, entries[i].name);
		printf(" code=%lu registers=%lu smem=%lu lmem=%lu\n",
		    entries[i].code_bytes, entries[i].gprs,
		    entries[i].shared_bytes, entries[i].local_bytes);
	}
}

/* The fields of the header, as the members of one JSON object. */
static void
json_fields(FILE *stream, const struct cncubin_info *info)
{
	fprintf(stream, "\"cubin_format\":%u,\"arch\":\"%s\",\"sm\":%u,"
	    "\"ptx_version\":\"%u.%u\",\"ptx_major\":%u,\"ptx_minor\":%u,"
	    "\"compiler\":", CNCUBIN_FORMAT_VERSION, info->arch, info->sm,
	    info->ptx_major, info->ptx_minor, info->ptx_major,
	    info->ptx_minor);
	cntool_json_escape(stream, info->compiler);
	fprintf(stream, ",\"opt_level\":%u,\"debug\":%s,\"lineinfo\":%s,"
	    "\"ptx_size\":%zu,\"ptx_sha256\":\"%s\",\"code_size\":%zu,"
	    "\"code_sha256\":\"%s\"", info->opt_level,
	    info->debug ? "true" : "false", info->lineinfo ? "true" : "false",
	    info->ptx_bytes, info->ptx_sha256, info->code_bytes,
	    info->code_sha256);
}

static void
json_kernel(FILE *stream, const struct cncubin_entry *e, size_t index,
    int with_schema)
{
	fputc('{', stream);
	if (with_schema)
		fprintf(stream, "\"schema\":\"%s\",", SCHEMA_NAME);
	fprintf(stream, "\"index\":%zu,\"name\":", index);
	cntool_json_escape(stream, e->name);
	fprintf(stream, ",\"code_bytes\":%lu,\"registers\":%lu,"
	    "\"shared_bytes\":%lu,\"local_bytes\":%lu}", e->code_bytes,
	    e->gprs, e->shared_bytes, e->local_bytes);
}

/* The head both JSON forms start with. */
static void
json_head(const char *path, const struct cncubin_info *info)
{
	printf("{\"schema\":\"%s\",\"tool\":\"%s\",\"file\":", SCHEMA_NAME,
	    TOOL_NAME);
	cntool_json_escape(stdout, path);
	fputs(",\"source\":\"cubin\",", stdout);
	json_fields(stdout, info);
}

static void
print_json(const char *path, const struct cncubin_info *info,
    const struct cncubin_entry *entries, size_t count)
{
	size_t i;

	json_head(path, info);
	fputs(",\"kernels\":[", stdout);
	for (i = 0; i < count; i++) {
		if (i > 0)
			fputc(',', stdout);
		json_kernel(stdout, &entries[i], i, 0);
	}
	fputs("]}\n", stdout);
}

static void
print_jsonl(const char *path, const struct cncubin_info *info,
    const struct cncubin_entry *entries, size_t count)
{
	size_t i;

	json_head(path, info);
	printf(",\"kernels\":%zu}\n", count);
	for (i = 0; i < count; i++) {
		json_kernel(stdout, &entries[i], i, 1);
		fputc('\n', stdout);
	}
}

/* Write one part of the cubin to a file. */
static void
write_part(const char *out_path, const uint8_t *bytes, size_t size)
{
	FILE *stream = fopen(out_path, "wb");

	if (stream == NULL)
		cntool_fail(TOOL_NAME, 1, "cannot create output: %s", out_path);
	if (size > 0 && fwrite(bytes, 1, size, stream) != size) {
		fclose(stream);
		cntool_fail(TOOL_NAME, 1, "cannot write output: %s", out_path);
	}
	if (fclose(stream) != 0)
		cntool_fail(TOOL_NAME, 1, "cannot write output: %s", out_path);
}

/* Time: O(bytes) for the digests.  Space: O(kernels). */
void
cubin_dump(const char *path, const uint8_t *data, size_t size,
    enum cubin_output mode, enum cubin_part part, const char *extract_path)
{
	struct cncubin_info info;
	struct cncubin_entry *entries = NULL;
	size_t count = 0;
	enum cncubin_error err = cncubin_open(data, size, &info);

	if (err != CNCUBIN_OK)
		cntool_fail(TOOL_NAME, 1, "%s: %s", path, cncubin_strerror(err));
	if (part == CUBIN_PART_PTX) {
		write_part(extract_path, data + info.ptx_offset, info.ptx_bytes);
		return;
	}
	if (part == CUBIN_PART_CODE) {
		if (info.code_bytes == 0)
			cntool_fail(TOOL_NAME, 1, "%s holds no code: it is a "
			    "PTX-only cubin", path);
		write_part(extract_path, data + info.code_offset,
		    info.code_bytes);
		return;
	}
	if (info.code_bytes > 0 &&
	    cncubin_answer_entries(data + info.code_offset, info.code_bytes,
	    &entries, &count) != CNCUBIN_OK)
		cntool_fail(TOOL_NAME, 1, "%s: %s", path,
		    cncubin_strerror(CNCUBIN_E_ANSWER));
	switch (mode) {
	case CUBIN_OUTPUT_TEXT:
		print_text(path, &info, entries, count);
		break;
	case CUBIN_OUTPUT_JSON:
		print_json(path, &info, entries, count);
		break;
	case CUBIN_OUTPUT_JSONL:
		print_jsonl(path, &info, entries, count);
		break;
	}
	free(entries);
}
