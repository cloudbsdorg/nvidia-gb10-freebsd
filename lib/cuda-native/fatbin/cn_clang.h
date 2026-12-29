/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cn_clang.h - how the C tools of the SDK find its compiler.
 *
 * The order is the one of tools/cuda-native-clang.sh, which the shell tools
 * use: CUDA_NATIVE_CLANG unless the process is setuid or setgid, then
 * /usr/bin/clang++ when it lists the nvptx64 target, then the clang++ of the
 * ports packages llvm21, llvm22 and llvm23 (lowest major first) that lists
 * it and accepts the CUDA version in the SDK headers. The test suite compares the two.
 */

#ifndef CN_CLANG_H
#define CN_CLANG_H

#include <limits.h>
#include <stddef.h>

/* The lowest clang major version the SDK accepts. */
#define CN_CLANG_MIN_MAJOR 21

/* The clang the SDK found, with its version as numbers. */
struct cn_clang {
	char path[PATH_MAX];	/* the clang++ that was chosen */
	char version[64];	/* the text, for example "21.1.8" */
	int major;
	int minor;
	int patch;
};

/*
 * Why the search ended.  CN_CLANG_OK is zero; the others name the cause so a
 * caller can print its own message or the remedy text of cn_clang_fix().
 */
enum cn_clang_result {
	CN_CLANG_OK = 0,
	CN_CLANG_NONE,		/* no compatible NVPTX compiler */
	CN_CLANG_TOO_OLD,	/* the chosen clang is older than the minimum */
	CN_CLANG_UNREADABLE	/* the version text of the clang is not read */
};

/*
 * Find the compiler.  On any result the field path names the last candidate
 * that was looked at (empty when there was none).
 */
enum cn_clang_result cn_clang_find(struct cn_clang *out);

/* The one remedy text every refusal ends with. */
const char *cn_clang_fix(void);

/*
 * The one-line refusal for a result other than CN_CLANG_OK, in the buffer
 * the caller gives.
 */
void cn_clang_describe(enum cn_clang_result result, const struct cn_clang *found,
    char *buf, size_t size);

#endif /* CN_CLANG_H */
