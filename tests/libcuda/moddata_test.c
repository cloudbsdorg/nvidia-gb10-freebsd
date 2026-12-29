/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * moddata_test.c - the module data region of the compiler's answer
 * (NVPTXIMG 2): the library places it, writes the values of the .global
 * objects of the module, answers cuModuleGetGlobal with the address of an
 * object inside it, hands the launch the address of the region, and frees it
 * with the module.  The PTX compiler is a helper script that writes a fixed
 * answer, and the launch backend of the test records what it is given.  The
 * library sources are compiled into this program, so the seams that are not
 * exported are reached.
 *
 * The oracle is written here: the offsets and the bytes of the answer.
 */
#include <sys/stat.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>

#include "cuda_internal.h"
#include "cuda_module_internal.h"
#include "t.h"

/* A module with three .global objects (one with values and a table, one with
 * a scalar value, one of zeros), a .const table, and one kernel. */
static const char MODULE_PTX[] =
    ".version 8.7\n.target sm_120\n.address_size 64\n"
    ".global .align 16 .b8 tab[32] = {1, 2, 3};\n"
    ".global .align 4 .b32 flag;\n"
    ".global .align 8 .b64 other = 5;\n"
    ".const .align 1 .b8 kc[4] = {1, 2, 3, 4};\n"
    ".visible .entry k(.param .u64 p)\n{\n\tret;\n}\n";

/* A module with a kernel and no global at all. */
static const char PLAIN_PTX[] =
    ".version 8.7\n.target sm_120\n.address_size 64\n"
    ".visible .entry k(.param .u64 p)\n{\n\tret;\n}\n";

#define REGION_BYTES 48
#define REGION_TEXT "48"

/* The answer for it: the region of 48 bytes, the table with its 32 bytes, the
 * flag of zeros at 32, the scalar at 40 with eight bytes, the constant data. */
#define TAB_BYTES "0123456789abcdefABCDEFGHIJKLMNOP"
#define OTHER_BYTES "12345678"
static const char ANSWER[] =
    "NVPTXIMG 2\nmodule " REGION_TEXT " 16 3\n"
    "var tab 0 32 32\n" TAB_BYTES "\n"
    "var flag 32 4 0\n"
    "var other 40 8 8\n" OTHER_BYTES "\n"
    "entry k 4 8 0 0 4\nCODE\n\1\2\3\4\nend\n";

static char dir[256];
static char helper_path[320];
static char answer_path[320];

static struct {
	int loads;
	size_t const_bytes;
	char const_data[8];
	int launches;
	CUdeviceptr module_data;
} seen;

static CUresult
rec_load(void *context, const cuda_module_image *image, void **module)
{
	(void)context;
	seen.loads++;
	if (image->code != NULL && image->code->nentries > 0) {
		seen.const_bytes = image->code->entries[0].const_bytes;
		memset(seen.const_data, 0, sizeof(seen.const_data));
		if (seen.const_bytes < sizeof(seen.const_data) &&
		    image->code->entries[0].const_data != NULL)
			memcpy(seen.const_data,
			    image->code->entries[0].const_data,
			    seen.const_bytes);
	}
	*module = (void *)&seen;
	return (CUDA_SUCCESS);
}

static CUresult
rec_unload(void *module)
{
	(void)module;
	return (CUDA_SUCCESS);
}

static CUresult
rec_launch(void *context, void *module, const cuda_launch_request *request)
{
	(void)context;
	(void)module;
	seen.launches++;
	seen.module_data = request->module_data;
	return (CUDA_SUCCESS);
}

static const cuda_launch_ops code_ops = {
	.needs_code = 1,
	.module_load = rec_load,
	.module_unload = rec_unload,
	.launch = rec_launch,
};

static void
write_file(const char *path, const void *text, size_t n, int mode)
{
	FILE *f = fopen(path, "w");

	CHECK(f != NULL);
	if (f == NULL)
		return;
	fwrite(text, 1, n, f);
	fclose(f);
	chmod(path, mode);
}

/* The helper answers with the bytes of a file, which the test replaces. */
static void
make_helper(void)
{
	static const char body[] = "#!/bin/sh\ncat >/dev/null\n"
	    "cat \"$(dirname \"$0\")/answer\"\n";

	snprintf(helper_path, sizeof(helper_path), "%s/helper.sh", dir);
	snprintf(answer_path, sizeof(answer_path), "%s/answer", dir);
	write_file(helper_path, body, sizeof(body) - 1, 0755);
}

static void
answer(const char *text, size_t n)
{
	write_file(answer_path, text, n, 0644);
}

static CUcontext ctx;

/* The module of the answer: the region, the objects in it, their values. */
static void
check_region(void)
{
	CUmodule m = NULL;
	CUfunction f = NULL;
	CUdeviceptr tab = 0, flag = 0, other = 0, kc = 0, again = 0;
	size_t n = 0;
	char back[48];
	static const char zeros[4];
	void *args[1];
	CUdeviceptr out = 0;

	answer(ANSWER, sizeof(ANSWER) - 1);
	memset(&seen, 0, sizeof(seen));
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_SUCCESS);
	CHECK_EQ(seen.loads, 1);
	/* the constant data of the answer reaches the provider */
	CHECK_EQ(seen.const_bytes, 4);
	CHECK(memcmp(seen.const_data, "\1\2\3\4", 4) == 0);
	/* the objects are in one region, at the offsets of the answer */
	CHECK_EQ(cuModuleGetGlobal(&tab, &n, m, "tab"), CUDA_SUCCESS);
	CHECK_EQ(n, 32);
	CHECK_EQ(cuModuleGetGlobal(&flag, &n, m, "flag"), CUDA_SUCCESS);
	CHECK_EQ(n, 4);
	CHECK_EQ(cuModuleGetGlobal(&other, &n, m, "other"), CUDA_SUCCESS);
	CHECK_EQ(n, 8);
	CHECK(tab != 0);
	CHECK(flag == tab + 32);
	CHECK(other == tab + 40);
	/* a second ask gives the same address */
	CHECK_EQ(cuModuleGetGlobal(&again, NULL, m, "tab"), CUDA_SUCCESS);
	CHECK(again == tab);
	/* the values are in the memory, the others are zeros */
	memset(back, 0x55, sizeof(back));
	CHECK_EQ(cuMemcpyDtoH(back, tab, 32), CUDA_SUCCESS);
	CHECK(memcmp(back, TAB_BYTES, 32) == 0);
	memset(back, 0x55, sizeof(back));
	CHECK_EQ(cuMemcpyDtoH(back, flag, 4), CUDA_SUCCESS);
	CHECK(memcmp(back, zeros, 4) == 0);
	memset(back, 0x55, sizeof(back));
	CHECK_EQ(cuMemcpyDtoH(back, other, 8), CUDA_SUCCESS);
	CHECK(memcmp(back, OTHER_BYTES, 8) == 0);
	/* a write to an object stays in the object and not in its neighbours */
	CHECK_EQ(cuMemcpyHtoD(flag, "WXYZ", 4), CUDA_SUCCESS);
	memset(back, 0x55, sizeof(back));
	CHECK_EQ(cuMemcpyDtoH(back, tab + 28, 16), CUDA_SUCCESS);
	CHECK(memcmp(back, "MNOPWXYZ", 8) == 0);
	CHECK(memcmp(back + 8, zeros, 4) == 0);
	CHECK(memcmp(back + 12, "1234", 4) == 0);
	/* a .const object is not in the region: the kernels read the constant
	 * data of the answer, and the global of the name has no address to
	 * give (it would be memory the kernels do not read) */
	CHECK_EQ(cuModuleGetGlobal(&kc, &n, m, "kc"), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "constant data") != NULL);
	/* the region is the module's: freeing an object of it is refused */
	CHECK_EQ(cuMemFree(tab), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemFree(flag), CUDA_ERROR_INVALID_VALUE);
	/* a launch is given the address of the region */
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&out, 8), CUDA_SUCCESS);
	args[0] = &out;
	CHECK_EQ(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(seen.launches, 1);
	CHECK(seen.module_data == tab);
	CHECK_EQ(cuMemFree(out), CUDA_SUCCESS);
	/* unloading frees the region with the module */
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(back, tab, 4), CUDA_ERROR_INVALID_VALUE);
	/* and a second module of the same answer has a region of its own */
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetGlobal(&again, NULL, m, "tab"), CUDA_SUCCESS);
	memset(back, 0x55, sizeof(back));
	CHECK_EQ(cuMemcpyDtoH(back, again, 32), CUDA_SUCCESS);
	CHECK(memcmp(back, TAB_BYTES, 32) == 0);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
}

/* Answers that do not fit the module are refused at the load. */
static void
check_refusals(void)
{
	static const char v1[] =
	    "NVPTXIMG 1\nentry k 4 8 0 0\nCODE\nend\n";
	static const char missing_flag[] =
	    "NVPTXIMG 2\nmodule 48 16 2\n"
	    "var tab 0 32 0\nvar other 40 8 8\n" OTHER_BYTES "\n"
	    "entry k 4 8 0 0 4\nCODE\n\1\2\3\4\nend\n";
	static const char wrong_size[] =
	    "NVPTXIMG 2\nmodule 48 16 3\n"
	    "var tab 0 16 0\nvar flag 32 4 0\nvar other 40 8 0\n"
	    "entry k 4 8 0 0 0\nCODE\n\nend\n";
	static const char no_values[] =
	    "NVPTXIMG 2\nmodule 48 16 3\n"
	    "var tab 0 32 0\nvar flag 32 4 0\nvar other 40 8 8\n"
	    OTHER_BYTES "\n"
	    "entry k 4 8 0 0 4\nCODE\n\1\2\3\4\nend\n";
	static const char no_const[] =
	    "NVPTXIMG 2\nmodule 48 16 3\n"
	    "var tab 0 32 32\n" TAB_BYTES "\nvar flag 32 4 0\n"
	    "var other 40 8 8\n" OTHER_BYTES "\n"
	    "entry k 4 8 0 0 0\nCODE\n\nend\n";
	static const char torn[] =
	    "NVPTXIMG 2\nmodule 48 16 3\n"
	    "var tab 0 32 32\n0123456789abcdef\n";
	static const char unknown[] =
	    "NVPTXIMG 3\nentry k 4 8 0 0\nCODE\nend\n";
	CUmodule m = NULL;

	/* values in the PTX and none in the answer: refused, not zeros */
	answer(v1, sizeof(v1) - 1);
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(m == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "module data") != NULL);
	CHECK(strstr(cudaNativeFailureReason(), "global tab") != NULL);
	/* Uninitialized globals need a compiler-visible address too. */
	answer(missing_flag, sizeof(missing_flag) - 1);
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_ERROR_INVALID_IMAGE);
	CHECK(m == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "global flag") != NULL);
	/* values in the PTX and the answer's var holds none: the driver's own
	 * values go into the region, which the compiler was not given */
	answer(no_values, sizeof(no_values) - 1);
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_SUCCESS);
	CHECK(m != NULL);
	{
		CUdeviceptr tab;
		size_t n;
		static const char ptx_values[32] = { 1, 2, 3 };
		char back[32];

		CHECK_EQ(cuModuleGetGlobal(&tab, &n, m, "tab"), CUDA_SUCCESS);
		CHECK_EQ(cuMemcpyDtoH(back, tab, sizeof(back)), CUDA_SUCCESS);
		CHECK(memcmp(back, ptx_values, sizeof(back)) == 0);
	}
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	m = NULL;
	/* Nonempty but unrelated constant bytes cannot satisfy kc. */
	char unrelated[sizeof(ANSWER)];
	memcpy(unrelated, ANSWER, sizeof(ANSWER));
	memcpy(strstr(unrelated, "\1\2\3\4"), "KCNT", 4);
	answer(unrelated, sizeof(unrelated) - 1);
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(m == NULL);
	/* a .const object with values and an answer with no constant data */
	answer(no_const, sizeof(no_const) - 1);
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "global kc") != NULL);
	/* an object whose size is not the PTX's */
	answer(wrong_size, sizeof(wrong_size) - 1);
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_ERROR_INVALID_IMAGE);
	CHECK(m == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "another size") != NULL);
	/* an answer cut inside the values: the answer is not an answer */
	answer(torn, sizeof(torn) - 1);
	CHECK_EQ(cuModuleLoadData(&m, MODULE_PTX), CUDA_ERROR_INVALID_IMAGE);
	CHECK(m == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "shorter than its var") != NULL);
	/* a version we do not know, for a module that has no globals, so that
	 * only the version can be the reason */
	answer(unknown, sizeof(unknown) - 1);
	CHECK_EQ(cuModuleLoadData(&m, PLAIN_PTX), CUDA_ERROR_INVALID_IMAGE);
	CHECK(m == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "NVPTXIMG 1 or NVPTXIMG 2") !=
	    NULL);
}

/* A module without .global objects needs no region: version 1 loads as it
 * did, and its globals are the memory of their own. */
static void
check_no_region(void)
{
	static const char ptx[] =
	    ".version 8.7\n.target sm_120\n.address_size 64\n"
	    ".global .align 4 .b32 counter;\n"
	    ".visible .entry k(.param .u64 p)\n{\n\tret;\n}\n";
	static const char v1[] =
	    "NVPTXIMG 1\nentry k 4 8 0 0\nCODE\nend\n";
	CUmodule m = NULL;
	CUdeviceptr g = 0;
	size_t n = 0;

	answer(v1, sizeof(v1) - 1);
	CHECK_EQ(cuModuleLoadData(&m, ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetGlobal(&g, &n, m, "counter"), CUDA_SUCCESS);
	CHECK_EQ(n, 4);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
}

int
main(void)
{
	snprintf(dir, sizeof(dir), "%s/moddata-test.XXXXXX",
	    getenv("TMPDIR") != NULL ? getenv("TMPDIR") : "/tmp");
	if (mkdtemp(dir) == NULL) {
		printf("FAIL: no scratch directory\n");
		return (1);
	}
	make_helper();
	setenv("CUDA_NATIVE_PTX_COMPILER", helper_path, 1);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	cuda_module_test_ops(&code_ops);
	check_region();
	check_refusals();
	check_no_region();
	cuda_module_test_ops(NULL);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	unlink(helper_path);
	unlink(answer_path);
	if (rmdir(dir) != 0)
		printf("note: %s is left behind\n", dir);
	return (t_done("moddata_test"));
}
