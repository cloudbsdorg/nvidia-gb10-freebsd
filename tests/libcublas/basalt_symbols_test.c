/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The way basalt (the LLM runtime) takes the libraries: dlopen of libcublasLt.so.13, then of libcublas.so.13, and a dlsym of exactly 23
 * functions at the first call; one missing and the whole library counts as not there.  The names come from the built libraries, not from
 * their export maps.
 *
 *   basalt_symbols_test LIBCUBLASLT LIBCUBLAS [NAME...]
 *
 * NAME... are more names to resolve from libcublas; the script gives one that does not exist to show that the test sees a missing name.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const cublas_names[] = {
	"cublasCreate_v2", "cublasDestroy_v2", "cublasGetProperty", "cublasSetStream_v2", "cublasSetWorkspace_v2",
	"cublasSetMathMode", "cublasSetPointerMode_v2", "cublasSgemm_v2", "cublasGemmEx", "cublasGemmStridedBatchedEx",
};
static const char *const lt_names[] = {
	"cublasLtCreate", "cublasLtDestroy", "cublasLtMatmul", "cublasLtMatmulAlgoCheck", "cublasLtMatmulAlgoConfigGetAttribute",
	"cublasLtMatmulAlgoGetHeuristic", "cublasLtMatmulDescCreate", "cublasLtMatmulDescSetAttribute",
	"cublasLtMatmulPreferenceCreate", "cublasLtMatmulPreferenceDestroy", "cublasLtMatmulPreferenceSetAttribute",
	"cublasLtMatrixLayoutCreate", "cublasLtMatrixLayoutDestroy",
};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
enum { BASALT_FUNCTIONS = 23 };

static int
resolve(void *handle, const char *library, const char *name)
{
	if (dlsym(handle, name) != NULL)
		return (0);
	printf("not ok - %s does not resolve from %s\n", name, library);
	return (1);
}

int
main(int argc, char **argv)
{
	void *lt, *blas;
	int missing = 0;

	if (argc < 3) {
		fprintf(stderr, "usage: basalt_symbols_test LIBCUBLASLT LIBCUBLAS [NAME...]\n");
		return (2);
	}
	if (COUNT(cublas_names) + COUNT(lt_names) != BASALT_FUNCTIONS) {
		printf("not ok - the list is not the 23 functions of basalt\n");
		return (1);
	}
	lt = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	if (lt == NULL) {
		printf("not ok - dlopen %s: %s\n", argv[1], dlerror());
		return (1);
	}
	blas = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
	if (blas == NULL) {
		printf("not ok - dlopen %s: %s\n", argv[2], dlerror());
		return (1);
	}
	for (size_t i = 0; i < COUNT(lt_names); i++)
		missing += resolve(lt, argv[1], lt_names[i]);
	for (size_t i = 0; i < COUNT(cublas_names); i++)
		missing += resolve(blas, argv[2], cublas_names[i]);
	for (int i = 3; i < argc; i++)
		missing += resolve(blas, argv[2], argv[i]);
	if (missing == 0)
		printf("ok - the %d functions of basalt resolve from the built libraries\n", BASALT_FUNCTIONS);
	return (missing != 0);
}
