/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cubin_test.c - the image of a module when it is a cuda-native cubin
 * (nvptxas(5)): the driver reads the header and the digests, takes the PTX
 * out for the scan, and takes the code the PTX compiler made when the chip
 * is the one the cubin is for and the provider runs code; otherwise it
 * compiles the PTX.  The library sources are compiled into this program, so
 * the seams that are not exported are reached; a launch backend of the
 * test records what the build hands it, and the PTX compiler is a helper
 * script that says whether it was asked.
 *
 * The oracle of every case is written here: the answer text the cubin holds
 * and the name of the kernel, never read back from the code under test.
 */
#include <sys/stat.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>

#include "cncubin.h"
#include "cuda_internal.h"
#include "cuda_module_internal.h"
#include "t.h"

/* A kernel with one parameter, and the answer for it; the fake device is
 * the RTX 50 series, compute capability 12.0. */
static const char KERNEL_PTX[] =
    ".version 8.7\n.target sm_120\n.address_size 64\n"
    ".visible .entry from_cubin(.param .u64 p)\n{\n\tret;\n}\n";
static const char CUBIN_ANSWER[] =
    "NVPTXIMG 1\nentry from_cubin 4 9 16 32\nCODE\nend\n";
static char dir[256];
static char helper_path[320];
static char ran_path[320];

/* What the launch backend of the test saw. */
static struct {
	int loads;
	int had_code;
	size_t code_bytes;
	unsigned gprs;
	char first_code[8];
	char ptx_head[25];
} seen;

static CUresult
rec_load(void *context, const cuda_module_image *image, void **module)
{
	(void)context;
	seen.loads++;
	seen.had_code = image->code != NULL;
	if (image->code != NULL && image->code->nentries > 0) {
		seen.code_bytes = image->code->entries[0].code_bytes;
		seen.gprs = image->code->entries[0].gprs;
		memcpy(seen.first_code, image->code->entries[0].code,
		    seen.code_bytes < sizeof(seen.first_code) - 1 ?
		    seen.code_bytes : sizeof(seen.first_code) - 1);
	}
	memcpy(seen.ptx_head, image->ptx, sizeof(seen.ptx_head) - 1);
	seen.ptx_head[sizeof(seen.ptx_head) - 1] = '\0';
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
	(void)request;
	return (CUDA_SUCCESS);
}

/* A backend that runs code: the build must give it some. */
static const cuda_launch_ops code_ops = {
	.needs_code = 1,
	.module_load = rec_load,
	.module_unload = rec_unload,
	.launch = rec_launch,
};
/* A backend that does not (the fake one is of this kind). */
static const cuda_launch_ops plain_ops = {
	.needs_code = 0,
	.module_load = rec_load,
	.module_unload = rec_unload,
	.launch = rec_launch,
};

/* Build a cubin; the caller frees it. */
static uint8_t *
make_cubin(const char *arch, const char *answer, size_t *size)
{
	struct cncubin_info info;
	uint8_t *out = NULL;

	memset(&info, 0, sizeof(info));
	snprintf(info.arch, sizeof(info.arch), "%s", arch);
	snprintf(info.compiler, sizeof(info.compiler), "nvptx-compile");
	info.ptx_major = 8;
	info.ptx_minor = 7;
	info.opt_level = 3;
	CHECK_EQ(cncubin_write(&info, (const uint8_t *)answer,
	    answer == NULL ? 0 : strlen(answer), (const uint8_t *)KERNEL_PTX,
	    sizeof(KERNEL_PTX) - 1, &out, size), CNCUBIN_OK);
	return (out);
}

static void
write_file(const char *path, const char *text, int mode)
{
	FILE *f = fopen(path, "w");

	if (f == NULL) {
		CHECK(f != NULL);
		return;
	}
	fputs(text, f);
	fclose(f);
	chmod(path, mode);
}

/* A helper that records that it ran, in a file beside itself, and answers
 * with another code.  No path is put into the script: it finds the file from
 * its own name. */
static void
make_helper(void)
{
	static const char body[] = "#!/bin/sh\ncat >/dev/null\n"
	    "echo ran >>\"$(dirname \"$0\")/ran\"\n"
	    "printf 'NVPTXIMG 1\\nentry from_cubin 6 5 0 0\\nHELPER\\nend\\n'\n";

	snprintf(helper_path, sizeof(helper_path), "%s/helper.sh", dir);
	snprintf(ran_path, sizeof(ran_path), "%s/ran", dir);
	write_file(helper_path, body, 0755);
}

static int
helper_ran(void)
{
	return (access(ran_path, F_OK) == 0);
}

static void
helper_reset(void)
{
	unlink(ran_path);
	memset(&seen, 0, sizeof(seen));
}

static CUcontext ctx;

/* ---- the source of an image ---------------------------------------------- */

static void
check_source(void)
{
	cuda_module_source src;
	size_t n;
	uint8_t *cubin;

	/* PTX text is itself: no copy, no code. */
	CHECK_EQ(cuda_module_source_read(KERNEL_PTX, &src), CUDA_SUCCESS);
	CHECK(src.ptx == KERNEL_PTX && src.ptx_len == sizeof(KERNEL_PTX) - 1);
	CHECK(src.code == NULL && src.code_len == 0 && src.owned == NULL);
	cuda_module_source_free(&src);

	cubin = make_cubin("sm_120", CUBIN_ANSWER, &n);
	CHECK_EQ(cuda_module_source_read(cubin, &src), CUDA_SUCCESS);
	CHECK(src.ptx != NULL && src.ptx_len == sizeof(KERNEL_PTX) - 1);
	CHECK(memcmp(src.ptx, KERNEL_PTX, sizeof(KERNEL_PTX)) == 0);
	CHECK(src.ptx[src.ptx_len] == '\0');
	CHECK(src.code_len == strlen(CUBIN_ANSWER) && src.code_sm == 120);
	CHECK(memcmp(src.code, CUBIN_ANSWER, src.code_len) == 0);
	cuda_module_source_free(&src);
	free(cubin);

	/* A cubin that holds the PTX alone has no code. */
	cubin = make_cubin("sm_121a", NULL, &n);
	CHECK_EQ(cuda_module_source_read(cubin, &src), CUDA_SUCCESS);
	CHECK(src.code == NULL && src.code_len == 0 && src.ptx_len > 0);
	cuda_module_source_free(&src);
	free(cubin);
}

/* Every way a cubin can be wrong is refused at the load, with the reason. */
static void
check_refusals(void)
{
	size_t n, i;
	uint8_t *good = make_cubin("sm_120", CUBIN_ANSWER, &n), *bad;
	cuda_module_source src;
	CUmodule m = NULL;
	struct {
		const char *what;
		size_t at;
		uint8_t value;
	} flips[3];
	struct cncubin_info info;

	CHECK_EQ(cncubin_open(good, n, &info), CNCUBIN_OK);
	flips[0].what = "a flipped byte of the PTX";
	flips[0].at = info.ptx_offset + 3;
	flips[1].what = "a flipped byte of the code";
	flips[1].at = info.code_offset + 20;
	flips[2].what = "a flipped byte of the header";
	flips[2].at = 25;
	for (i = 0; i < 3; i++) {
		bad = malloc(n);
		memcpy(bad, good, n);
		bad[flips[i].at] ^= 0x01;
		CHECK_EQ(cuda_module_source_read(bad, &src),
		    CUDA_ERROR_INVALID_IMAGE);
		CHECK(src.owned == NULL);
		CHECK_EQ(cuModuleLoadData(&m, bad), CUDA_ERROR_INVALID_IMAGE);
		CHECK(m == NULL);
		CHECK(strstr(cudaNativeFailureReason(),
		    "cuda-native cubin is refused") != NULL);
		if (i == 0)
			CHECK(strstr(cudaNativeFailureReason(),
			    "PTX of the cubin does not match its digest") != NULL);
		if (i == 1)
			CHECK(strstr(cudaNativeFailureReason(),
			    "code of the cubin does not match its digest") != NULL);
		free(bad);
	}
	/* A magic line of another version is named as such, not read as PTX. */
	bad = malloc(n);
	memcpy(bad, good, n);
	memcpy(bad, "CUDA-NATIVE-CUBIN 3", 19);
	CHECK_EQ(cuModuleLoadData(&m, bad), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "another version") != NULL);
	free(bad);
	/* An image that is only the magic line, in an allocation of exactly
	 * its size: the reader stops at its end (a sanitizer build reports a
	 * read beyond it). */
	bad = malloc(21);
	memcpy(bad, "CUDA-NATIVE-CUBIN 2\n", 21);
	CHECK_EQ(cuModuleLoadData(&m, bad), CUDA_ERROR_INVALID_IMAGE);
	free(bad);
	/* The same with a header that stops in the middle of a line. */
	bad = malloc(33);
	memcpy(bad, "CUDA-NATIVE-CUBIN 2\narch=sm_120", 33);
	CHECK_EQ(cuModuleLoadData(&m, bad), CUDA_ERROR_INVALID_IMAGE);
	free(bad);
	free(good);
}

/* ---- what the build hands the provider ------------------------------------ */

static void
check_build(void)
{
	size_t n;
	uint8_t *cubin;
	CUmodule m = NULL;
	CUfunction f = NULL;

	/* The provider runs code, the cubin is for the chip: the code of the
	 * cubin is loaded and the helper is never asked. */
	make_helper();
	setenv("CUDA_NATIVE_PTX_COMPILER", helper_path, 1);
	cuda_module_test_ops(&code_ops);
	helper_reset();
	cubin = make_cubin("sm_120", CUBIN_ANSWER, &n);
	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_SUCCESS);
	CHECK_EQ(seen.loads, 1);
	CHECK(seen.had_code && seen.code_bytes == 4 && seen.gprs == 9);
	CHECK_STR(seen.first_code, "CODE");
	CHECK(!helper_ran());
	CHECK_STR(seen.ptx_head, ".version 8.7\n.target sm_");
	CHECK_EQ(cuModuleGetFunction(&f, m, "from_cubin"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	free(cubin);

	/* sm_120a is the same chip as 120 for the code it holds. */
	helper_reset();
	cubin = make_cubin("sm_120a", CUBIN_ANSWER, &n);
	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_SUCCESS);
	CHECK(seen.had_code && !helper_ran());
	CHECK_STR(seen.first_code, "CODE");
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	free(cubin);

	/* The cubin is for another chip: the PTX is compiled again. */
	helper_reset();
	cubin = make_cubin("sm_90", CUBIN_ANSWER, &n);
	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_SUCCESS);
	CHECK(helper_ran());
	CHECK(seen.had_code && seen.code_bytes == 6 && seen.gprs == 5);
	CHECK_STR(seen.first_code, "HELPER");
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	free(cubin);

	/* A cubin that holds the PTX alone: the PTX is compiled. */
	helper_reset();
	cubin = make_cubin("sm_120", NULL, &n);
	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_SUCCESS);
	CHECK(helper_ran());
	CHECK_STR(seen.first_code, "HELPER");
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	free(cubin);

	/* The provider that runs no code is given none, and the helper is not
	 * asked: the PTX of the cubin is what it loads. */
	cuda_module_test_ops(&plain_ops);
	helper_reset();
	cubin = make_cubin("sm_120", CUBIN_ANSWER, &n);
	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_SUCCESS);
	CHECK(seen.loads == 1 && !seen.had_code && !helper_ran());
	CHECK_STR(seen.ptx_head, ".version 8.7\n.target sm_");
	CHECK_EQ(cuModuleGetFunction(&f, m, "from_cubin"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	free(cubin);

	/* Without the helper, a cubin for the chip still loads and anything
	 * that needs the compiler says so. */
	cuda_module_test_ops(&code_ops);
	setenv("CUDA_NATIVE_PTX_COMPILER", "/nonexistent/nvptx-compile", 1);
	helper_reset();
	cubin = make_cubin("sm_120", CUBIN_ANSWER, &n);
	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	free(cubin);
	cubin = make_cubin("sm_90", CUBIN_ANSWER, &n);
	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	free(cubin);
	cubin = make_cubin("sm_120", NULL, &n);
	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	free(cubin);
	cuda_module_test_ops(NULL);
	unsetenv("CUDA_NATIVE_PTX_COMPILER");
}

/* The fake provider, as it is: a cubin loads through its PTX. */
static void
check_fake(void)
{
	size_t n;
	uint8_t *cubin = make_cubin("sm_120", CUBIN_ANSWER, &n);
	CUmodule m = NULL;
	CUfunction f = NULL;

	CHECK_EQ(cuModuleLoadData(&m, cubin), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "from_cubin"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "no_such_kernel"),
	    CUDA_ERROR_NOT_FOUND);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	free(cubin);
	/* The ELF and the fat binary stay refused as before. */
	CHECK_EQ(cuModuleLoadData(&m, "\x7f" "ELF....."),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuModuleLoadData(&m, "\x50\xed\x55\xba...."),
	    CUDA_ERROR_NOT_SUPPORTED);
}

static void *
no_storage(size_t size)
{
	(void)size;
	return (NULL);
}

static void
check_file(void)
{
	char path[sizeof(dir) + sizeof("/kernel")];
	CUmodule module = NULL;
	CUfunction function = NULL;
	uint8_t *cubin;
	size_t size;
	FILE *file;
	const char *error;

	snprintf(path, sizeof(path), "%s/kernel", dir);
	CHECK_EQ(cuModuleLoad(NULL, path), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoad(&module, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoad(&module, ""), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoad(&module, path), CUDA_ERROR_FILE_NOT_FOUND);
	CHECK_EQ(cuGetErrorName(CUDA_ERROR_FILE_NOT_FOUND, &error), CUDA_SUCCESS);
	CHECK_STR(error, "CUDA_ERROR_FILE_NOT_FOUND");
	CHECK_EQ(cuModuleLoad(&module, dir), CUDA_ERROR_INVALID_IMAGE);
	CHECK_EQ(cuda_module_load_fd(&module, -1, malloc),
	    CUDA_ERROR_OPERATING_SYSTEM);
	CHECK_EQ(symlink(path, path), 0);
	CHECK_EQ(cuModuleLoad(&module, path), CUDA_ERROR_OPERATING_SYSTEM);
	CHECK_EQ(unlink(path), 0);
	CHECK_EQ(cuGetErrorName(CUDA_ERROR_OPERATING_SYSTEM, &error), CUDA_SUCCESS);
	CHECK_STR(error, "CUDA_ERROR_OPERATING_SYSTEM");
	write_file(path, "", S_IRUSR | S_IWUSR);
	CHECK_EQ(cuModuleLoad(&module, path), CUDA_ERROR_INVALID_IMAGE);
	write_file(path, KERNEL_PTX, S_IRUSR | S_IWUSR);
	file = fopen(path, "rb");
	CHECK(file != NULL);
	if (file != NULL) {
		CHECK_EQ(cuda_module_load_fd(&module, fileno(file), no_storage),
		    CUDA_ERROR_OUT_OF_MEMORY);
		CHECK_EQ(lseek(fileno(file), 0, SEEK_END), sizeof(KERNEL_PTX) - 1);
		CHECK_EQ(cuda_module_load_fd(&module, fileno(file), malloc),
		    CUDA_SUCCESS);
		CHECK_EQ(lseek(fileno(file), 0, SEEK_CUR), sizeof(KERNEL_PTX) - 1);
		if (module != NULL) {
			CHECK_EQ(cuModuleGetFunction(&function, module, "from_cubin"),
			    CUDA_SUCCESS);
			CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
			module = NULL;
		}
		CHECK_EQ(fclose(file), 0);
	}
	CHECK_EQ(cuModuleLoad(&module, path), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&function, module, "from_cubin"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	cubin = make_cubin("sm_120", CUBIN_ANSWER, &size);
	file = fopen(path, "wb");
	CHECK(file != NULL);
	if (file != NULL) {
		CHECK_EQ(fwrite(cubin, 1, size, file), size);
		CHECK_EQ(fclose(file), 0);
		CHECK_EQ(cuModuleLoad(&module, path), CUDA_SUCCESS);
		CHECK_EQ(cuModuleGetFunction(&function, module, "from_cubin"),
		    CUDA_SUCCESS);
		CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
		CHECK_EQ(truncate(path, size - 1), 0);
		CHECK_EQ(cuModuleLoad(&module, path), CUDA_ERROR_INVALID_IMAGE);
		CHECK_EQ(truncate(path, sizeof(CNCUBIN_MAGIC_LINE) - 1), 0);
		CHECK_EQ(cuModuleLoad(&module, path), CUDA_ERROR_INVALID_IMAGE);
	}
	free(cubin);
	write_file(path, "a", S_IRUSR | S_IWUSR);
	CHECK_EQ(truncate(path, sizeof(KERNEL_PTX)), 0);
	CHECK_EQ(cuModuleLoad(&module, path), CUDA_ERROR_INVALID_IMAGE);
	CHECK_EQ(truncate(path, CNCUBIN_PTX_MAX + CNCUBIN_CODE_MAX +
	    CNCUBIN_HEADER_MAX + 1), 0);
	CHECK_EQ(cuModuleLoad(&module, path), CUDA_ERROR_INVALID_IMAGE);
	CHECK_EQ(unlink(path), 0);
}

int
main(void)
{
	char path[320];
	CUmodule module = NULL;

	snprintf(dir, sizeof(dir), "%s/cubin-test.XXXXXX",
	    getenv("TMPDIR") != NULL ? getenv("TMPDIR") : "/tmp");
	if (mkdtemp(dir) == NULL) {
		printf("FAIL: no scratch directory\n");
		return (1);
	}
	CHECK_EQ(cuModuleLoad(&module, dir), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoad(&module, dir), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	check_source();
	check_refusals();
	check_fake();
	check_file();
	check_build();
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	/* The directory holds the helper and its marker, nothing else: no
	 * shell is asked to remove it. */
	unlink(ran_path);
	snprintf(path, sizeof(path), "%s/helper.sh", dir);
	unlink(path);
	if (rmdir(dir) != 0)
		printf("note: %s is left behind\n", dir);
	return (t_done("cubin_test"));
}
