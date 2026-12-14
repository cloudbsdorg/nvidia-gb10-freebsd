/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The compiler seam: PTX text in, the code of the GPU out.
 *
 * The compiler is a helper program, not code linked into libcuda.  The PTX
 * front end (libnvptx), its NIR builder and NAK live in our Mesa fork
 * (src/nouveau/compiler) and are built there with meson, against Mesa's own
 * util library; linking them into a BSD make library would drag the whole of
 * Mesa's build into libcuda.  The helper is the thin program of the fork
 * that reads PTX on its standard input, runs PTX -> NIR -> NAK, and writes
 * the answer below on its standard output.  libcuda starts it per module.
 *
 * The helper is found at CUDA_NATIVE_PTX_COMPILER, or at
 * /usr/local/libexec/cuda-native/nvptx-compile.  It is called as
 *
 *	nvptx-compile --sm <major*10+minor>
 *
 * Its answer is a byte stream:
 *
 *	NVPTXIMG 1\n
 *	entry <name> <code_bytes> <gprs> <shared_bytes> <local_bytes>\n
 *	<code_bytes bytes of code>\n
 *	... one such block per kernel ...
 *	end\n
 *
 * <name> is the kernel's name in the PTX; <code_bytes> the length of the
 * code that follows the line; <gprs> the registers per thread (0 to 255);
 * <shared_bytes> the whole static shared memory of one block, the shared
 * variables of the PTX included; <local_bytes> the local memory of one
 * thread.
 *
 * The helper is also run by ptxas (lib/cuda-native/ptxas), which finds it the
 * same way.  ptxas asks it what it can do with
 *
 *	nvptx-compile --help
 *
 * and looks for the names of the options below in the text the helper writes
 * on its standard output; an option the helper does not name is not passed
 * to it:
 *
 *	--opt <0..3>		the optimisation level
 *	--maxrregcount <N>	the most registers a thread may use (1 to 255)
 *
 * The answer of a helper that ptxas ran is kept in the cubin it writes
 * (nvptxas(5)), and the loader reads it from there with the parser below.
 *
 * This file reads that answer: the format of the helper, the code of every
 * kernel and the refusal of an answer that does not fit the format.  The
 * helper itself is started and spoken to in cuda_compiler_process.c, which
 * also reads its exit status.
 */
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "cuda_compiler_internal.h"
#include "cuda_internal.h"

/* The largest block of code one entry may hold. */
#define COMPILER_ENTRY_MAX_BYTES (16UL * 1024 * 1024)

void
cuda_code_free(cuda_code *code)
{
	unsigned i;

	for (i = 0; i < code->nentries; i++)
		free(code->entries[i].code);
	free(code->entries);
	code->entries = NULL;
	code->nentries = 0;
}

/* Read one line (up to '\n') from data; return its length or -1. */
static long
line_at(const unsigned char *data, size_t len, size_t pos, char *out,
    size_t out_size)
{
	size_t i;

	for (i = pos; i < len; i++)
		if (data[i] == '\n') {
			if (i - pos >= out_size)
				return (-1);
			memcpy(out, data + pos, i - pos);
			out[i - pos] = '\0';
			return ((long)(i - pos) + 1);
		}
	return (-1);
}

const cuda_code_entry *
cuda_code_find(const cuda_code *code, const char *name)
{
	unsigned i;

	for (i = 0; i < code->nentries; i++)
		if (strcmp(code->entries[i].name, name) == 0)
			return (&code->entries[i]);
	return (NULL);
}

/* One entry line of the answer, checked: the name and the numbers. */
typedef struct entry_line {
	char name[CUDA_PTX_NAME_MAX + 1];
	unsigned long bytes, gprs, shared, local;
} entry_line;

static int
entry_line_parse(const char *line, entry_line *e)
{
	if (sscanf(line, "entry %256s %lu %lu %lu %lu", e->name, &e->bytes,
	    &e->gprs, &e->shared, &e->local) != 5)
		return (-1);
	if (strlen(e->name) >= CUDA_PTX_NAME_MAX || e->bytes == 0 ||
	    e->bytes > COMPILER_ENTRY_MAX_BYTES || e->gprs > 255 ||
	    e->shared > (1UL << 30) || e->local > (1UL << 30))
		return (-1);
	return (0);
}

/* Add the entry whose code starts at data. */
static int
code_add(cuda_code *code, const entry_line *e, const unsigned char *data)
{
	cuda_code_entry *grown, *entry;

	if (code->nentries >= CUDA_PTX_MAX_ENTRIES)
		return (-1);
	grown = realloc(code->entries,
	    (size_t)(code->nentries + 1) * sizeof(*grown));
	if (grown == NULL)
		return (-1);
	code->entries = grown;
	entry = &grown[code->nentries];
	memset(entry, 0, sizeof(*entry));
	memcpy(entry->name, e->name, strlen(e->name) + 1);
	entry->code = malloc((size_t)e->bytes);
	if (entry->code == NULL)
		return (-1);
	memcpy(entry->code, data, (size_t)e->bytes);
	entry->code_bytes = (size_t)e->bytes;
	entry->gprs = (unsigned)e->gprs;
	entry->shared_bytes = (unsigned)e->shared;
	entry->local_bytes = (unsigned)e->local;
	code->nentries++;
	return (0);
}

int
cuda_code_parse(const unsigned char *data, size_t len, cuda_code *code,
    char *diag, size_t diag_size)
{
	char line[512];
	size_t pos = 0;
	long n;
	int ended = 0;
	const char *why = NULL;
	entry_line e;

	memset(code, 0, sizeof(*code));
	n = line_at(data, len, pos, line, sizeof(line));
	if (n < 0 || strcmp(line, "NVPTXIMG 1") != 0)
		why = "the compiler's answer does not start with NVPTXIMG 1";
	pos += n > 0 ? (size_t)n : 0;
	while (why == NULL && pos < len) {
		n = line_at(data, len, pos, line, sizeof(line));
		if (n < 0) {
			why = "the compiler's answer ends inside a line";
			break;
		}
		pos += (size_t)n;
		ended = strcmp(line, "end") == 0;
		if (ended)
			break;
		if (entry_line_parse(line, &e) != 0)
			why = "the compiler's answer has a bad entry line";
		else if (e.bytes > len - pos || len - pos - e.bytes < 1 ||
		    data[pos + e.bytes] != '\n')
			why = "the compiler's answer is shorter than its entry "
			    "says";
		else if (code_add(code, &e, data + pos) != 0)
			why = "the compiler's answer has too many kernels or "
			    "no memory is left";
		else
			pos += (size_t)e.bytes + 1;
	}
	if (why == NULL && (!ended || pos != len))
		why = ended ? "the compiler's answer has bytes after its end "
		    "line" : "the compiler's answer has no end line";
	if (why == NULL)
		return (0);
	cuda_compiler_diag_set(diag, diag_size, why);
	cuda_code_free(code);
	return (-1);
}

/* The answer of the helper, read; the contract is on the declaration. */
CUresult
cuda_compiler_read_answer(const unsigned char *data, size_t len,
    const char *path, cuda_code *code, char *diag, size_t diag_size)
{
	char reason[CUDA_COMPILER_MESSAGE_MAX];
	char text[CUDA_COMPILER_MESSAGE_MAX];

	/* The reason of the refusal is read into a buffer of this file, so
	 * that nothing depends on the buffer of the caller. */
	if (cuda_code_parse(data, len, code, reason, sizeof(reason)) == 0)
		return (CUDA_SUCCESS);
	snprintf(text, sizeof(text), "%s (the PTX compiler %s may be "
	    "another version)", reason, path);
	cuda_compiler_diag_set(diag, diag_size, text);
	return (CUDA_ERROR_INVALID_IMAGE);
}
