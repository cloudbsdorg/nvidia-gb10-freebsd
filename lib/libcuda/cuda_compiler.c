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
 * A module with data is answered as NVPTXIMG 2: every entry line ends with
 * <const_bytes>, the size of the constant data of the module, whose bytes
 * follow the code and its line feed (and a line feed of their own); the
 * module data region of the .global objects is described before the first
 * entry:
 *
 *	NVPTXIMG 2\n
 *	module <region_bytes> <region_align> <nvars>\n
 *	var <name> <offset> <size> <init_bytes>\n	(nvars of them)
 *	<init_bytes bytes of values>\n		(only when init_bytes is not 0)
 *	entry <name> <code_bytes> <gprs> <shared> <local> <const_bytes>\n
 *	<code_bytes bytes of code>\n
 *	<const_bytes bytes of constant data>\n
 *	... one such block per kernel ...
 *	end\n
 *
 * The module block is present only when the module has .global objects.
 * <region_bytes> is 1 to 1 GiB, <region_align> a power of two up to 4096,
 * <nvars> 1 to 65536; the variables are in order of <offset>, do not
 * overlap and lie inside the region; <init_bytes> is 0 (zeros) or <size>.
 * The constant data is at most 64 KiB.  The numbers are decimal digits and
 * the separators single spaces.  A launch places the region and binds the
 * constant data (cuda_module_build.c, cuda_nvrm_launch.c).  A version this
 * file does not know is refused.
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
/* The most constant data of a module: one constant buffer. */
#define COMPILER_CONST_MAX_BYTES (64UL * 1024)

void
cuda_code_free(cuda_code *code)
{
	unsigned i;

	for (i = 0; i < code->nentries; i++) {
		free(code->entries[i].code);
		free(code->entries[i].const_data);
	}
	free(code->entries);
	code->entries = NULL;
	code->nentries = 0;
	code->version = CUDA_ANSWER_NONE;
	cuda_code_module_free(code);
}

/* Read one line (up to '\n') from data; return its length or -1. */
long
cuda_code_line(const unsigned char *data, size_t len, size_t pos, char *out,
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
	unsigned long bytes, gprs, shared, local, constant;
} entry_line;

static int
entry_line_parse(const char *line, int version, entry_line *e)
{
	unsigned long n[5];

	if (cuda_code_fields(line, "entry", e->name, n,
	    version == CUDA_ANSWER_V2 ? CUDA_ENTRY_NUMBERS_V2 :
	    CUDA_ENTRY_NUMBERS_V1) != 0)
		return (-1);
	e->bytes = n[0];
	e->gprs = n[1];
	e->shared = n[2];
	e->local = n[3];
	e->constant = version == CUDA_ANSWER_V2 ? n[CUDA_ENTRY_NUMBERS_V1] : 0;
	if (e->bytes == 0 || e->bytes > COMPILER_ENTRY_MAX_BYTES ||
	    e->gprs > CUDA_COMPILER_REGISTERS_MAX ||
	    e->shared > CUDA_COMPILER_REGION_MAX_BYTES ||
	    e->local > CUDA_COMPILER_REGION_MAX_BYTES ||
	    e->constant > COMPILER_CONST_MAX_BYTES)
		return (-1);
	return (0);
}

/* Add the entry whose code starts at data, and the constant data that
 * follows the code and its line feed. */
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
	if (e->constant != 0) {
		entry->const_data = malloc((size_t)e->constant);
		if (entry->const_data == NULL) {
			free(entry->code);
			return (-1);
		}
		memcpy(entry->const_data, data + e->bytes + 1,
		    (size_t)e->constant);
		entry->const_bytes = (size_t)e->constant;
	}
	entry->gprs = (unsigned)e->gprs;
	entry->shared_bytes = (unsigned)e->shared;
	entry->local_bytes = (unsigned)e->local;
	code->nentries++;
	return (0);
}

/* The bytes an entry takes after its line: the code, a line feed, and in a
 * version 2 answer the constant data and a line feed. */
static int
entry_fits(const entry_line *e, int version, const unsigned char *data,
    size_t len, size_t pos)
{
	size_t room = len - pos;

	if (e->bytes > room || room - e->bytes < 1 ||
	    data[pos + e->bytes] != '\n')
		return (0);
	if (version != CUDA_ANSWER_V2)
		return (1);
	room -= e->bytes + 1;
	pos += e->bytes + 1;
	return (e->constant <= room && room - e->constant >= 1 &&
	    data[pos + e->constant] == '\n');
}

/* The first line of the answer, and the module block that may follow it in
 * version 2; pos moves past what was read.  NULL, or the reason. */
static const char *
code_head(const unsigned char *data, size_t len, cuda_code *code, size_t *pos)
{
	char line[512];
	long n;

	n = cuda_code_line(data, len, *pos, line, sizeof(line));
	if (n >= 0 && strcmp(line, "NVPTXIMG 1") == 0)
		code->version = CUDA_ANSWER_V1;
	else if (n >= 0 && strcmp(line, "NVPTXIMG 2") == 0)
		code->version = CUDA_ANSWER_V2;
	else
		return ("the compiler's answer does not start with NVPTXIMG 1 "
		    "or NVPTXIMG 2");
	*pos += (size_t)n;
	if (code->version != CUDA_ANSWER_V2 || *pos >= len)
		return (NULL);
	n = cuda_code_line(data, len, *pos, line, sizeof(line));
	if (n < 0 || strncmp(line, "module ", 7) != 0)
		return (NULL);
	*pos += (size_t)n;
	return (cuda_code_module_read(code, line, data, len, pos));
}

/* One entry at pos, added to the answer; pos moves past it.  NULL, or the
 * reason. */
static const char *
code_entry(const unsigned char *data, size_t len, const char *line,
    cuda_code *code, size_t *pos)
{
	entry_line e;

	if (entry_line_parse(line, code->version, &e) != 0)
		return ("the compiler's answer has a bad entry line");
	if (!entry_fits(&e, code->version, data, len, *pos))
		return ("the compiler's answer is shorter than its entry says");
	if (code_add(code, &e, data + *pos) != 0)
		return ("the compiler's answer has too many kernels or no "
		    "memory is left");
	*pos += (size_t)e.bytes + 1 + (code->version == CUDA_ANSWER_V2 ?
	    (size_t)e.constant + 1 : 0);
	return (NULL);
}

int
cuda_code_parse(const unsigned char *data, size_t len, cuda_code *code,
    char *diag, size_t diag_size)
{
	char line[512];
	size_t pos = 0;
	long n;
	int ended = 0;
	const char *why;

	memset(code, 0, sizeof(*code));
	why = code_head(data, len, code, &pos);
	while (why == NULL && pos < len) {
		n = cuda_code_line(data, len, pos, line, sizeof(line));
		if (n < 0) {
			why = "the compiler's answer ends inside a line";
			break;
		}
		pos += (size_t)n;
		ended = strcmp(line, "end") == 0;
		if (ended)
			break;
		why = code_entry(data, len, line, code, &pos);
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
