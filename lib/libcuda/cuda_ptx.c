/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The PTX scan.  libcuda does not compile PTX here: that is the job of the
 * compiler helper (cuda_compiler.c).  What the library itself must know is
 * what the CUDA driver API makes it answer without a compiler: which kernels
 * a module holds, how the parameters of a kernel are laid out in the
 * parameter buffer, which module globals there are and how big they are.
 * The scan reads those from the PTX text, following the PTX ISA (state
 * spaces, the .param declaration, .entry, .maxntid and .reqntid).
 *
 * It is a scan, not a parser: the instructions of a body are skipped (the
 * braces are balanced) and the full syntax check is the compiler's.  What
 * the scan does check, it refuses with the line.
 */
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_ptx_internal.h"

/* Drop what a failed scan built and keep the message. */
static int
scan_failed(cuda_ptx_info *info)
{
	char error[sizeof(info->error)];
	unsigned line = info->line;

	memcpy(error, info->error, sizeof(error));
	cuda_ptx_free(info);
	memcpy(info->error, error, sizeof(error));
	info->line = line;
	return (-1);
}

int
cuda_ptx_scan(const char *text, size_t len, cuda_ptx_info *info)
{
	cuda_ptx_module_state st = { 0, 0, 0 };
	cuda_ptx_scan_state sc;
	cuda_ptx_token t;

	memset(info, 0, sizeof(*info));
	sc.start = sc.p = text;
	sc.end = text + len;
	sc.line = 1;
	sc.info = info;
	sc.module_shared = 0;
	if (text == NULL) {
		cuda_ptx_fail(&sc, 1, "there is no text");
		return (-1);
	}
	for (;;) {
		if (cuda_ptx_next_token(&sc, &t) != 0)
			return (scan_failed(info));
		if (t.punct == -1)
			break;
		if (cuda_ptx_module_directive(&sc, &t, &st) != 0)
			return (scan_failed(info));
	}
	if (cuda_ptx_add_module_shared(&sc) != 0)
		return (scan_failed(info));
	if (!st.have_version)
		cuda_ptx_fail(&sc, 1, "the module has no .version");
	else if (!st.have_target)
		cuda_ptx_fail(&sc, 1, "the module has no .target");
	else
		return (0);
	return (scan_failed(info));
}

void
cuda_ptx_free(cuda_ptx_info *info)
{
	unsigned i;

	for (i = 0; i < info->nentries; i++)
		free(info->entries[i].params);
	free(info->entries);
	for (i = 0; i < info->nglobals; i++)
		free(info->globals[i].initial);
	free(info->globals);
	info->entries = NULL;
	info->globals = NULL;
	info->nentries = 0;
	info->nglobals = 0;
}

/* The driver uploads these bytes. Keep the declaration and line numbers
 * intact for the compiler, which cannot consume initializer expressions. */
void
cuda_ptx_hide_initializers(char *text, const cuda_ptx_info *info)
{
	for (unsigned i = 0; i < info->nglobals; i++) {
		const cuda_ptx_global *g = &info->globals[i];

		/* Only the compiler knows the offsets of constant objects. */
		if (g->is_const)
			continue;
		for (size_t j = g->init_begin; j < g->init_end; j++)
			if (text[j] != '\n')
				text[j] = ' ';
	}
}
