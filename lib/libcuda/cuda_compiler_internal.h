/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of the compiler seam share: the diagnostic of a failure
 * and the size of the buffer the complaints of the helper are read into.
 * The concerns are one file each: cuda_compiler.c (the answer of the
 * helper) and cuda_compiler_process.c (the helper process).
 */
#ifndef CUDA_NATIVE_CUDA_COMPILER_INTERNAL_H_
#define CUDA_NATIVE_CUDA_COMPILER_INTERNAL_H_

#include <stddef.h>
#include <stdio.h>

#include "cuda_internal.h"

/* The size of the buffer the text of a message of the seam is built in:
 * the complaints of the helper and the diagnostics of its answer.  The two
 * are the same size on purpose, so that a diagnostic of the answer is cut
 * like a complaint of the helper. */
#define CUDA_COMPILER_MESSAGE_MAX 4096

/* The versions of the answer of the helper (the first line, NVPTXIMG 1 or
 * NVPTXIMG 2): none read yet, kernels only, kernels with a module data
 * region and the constant data of each entry. */
enum {
	CUDA_ANSWER_NONE = 0,
	CUDA_ANSWER_V1 = 1,
	CUDA_ANSWER_V2 = 2
};
/* The numbers on an entry line: the bytes of code, the registers, the shared
 * and local memory and, from version 2, the constant data. */
enum {
	CUDA_ENTRY_NUMBERS_V1 = 4,
	CUDA_ENTRY_NUMBERS_V2 = 5
};
/* The most registers a thread has (the register file addresses 255). */
#define CUDA_COMPILER_REGISTERS_MAX	255UL
/* The most bytes of shared memory, of local memory, or of a module data
 * region a kernel may name. */
#define CUDA_COMPILER_REGION_MAX_BYTES	(1UL << 30)

/* The answer of the helper, read: the code of the kernels, or the refusal
 * of an answer that does not fit the format, with its result and its
 * diagnostic.  The path names the helper, for the diagnostic that tells
 * which one answered. */
CUresult cuda_compiler_read_answer(const unsigned char *data, size_t len,
    const char *path, cuda_code *code, char *diag, size_t diag_size);

/* One line of the answer, up to its line feed, and its length with the line
 * feed; -1 when the line does not end or does not fit (cuda_compiler.c). */
long cuda_code_line(const unsigned char *data, size_t len, size_t pos,
    char *out, size_t out_size);

/* The numbers of a line, read strictly (cuda_compiler_module.c). */
int cuda_code_fields(const char *line, const char *word, char *name,
    unsigned long *numbers, unsigned n);

/* The module line of a version 2 answer and the var lines after it: the
 * reason they are not good, or null.  pos moves past what was read. */
const char *cuda_code_module_read(cuda_code *code, const char *line,
    const unsigned char *data, size_t len, size_t *pos);

/* Free the variables of the module data region of an answer. */
void cuda_code_module_free(cuda_code *code);

/* Write the diagnostic text of a failure.  The text is cut to the size of
 * the buffer, and a buffer of no size holds no diagnostic. */
static inline void
cuda_compiler_diag_set(char *diag, size_t size, const char *text)
{
	if (diag != NULL && size > 0)
		snprintf(diag, size, "%s", text);
}

#endif
