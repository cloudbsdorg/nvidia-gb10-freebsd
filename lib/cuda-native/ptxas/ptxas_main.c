/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptxas_main.c - the cuda-native ptxas.  It reads PTX and writes a
 * cuda-native cubin: the code nvptx-compile made of it, and the PTX.  See
 * nvptxas(1).  Exit: 0 done, 1 a step failed (a helper that refuses the PTX
 * among them), 2 the command line was refused.
 */
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "ptxas.h"

const char *program_name = "nvptxas";

/* Time: O(1).  Space: O(1). */
void
ptxas_fail(int status, const char *fmt, ...)
{
	va_list ap;

	fflush(stdout);
	fprintf(stderr, "%s: ", ptxas_name);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(status);
}

int
main(int argc, char **argv)
{
	struct ptxas_options options;
	const char *slash = argc > 0 ? strrchr(argv[0], '/') : NULL;

	if (argc > 0)
		program_name = slash != NULL ? slash + 1 : argv[0];
	/* A helper that stops reading its input must not kill us. */
	signal(SIGPIPE, SIG_IGN);
	ptxas_parse(argc, argv, &options);
	if (options.help) {
		ptxas_usage(stdout);
		return 0;
	}
	if (options.version) {
		ptxas_print_version(options.version_json);
		return 0;
	}
	ptxas_assemble(&options);
	return 0;
}
