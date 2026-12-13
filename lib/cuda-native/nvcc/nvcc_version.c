/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_version.c - nvcc --version.  The third line is the de-facto
 * interface every build system parses ("release 13.0", "V13.0.N"); the
 * first names this tool, which is not NVIDIA's.  It also says what it is
 * compatible with, because CMake finds the CUDA vendor by looking for that
 * phrase in the --version text, and without it CMake does not take nvcc for
 * a CUDA compiler driver at all.  --version --json carries the same with
 * every part as an integer, schema nvcc-version-2; the system field says BSD and the product field names the tool.
 */

#include "nvcc.h"

/* The phrase build systems look for in --version. */
#define COMPATIBLE_WITH "nvcc: NVIDIA (R) Cuda compiler driver"

void
nvcc_print_version(int json)
{
	if (json) {
		printf("{\"tool\":\"" NVCC_TOOL "\",\"system\":\"BSD\",\"product\":\"BSD Native CUDA compiler\",\"version\":\"%s\","
		    "\"version_major\":%d,\"version_minor\":%d,\"version_patch\":%d,"
		    "\"cuda_version\":\"%d.%d.%d\",\"cuda_major\":%d,"
		    "\"cuda_minor\":%d,\"cuda_patch\":%d}\n",
		    NVCC_VERSION_TEXT, NVCC_VERSION_MAJOR, NVCC_VERSION_MINOR,
		    NVCC_VERSION_PATCH, NVCC_CUDA_MAJOR, NVCC_CUDA_MINOR,
		    NVCC_CUDA_BUILD, NVCC_CUDA_MAJOR, NVCC_CUDA_MINOR, NVCC_CUDA_BUILD);
		return;
	}
	printf("BSD Native CUDA compiler %s\n", NVCC_VERSION_TEXT);
	puts("Compatible with: " COMPATIBLE_WITH);
	printf("Cuda compilation tools, release %d.%d, V%d.%d.%d\n", NVCC_CUDA_MAJOR,
	    NVCC_CUDA_MINOR, NVCC_CUDA_MAJOR, NVCC_CUDA_MINOR, NVCC_CUDA_BUILD);
	printf("Build cuda-native_%s\n", NVCC_VERSION_TEXT);
}
