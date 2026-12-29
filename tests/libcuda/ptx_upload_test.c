/* SPDX-License-Identifier: BSD-2-Clause */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cuda_ptx_info.h"

static void
check_literal(const char *decl, int valid)
{
	char ptx[256];
	cuda_ptx_info info;

	snprintf(ptx, sizeof(ptx), ".version 7.0\n.target sm_80\n.address_size 64\n"
	    ".global %s;\n.visible .entry k() { ret; }\n", decl);
	assert((cuda_ptx_scan(ptx, strlen(ptx), &info) == 0) == valid);
	if (valid)
		cuda_ptx_free(&info);
}

int
main(void)
{
	const char source[] = ".version 7.0\n.target sm_80\n.address_size 64\n"
	    ".file 1 \"probe.cu\"\n.visible .global .u32 count = 5;\n"
	    ".visible .entry directives() {\n.loc 1 1 0\n"
	    ".pragma \"nounroll\";\nret;\n}\n";
	char input[sizeof(source)];
	cuda_ptx_info info;

	assert(cuda_ptx_scan(source, strlen(source), &info) == 0);
	assert(info.nglobals == 1 && info.globals[0].initial[0] == 5);
	memcpy(input, source, sizeof(input));
	cuda_ptx_hide_initializers(input, &info);
	assert(strchr(input, '=') == NULL);
	assert(strstr(input, "count    ;") != NULL);
	assert(strstr(source, "= 5;") != NULL);
	fputs(input, stdout);
	cuda_ptx_free(&info);
	check_literal(".u8 x = 255", 1);
	check_literal(".u8 x = 256", 0);
	check_literal(".u8 x = -1", 0);
	check_literal(".s8 x = -128", 1);
	check_literal(".s8 x = 127", 1);
	check_literal(".s8 x = -129", 0);
	check_literal(".s8 x = 128", 0);
	check_literal(".u32 x = 4294967295", 1);
	check_literal(".u32 x = 4294967296", 0);
	check_literal(".f16 x = 1", 0);
	check_literal(".f16 x = 1.0", 0);
	char constant[] = ".version 7.0\n.target sm_80\n.address_size 64\n"
	    ".const .u8 data[4] = {1,2,3,4};\n.visible .entry k() { ret; }\n";
	assert(cuda_ptx_scan(constant, strlen(constant), &info) == 0);
	cuda_ptx_hide_initializers(constant, &info);
	assert(strstr(constant, "= {1,2,3,4}") != NULL);
	cuda_ptx_free(&info);
}
