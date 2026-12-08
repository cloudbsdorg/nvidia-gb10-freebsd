/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test_compiler.c - the compiler seam: the answer of the helper
 * program that compiles the PTX, the parser of that answer, and the limits
 * of the helper (its time, its descriptors and its missing parts).
 */
#include <sys/stat.h>

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cuda_internal.h"
#include "t_shared.h"
#include "launch_test_internal.h"

void
check_code_parse(void)
{
	static const char good[] = "NVPTXIMG 1\nentry vecadd 4 8 16 0\nABCD\n"
	    "entry noargs 2 4 0 0\nXY\nend\n";
	static const char *const bad[] = {
		"",
		"NVPTXIMG 2\nend\n",
		"NVPTXIMG 1\n",
		"NVPTXIMG 1\nentry k 4 8 0 0\nAB\nend\n",
		"NVPTXIMG 1\nentry k 4 8 0 0\nABCDE\nend\n",
		"NVPTXIMG 1\nentry k 0 8 0 0\n\nend\n",
		"NVPTXIMG 1\nentry k 4 999 0 0\nABCD\nend\n",
		"NVPTXIMG 1\nentry k x\nend\n",
		"NVPTXIMG 1\nbogus\nend\n",
		"NVPTXIMG 1\nend\ntrailing",
		"NVPTXIMG 1\nentry k 4 8 0 0\nABCD\nend",
	};
	cuda_code code;
	char diag[256];
	size_t i;

	LAUNCH_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuda_code_parse((const unsigned char *)good,
	    sizeof(good) - 1, &code, diag, sizeof(diag)), 0);
	CHECK_EQ(code.nentries, 2);
	CHECK_STR(code.entries[0].name, "vecadd");
	CHECK_EQ(code.entries[0].code_bytes, 4);
	CHECK_EQ(code.entries[0].gprs, 8);
	CHECK_EQ(code.entries[0].shared_bytes, 16);
	CHECK(memcmp(code.entries[1].code, "XY", 2) == 0);
	cuda_code_free(&code);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		diag[0] = '\0';
		CHECK_EQ(cuda_code_parse((const unsigned char *)bad[i],
		    strlen(bad[i]), &code, diag, sizeof(diag)), -1);
		CHECK(diag[0] != '\0');
		CHECK(code.entries == NULL && code.nentries == 0);
	}
	/* diag may be absent */
	CHECK_EQ(cuda_code_parse((const unsigned char *)"x", 1, &code, NULL, 0),
	    -1);
}

static void
write_helper(const char *name, const char *body, int mode)
{
	char path[600];
	FILE *f;

	snprintf(path, sizeof(path), "%s/%s", helper_dir, name);
	f = fopen(path, "w");
	if (f == NULL) {
		CHECK(f != NULL);
		return;
	}
	fputs(body, f);
	fclose(f);
	chmod(path, mode);
}

static void
use_helper(const char *name)
{
	char path[600];

	snprintf(path, sizeof(path), "%s/%s", helper_dir, name);
	setenv("CUDA_NATIVE_PTX_COMPILER", path, 1);
}

static long
elapsed_since(const struct timespec *t0)
{
	struct timespec t1;

	clock_gettime(CLOCK_MONOTONIC, &t1);
	return ((t1.tv_sec - t0->tv_sec) * 1000 +
	    (t1.tv_nsec - t0->tv_nsec) / 1000000);
}

/* The helper's time is bounded, whatever it does, and it gets nothing of
 * our descriptors. */
static void
check_compiler_limits(void)
{
	cuda_code code;
	char diag[256];
	struct timespec t0;
	int fd;

	setenv("CUDA_NATIVE_PTX_TIMEOUT_MS", "400", 1);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	use_helper("hang-closed.sh");	/* answers, closes, does not exit */
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_UNKNOWN);
	CHECK(strstr(diag, "did not exit within 400 ms") != NULL);
	CHECK(strstr(diag, "CUDA_NATIVE_PTX_TIMEOUT_MS") != NULL);
	CHECK(elapsed_since(&t0) < 10000);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	use_helper("hang-open.sh");	/* never answers */
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_UNKNOWN);
	CHECK(strstr(diag, "did not finish within 400 ms") != NULL);
	CHECK(elapsed_since(&t0) < 10000);
	/* a value that is not a number is ignored: the helper has its time */
	setenv("CUDA_NATIVE_PTX_TIMEOUT_MS", "soon", 1);
	use_helper("ok.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	setenv("CUDA_NATIVE_PTX_TIMEOUT_MS", "0", 1);
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	unsetenv("CUDA_NATIVE_PTX_TIMEOUT_MS");
	/* a descriptor of ours that is not close-on-exec is not the helper's */
	fd = open("/dev/null", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(dup2(fd, 9) == 9);	/* dup2 clears close-on-exec */
	use_helper("leak.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	close(9);
	close(fd);
}

void
check_compiler(void)
{
	cuda_code code;
	char diag[256];
	char *big;
	size_t n = 3 * 1024 * 1024;

	write_helper("ok.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\n", 0755);
	write_helper("sm.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "if [ \"$1 $2\" != \"--sm 120\" ]; then echo wrong args >&2; exit 3; fi\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\n", 0755);
	write_helper("refuse.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "echo 'line 3: unsupported instruction foo' >&2\nexit 1\n", 0755);
	write_helper("quiet-refuse.sh", "#!/bin/sh\ncat >/dev/null\nexit 2\n", 0755);
	write_helper("garbage.sh", "#!/bin/sh\ncat >/dev/null\necho nonsense\n", 0755);
	write_helper("early.sh", "#!/bin/sh\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\nexit 0\n", 0755);
	write_helper("crash.sh", "#!/bin/sh\ncat >/dev/null\nkill -9 $$\n", 0755);
	write_helper("noexec.txt", "not a program\n", 0644);
	write_helper("hang-closed.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\n"
	    "exec <&- >&- 2>&-\nsleep 30\n", 0755);
	write_helper("hang-open.sh", "#!/bin/sh\nsleep 30\n", 0755);
	write_helper("leak.sh", "#!/bin/sh\ncat >/dev/null\n"
	    "if ( exec 3<&9 ) 2>/dev/null; then echo 'fd 9 leaked' >&2; exit 4; fi\n"
	    "printf 'NVPTXIMG 1\\nentry k 4 8 0 0\\nABCD\\nend\\n'\n", 0755);
	big = malloc(n);
	memset(big, ' ', n);

	use_helper("ok.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	CHECK_EQ(code.nentries, 1);
	cuda_code_free(&code);
	/* the helper gets the sm and a large input does not deadlock */
	use_helper("sm.sh");
	CHECK_EQ(cuda_compiler_compile(big, n, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	/* the helper that answers without reading its input */
	use_helper("early.sh");
	CHECK_EQ(cuda_compiler_compile(big, n, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	/* empty input */
	use_helper("ok.sh");
	CHECK_EQ(cuda_compiler_compile("", 0, 120, &code, diag, sizeof(diag)),
	    CUDA_SUCCESS);
	cuda_code_free(&code);
	/* wrong sm reaches the helper, which refuses */
	use_helper("sm.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 90, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_PTX);
	CHECK(strstr(diag, "wrong args") != NULL);
	/* the helper refuses: its stderr is the diagnostic */
	use_helper("refuse.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_PTX);
	CHECK(strstr(diag, "unsupported instruction foo") != NULL);
	CHECK(strchr(diag, '\n') == NULL);
	use_helper("quiet-refuse.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_PTX);
	CHECK(strstr(diag, "refused") != NULL);
	/* the helper answers nonsense */
	use_helper("garbage.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_IMAGE);
	CHECK(diag[0] != '\0');
	/* the helper dies by a signal */
	use_helper("crash.sh");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_INVALID_PTX);
	/* the helper is missing */
	setenv("CUDA_NATIVE_PTX_COMPILER", "/nonexistent/nvptx-compile", 1);
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	CHECK(strstr(diag, "not installed") != NULL);
	/* the helper is a file that is not executable */
	use_helper("noexec.txt");
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, diag, sizeof(diag)),
	    CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	CHECK(strstr(diag, "not executable") != NULL);
	CHECK(strstr(diag, "not installed") == NULL);
	/* the diagnostic buffer may be absent */
	CHECK_EQ(cuda_compiler_compile("x", 1, 120, &code, NULL, 0),
	    CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	check_compiler_limits();
	unsetenv("CUDA_NATIVE_PTX_COMPILER");
	free(big);
}
