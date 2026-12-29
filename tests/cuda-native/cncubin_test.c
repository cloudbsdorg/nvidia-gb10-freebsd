/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cncubin_test.c - the reader and the writer of the cuda-native cubin,
 * version 2 (lib/cuda-native/fatbin/cncubin.c).  Every error the reader names
 * is driven to by a cubin built to cause it, and the oracle of each case is
 * written here, not taken from the code: the header text of the format as
 * nvptxas(5) gives it, built by hand with printf.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cncubin.h"

static int failures;
static int checks;

#define CHECK(cond) do {						\
	checks++;							\
	if (!(cond)) {							\
		failures++;						\
		printf("FAIL line %d: %s\n", __LINE__, #cond);		\
	}								\
} while (0)
#define CHECK_ERR(got, want) do {					\
	checks++;							\
	if ((got) != (want)) {						\
		failures++;						\
		printf("FAIL line %d: %s is %s, want %s\n", __LINE__,	\
		    #got, cncubin_strerror(got), cncubin_strerror(want)); \
	}								\
} while (0)

static const char ANSWER[] =
    "NVPTXIMG 1\nentry k1 4 8 16 32\nabcd\nentry k2 2 255 0 0\nxy\nend\n";
static const char PTX[] = ".version 8.7\n.target sm_120\n";

/* One cubin of the oracle layout, written by hand. */
static size_t
hand_cubin(uint8_t *out, size_t room, const char *arch, const char *version,
    const char *answer, size_t answer_len, const char *ptx, size_t ptx_len)
{
	char ptx_hex[65], code_hex[65];
	int n;

	cnfatbin_sha256_hex((const uint8_t *)ptx, ptx_len, ptx_hex);
	cnfatbin_sha256_hex((const uint8_t *)answer, answer_len, code_hex);
	n = snprintf((char *)out, room, "CUDA-NATIVE-CUBIN 2\narch=%s\n"
	    "ptx-version=%s\nptx-sha256=%s\ncode-sha256=%s\ncompiler=helper\n"
	    "opt-level=2\ndebug=1\nlineinfo=0\nptx-bytes=%zu\ncode-bytes=%zu\n"
	    "---\n", arch, version, ptx_hex, code_hex, ptx_len, answer_len);
	memcpy(out + n, answer, answer_len);
	memcpy(out + n + answer_len, ptx, ptx_len);
	return (size_t)n + answer_len + ptx_len;
}

static void
test_open_good(void)
{
	uint8_t buf[2048];
	struct cncubin_info info;
	size_t n = hand_cubin(buf, sizeof(buf), "sm_120a", "8.7", ANSWER,
	    sizeof(ANSWER) - 1, PTX, sizeof(PTX) - 1), total = 0;

	CHECK_ERR(cncubin_open(buf, n, &info), CNCUBIN_OK);
	CHECK(strcmp(info.arch, "sm_120a") == 0 && info.sm == 120 &&
	    info.suffix == 'a');
	CHECK(info.ptx_major == 8 && info.ptx_minor == 7);
	CHECK(strcmp(info.compiler, "helper") == 0 && info.opt_level == 2 &&
	    info.debug == 1 && info.lineinfo == 0);
	CHECK(info.ptx_bytes == sizeof(PTX) - 1 &&
	    info.code_bytes == sizeof(ANSWER) - 1);
	CHECK(memcmp(buf + info.ptx_offset, PTX, sizeof(PTX) - 1) == 0);
	CHECK(memcmp(buf + info.code_offset, ANSWER, sizeof(ANSWER) - 1) == 0);
	CHECK(info.ptx_offset == info.code_offset + info.code_bytes);
	CHECK_ERR(cncubin_total_size(buf, 1024, &total), CNCUBIN_OK);
	CHECK(total == n);
}

static void
test_write_roundtrip(void)
{
	struct cncubin_info info, back;
	uint8_t *out = NULL;
	size_t size = 0;

	memset(&info, 0, sizeof(info));
	snprintf(info.arch, sizeof(info.arch), "sm_121");
	snprintf(info.compiler, sizeof(info.compiler), "nvptx-compile");
	info.ptx_major = 9;
	info.ptx_minor = 0;
	info.opt_level = 3;
	CHECK_ERR(cncubin_write(&info, (const uint8_t *)ANSWER,
	    sizeof(ANSWER) - 1, (const uint8_t *)PTX, sizeof(PTX) - 1, &out,
	    &size), CNCUBIN_OK);
	CHECK(out != NULL && size == info.ptx_offset + info.ptx_bytes);
	CHECK_ERR(cncubin_open(out, size, &back), CNCUBIN_OK);
	CHECK(back.sm == 121 && back.suffix == 0 && back.ptx_major == 9 &&
	    back.opt_level == 3 && back.code_bytes == sizeof(ANSWER) - 1);
	CHECK(strcmp(back.ptx_sha256, info.ptx_sha256) == 0 &&
	    strcmp(back.code_sha256, info.code_sha256) == 0);
	free(out);
	/* A PTX-only cubin: no answer at all. */
	out = NULL;
	CHECK_ERR(cncubin_write(&info, NULL, 0, (const uint8_t *)PTX,
	    sizeof(PTX) - 1, &out, &size), CNCUBIN_OK);
	CHECK_ERR(cncubin_open(out, size, &back), CNCUBIN_OK);
	CHECK(back.code_bytes == 0 && back.ptx_bytes == sizeof(PTX) - 1);
	free(out);
}

/* The writer is asked for a cubin with this answer; it must refuse with the
 * error, and write nothing. */
static void
write_refused(struct cncubin_info *info, const char *answer,
    enum cncubin_error want, int ptx_len)
{
	uint8_t *out = NULL;
	size_t size = 0;

	CHECK_ERR(cncubin_write(info, (const uint8_t *)answer,
	    answer == NULL ? 0 : strlen(answer), (const uint8_t *)PTX,
	    (size_t)ptx_len, &out, &size), want);
	CHECK(out == NULL);
}

static void
test_write_refusals(void)
{
	struct cncubin_info info;

	memset(&info, 0, sizeof(info));
	snprintf(info.arch, sizeof(info.arch), "sm_120");
	snprintf(info.compiler, sizeof(info.compiler), "c");
	write_refused(&info, NULL, CNCUBIN_E_LIMIT, 0);	/* no PTX */
	info.opt_level = 4;
	write_refused(&info, NULL, CNCUBIN_E_LIMIT, 3);
	info.opt_level = 0;
	info.compiler[0] = '\0';
	write_refused(&info, NULL, CNCUBIN_E_LIMIT, 3);
	snprintf(info.compiler, sizeof(info.compiler), "c");
	snprintf(info.arch, sizeof(info.arch), "compute_120");
	write_refused(&info, NULL, CNCUBIN_E_ARCH, 3);
	/* what the reader would refuse is not written */
	snprintf(info.arch, sizeof(info.arch), "sm_120");
	write_refused(&info, "not an answer", CNCUBIN_E_ANSWER, 3);
	info.ptx_major = 65536;
	write_refused(&info, NULL, CNCUBIN_E_PTX_VERSION, 3);
	info.ptx_major = 8;
	snprintf(info.compiler, sizeof(info.compiler), "a\nb");
	write_refused(&info, NULL, CNCUBIN_E_HEADER, 3);
	snprintf(info.compiler, sizeof(info.compiler), "a\033]52;c");
	write_refused(&info, NULL, CNCUBIN_E_HEADER, 3);
}

/* A good cubin altered by one replacement; the reader must say why. */
static void
mutate(const char *from, const char *to, enum cncubin_error want, int line)
{
	uint8_t buf[2048], mut[2048];
	size_t n = hand_cubin(buf, sizeof(buf), "sm_120", "8.7", ANSWER,
	    sizeof(ANSWER) - 1, PTX, sizeof(PTX) - 1);
	struct cncubin_info info;
	size_t at, flen = strlen(from);
	enum cncubin_error got;

	for (at = 0; at + flen <= n; at++)
		if (memcmp(buf + at, from, flen) == 0)
			break;
	checks++;
	if (at + flen > n) {
		failures++;
		printf("FAIL line %d: %s is not in the cubin\n", line, from);
		return;
	}
	memcpy(mut, buf, at);
	memcpy(mut + at, to, strlen(to));
	memcpy(mut + at + strlen(to), buf + at + flen, n - at - flen);
	got = cncubin_open(mut, n - flen + strlen(to), &info);
	CHECK_ERR(got, want);
	if (got != want)
		printf("  (case at line %d)\n", line);
}

/* Each replacement of a good cubin, and the error the reader must name. */
static const struct {
	const char *from, *to;
	enum cncubin_error want;
} cases[] = {
#define CASE(from, to, want) { from, to, want },
#include "cncubin_cases.def"
#undef CASE
};

static void
test_open_refusals(void)
{
	uint8_t buf[2048];
	struct cncubin_info info;
	size_t n = hand_cubin(buf, sizeof(buf), "sm_120", "8.7", ANSWER,
	    sizeof(ANSWER) - 1, PTX, sizeof(PTX) - 1), cut, i;

	CHECK_ERR(cncubin_open(buf, 5, &info), CNCUBIN_E_SHORT);
	CHECK_ERR(cncubin_open((const uint8_t *)"CUDA-NATIVE-CUBIN 3\nxxxxxx",
	    27, &info), CNCUBIN_E_MAGIC);
	CHECK(!cncubin_has_magic(buf, 5) && cncubin_has_magic(buf, n));
	for (cut = 20; cut < n - 1; cut += 7) {
		enum cncubin_error e = cncubin_open(buf, cut, &info);

		CHECK(e != CNCUBIN_OK);
	}
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
		mutate(cases[i].from, cases[i].to, cases[i].want, (int)i);
}

/* The answer parser: the framing alone. */
static void
test_answer(void)
{
	struct cncubin_entry *list = NULL;
	size_t count = 0;
	static const char *const bad[] = {
		"NVPTXIMG 3\nend\n",
		"NVPTXIMG 1\n",
		/* version 2: the constant data and the module data region */
		"NVPTXIMG 2\n",
		"NVPTXIMG 2\nentry k 4 8 0 0\nabcd\nend\n",
		"NVPTXIMG 2\nentry k 4 8 0 0 3\nabcd\nxy\nend\n",
		"NVPTXIMG 2\nentry k 4 8 0 0 65537\nabcd\n\nend\n",
		"NVPTXIMG 1\nmodule 8 8 1\nvar t 0 8 0\n"
		    "entry k 4 8 0 0\nabcd\nend\n",
		"NVPTXIMG 2\nmodule 8 8\nvar t 0 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 0 8 1\nvar t 0 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 3 1\nvar t 0 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 4 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 16 8 2\nvar t 0 8 0\nvar u 4 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 0 8 5\n12345\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 0 8 8\n1234567\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 0 8 0\n",
		"NVPTXIMG 2\nmodule 8 8 2\nvar t 0 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 0 0 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 16 8 2\nvar t 0 8 0\nvar t 8 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 2147483648 8 1\nvar t 0 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 0 8 0 \n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 24 8 2\nvar t 0 16 0\nvar u 8 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 8 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 0 16 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 16 8 1\nvar t 4294967288 16 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 16 8 2\nvar u 8 8 0\nvar t 0 8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 2\nmodule 8 8 1\nvar t 0 -8 0\n"
		    "entry k 4 8 0 0 0\nabcd\n\nend\n",
		"NVPTXIMG 1\nend\nx",
		"NVPTXIMG 1\nentry k 4 8 0 0\nabc\nend\n",
		"NVPTXIMG 1\nentry k 4 8 0 0\nabcdX\nend\n",
		"NVPTXIMG 1\nentry k 0 8 0 0\n\nend\n",
		"NVPTXIMG 1\nentry k 4 256 0 0\nabcd\nend\n",
		"NVPTXIMG 1\nentry k 4 8 0\nabcd\nend\n",
		"NVPTXIMG 1\nentry k 4 8 -1 0\nabcd\nend\n",
		"NVPTXIMG 1\nentry k 4 8 0 0 extra\nabcd\nend\n",
		"NVPTXIMG 1\nentry k 4 8 0 99999999999\nabcd\nend\n",
		"NVPTXIMG 1\nentry k  4 8 0 0\nabcd\nend\n",
		"NVPTXIMG 1\nentry  4 8 0 0\nabcd\nend\n",
		"NVPTXIMG 1\nentry k 4 8 0 0\nabcd\nend",
		"NVPTXIMG 1\nbogus\nend\n",
		"",
	};
	size_t i;

	CHECK_ERR(cncubin_answer_entries((const uint8_t *)ANSWER,
	    sizeof(ANSWER) - 1, &list, &count), CNCUBIN_OK);
	CHECK(count == 2 && strcmp(list[0].name, "k1") == 0 &&
	    list[0].code_bytes == 4 && list[0].gprs == 8 &&
	    list[0].shared_bytes == 16 && list[0].local_bytes == 32);
	CHECK(strcmp(list[1].name, "k2") == 0 && list[1].gprs == 255);
	free(list);
	CHECK_ERR(cncubin_answer_entries((const uint8_t *)ANSWER,
	    sizeof(ANSWER) - 1, NULL, NULL), CNCUBIN_OK);
	CHECK_ERR(cncubin_answer_entries((const uint8_t *)"NVPTXIMG 1\nend\n",
	    15, &list, &count), CNCUBIN_OK);
	CHECK(count == 0);
	free(list);
	/* version 2: the region, the constant data, and both */
	{
		static const char v2[] = "NVPTXIMG 2\nmodule 16 8 2\n"
		    "var t 0 8 8\n12345678\nvar u 8 8 0\n"
		    "entry k1 4 8 0 0 3\nabcd\nxyz\n"
		    "entry k2 2 4 0 0 0\nab\n\nend\n";

		CHECK_ERR(cncubin_answer_entries((const uint8_t *)v2,
		    sizeof(v2) - 1, &list, &count), CNCUBIN_OK);
		CHECK(count == 2 && list[0].const_bytes == 3 &&
		    list[0].code_bytes == 4 && list[1].const_bytes == 0);
		free(list);
		CHECK_ERR(cncubin_answer_entries((const uint8_t *)
		    "NVPTXIMG 2\nend\n", 15, NULL, NULL), CNCUBIN_OK);
	}
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		CHECK_ERR(cncubin_answer_entries((const uint8_t *)bad[i],
		    strlen(bad[i]), NULL, NULL), CNCUBIN_E_ANSWER);
}

static void
test_arch(void)
{
	unsigned sm = 0;
	char suffix = 'z';

	CHECK(cncubin_parse_arch("sm_120", &sm, &suffix) == 0 && sm == 120 &&
	    suffix == 0);
	CHECK(cncubin_parse_arch("sm_121f", &sm, &suffix) == 0 && sm == 121 &&
	    suffix == 'f');
	CHECK(cncubin_parse_arch("sm_", &sm, &suffix) != 0);
	CHECK(cncubin_parse_arch("sm_1b", &sm, &suffix) != 0);
	CHECK(cncubin_parse_arch("compute_120", &sm, &suffix) != 0);
	CHECK(cncubin_parse_arch("sm_120a ", &sm, &suffix) != 0);
	CHECK(cncubin_parse_arch("", &sm, &suffix) != 0);
}

static void
test_errors(void)
{
	int e;

	for (e = 0; e < CNCUBIN_ERROR_COUNT; e++)
		CHECK(cncubin_strerror((enum cncubin_error)e)[0] != '\0');
	CHECK(strcmp(cncubin_strerror((enum cncubin_error)99),
	    "unknown cubin error") == 0);
}

int
main(void)
{
	test_open_good();
	test_write_roundtrip();
	test_write_refusals();
	test_open_refusals();
	test_answer();
	test_arch();
	test_errors();
	printf("%d checks, %d failures\n", checks, failures);
	return (failures == 0 ? 0 : 1);
}
