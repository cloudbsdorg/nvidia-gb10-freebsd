/* SPDX-License-Identifier: BSD-2-Clause */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cuda_ptx_info.h"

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
}
