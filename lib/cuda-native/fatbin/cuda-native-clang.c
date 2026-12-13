/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda-native-clang.c - print the clang the SDK is built by and for; see
 * cuda-native-clang(1).  It is the user-visible face of cn_clang.c, the
 * search the C tools share.
 */

#include <stdio.h>
#include <string.h>

#include "cn_clang.h"
#include "cntool.h"

#define TOOL_NAME "cuda-native-clang"
#define EXIT_REFUSED 2

static void
usage(FILE *stream)
{
	fprintf(stream,
	    "usage: %s [--json]\n"
	    "       %s -h|--help\n"
	    "Print the clang++ the cuda-native SDK uses: CUDA_NATIVE_CLANG, "
	    "then /usr/bin/clang++, then /usr/local/llvm21, llvm22 and llvm23, "
	    "the first that lists the nvptx64 target.\n"
	    "Exit: 0 found, 2 refused or bad usage.\n",
	    TOOL_NAME, TOOL_NAME);
}

/* Time: O(path length).  Space: O(1). */
static void
print_json(const struct cn_clang *c)
{
	fputs("{\"tool\":\"" TOOL_NAME "\",\"path\":", stdout);
	cntool_json_escape(stdout, c->path);
	fputs(",\"version\":", stdout);
	cntool_json_escape(stdout, c->version);
	printf(",\"major\":%d,\"minor\":%d,\"patch\":%d,\"min_major\":%d}\n",
	    c->major, c->minor, c->patch, CN_CLANG_MIN_MAJOR);
}

int
main(int argc, char **argv)
{
	struct cn_clang c;
	enum cn_clang_result res;
	char text[PATH_MAX + 512];
	int json = 0;

	if (argc == 2 && (strcmp(argv[1], "-h") == 0 ||
	    strcmp(argv[1], "--help") == 0)) {
		usage(stdout);
		return (0);
	}
	if (argc == 2 && strcmp(argv[1], "--json") == 0)
		json = 1;
	else if (argc != 1) {
		usage(stderr);
		return (EXIT_REFUSED);
	}
	res = cn_clang_find(&c);
	if (res != CN_CLANG_OK) {
		cn_clang_describe(res, &c, text, sizeof(text));
		cntool_fail(TOOL_NAME, EXIT_REFUSED, "%s", text);
	}
	if (json)
		print_json(&c);
	else
		printf("%s\n", c.path);
	return (0);
}
