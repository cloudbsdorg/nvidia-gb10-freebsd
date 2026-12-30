/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * library_compile.c - what libcuda does with a module's PTX before a card sees it, without a card: the text is read from the standard
 * input and goes through the compiler seam of the library (cuda_compiler_compile: the forms the library lowers itself, then the helper
 * nvptx-compile that CUDA_NATIVE_PTX_COMPILER names) for the target SM.  It prints "accepted", or "refused: " and the reason, and ends
 * with status 0 or 1.  The helper alone refuses forms that the library lowers first (bit reverse, half2 arithmetic, the mma forms),
 * so the kit expects the library's answer on a card; device_target_test.sh compares both with device/device_target_refusals.tsv.
 * usage: library_compile SM < module.ptx
 */
#include <stdio.h>
#include <stdlib.h>

#include "cuda_compiler_internal.h"
#include "cuda_internal.h"

enum { PTX_LIMIT = 1 << 20, DIAGNOSTIC_BYTES = 512 };

int
main(int argc, char **argv)
{
	static char ptx[PTX_LIMIT], diag[DIAGNOSTIC_BYTES];
	cuda_code code;
	size_t length;
	CUresult result;

	if (argc != 2) {
		fprintf(stderr, "usage: library_compile SM < module.ptx\n");
		return 2;
	}
	length = fread(ptx, 1, sizeof(ptx) - 1, stdin);
	result = cuda_compiler_compile(ptx, length, (unsigned)atoi(argv[1]), &code, diag, sizeof(diag));
	if (result == CUDA_SUCCESS) {
		puts("accepted");
		return 0;
	}
	printf("refused: %s\n", diag);
	return 1;
}
