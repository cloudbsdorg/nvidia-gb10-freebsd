/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_verbose.c - what nvcc -v prints.  The lines starting "#$ " are the
 * record the build systems read (CMake's CMakeNVCCParseImplicitInfo and
 * CMakeCUDAFindToolkit): the toolkit root, the libdevice directory, PATH,
 * INCLUDES=, SYSTEM_INCLUDES=, LIBRARIES= and one "-arch compute_NN" line
 * per architecture.  The commands nvcc runs follow, each after "#$ ".
 */

#include <stdlib.h>
#include <string.h>

#include "nvcc.h"

#define RECORD_PREFIX "#$ "

/* One "#$ NAME=words" line.  Time: O(words). */
static void
record_words(const char *name, const struct nvcc_strv *words)
{
	printf(RECORD_PREFIX "%s=", name);
	if (words->n != 0)
		fputc(' ', stdout);
	nvcc_words_print(stdout, words);
	fputc('\n', stdout);
}

void
nvcc_verbose_command(const struct nvcc_strv *argv)
{
	fputs(RECORD_PREFIX, stdout);
	nvcc_words_print(stdout, argv);
	fputc('\n', stdout);
	fflush(stdout);
}

void
nvcc_verbose_record(const struct nvcc_job *job, const struct nvcc_env *env)
{
	struct nvcc_strv libs = { 0 }, inc = { 0 }, sys = { 0 };
	char text[4300], cccl[4200], arch[16];
	const char *path = getenv("PATH");
	size_t i;

	printf(RECORD_PREFIX "TOP=%s\n", env->sdk);
	printf(RECORD_PREFIX "NVVMIR_LIBRARY_DIR=%s/nvvm/libdevice\n", env->sdk);
	printf(RECORD_PREFIX "PATH=%s/bin%s%s\n", env->sdk,
	    path != NULL && *path != '\0' ? ":" : "", path != NULL ? path : "");
	snprintf(text, sizeof(text), "-L%s/lib64/stubs", env->sdk);
	nvcc_strv_add(&libs, text);
	snprintf(text, sizeof(text), "-L%s/lib64", env->sdk);
	nvcc_strv_add(&libs, text);
	record_words("LIBRARIES", &libs);
	snprintf(text, sizeof(text), "-I%s/include", env->sdk);
	nvcc_strv_add(&inc, text);
	record_words("INCLUDES", &inc);
	if (nvcc_sdk_cccl(env, cccl, sizeof(cccl))) {
		nvcc_strv_add(&sys, "-isystem");
		nvcc_strv_add(&sys, cccl);
	}
	record_words("SYSTEM_INCLUDES", &sys);
	for (i = 0; i < job->archs.ncubin; i++) {
		nvcc_arch_text(job->archs.cubin[i], arch, sizeof(arch));
		printf(RECORD_PREFIX "cuda-native device -arch compute_%s -code sm_%s\n",
		    arch, arch);
	}
	for (i = 0; i < job->archs.nptx; i++) {
		nvcc_arch_text(job->archs.ptx[i], arch, sizeof(arch));
		printf(RECORD_PREFIX "cuda-native device -arch compute_%s -code compute_%s\n",
		    arch, arch);
	}
	fflush(stdout);
	nvcc_strv_free(&libs);
	nvcc_strv_free(&inc);
	nvcc_strv_free(&sys);
}
