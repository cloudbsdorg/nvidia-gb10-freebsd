/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nv_image.h - the module image the tests of the nvrm launch ops load: the
 * scan of a PTX text and the parse of the compiler's answer, put together as
 * the library does for cuModuleLoadData.  Included by launch_test.c and
 * robust_test.c, after cuda_internal.h and t.h.
 */
#ifndef LIBCUDA_TEST_NV_IMAGE_H_
#define LIBCUDA_TEST_NV_IMAGE_H_

static void
nv_image_make(cuda_ptx_info *info, cuda_code *code, cuda_module_image *image,
    const char *ptx, const char *answer)
{
	char diag[128];

	CHECK_EQ(cuda_ptx_scan(ptx, strlen(ptx), info), 0);
	CHECK_EQ(cuda_code_parse((const unsigned char *)answer, strlen(answer),
	    code, diag, sizeof(diag)), 0);
	image->ptx = ptx;
	image->ptx_len = strlen(ptx);
	image->info = info;
	image->code = code;
}

#endif
