/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test.c - the modes of the program: the usage, the directory of the
 * helper scripts and the order of the checks.
 *
 * The concerns of the program are one file each: the module calls before
 * the library is initialized (launch_test_preinit.c), the PTX scan
 * (launch_test_scan.c), the compiler seam (launch_test_compiler.c), the
 * nvrm launch backend (launch_test_nvrm.c), the module API on the fake
 * backend (launch_test_module.c), the launch of a kernel
 * (launch_test_launch.c), a launch in flight (launch_test_concurrency.c)
 * and the shape of a kernel (launch_test_kernel_shape.c).  What they share
 * is in launch_test_internal.h.
 *
 * The library sources are compiled into this program (CUDA_NATIVE_TESTING),
 * so the tests reach the internal seams: the executor of the fake backend,
 * the scan, the parser of the compiler's answer and the nvrm launch ops.
 *
 * Usage: launch_test preinit | main
 * "preinit" runs in a process of its own: it needs a library that was never
 * initialized.  Each negative case names the error path it drives.
 */
#include <sys/stat.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "t_shared.h"
#include "launch_test_internal.h"

/* The directory of the helper scripts of the compiler seam. */
char helper_dir[512];

/* The helper directory is flat: its files, then it. */
static void
remove_helpers(void)
{
	char path[1100];
	struct dirent *e;
	DIR *d = opendir(helper_dir);

	while (d != NULL && (e = readdir(d)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		snprintf(path, sizeof(path), "%s/%s", helper_dir, e->d_name);
		unlink(path);
	}
	if (d != NULL)
		closedir(d);
	rmdir(helper_dir);
}

int
main(int argc, char **argv)
{
	const char *tmp = getenv("TMPDIR");

	if (argc < 2) {
		fprintf(stderr, "usage: launch_test preinit|main\n");
		return (2);
	}
	if (strcmp(argv[1], "preinit") == 0) {
		check_preinit();
		return (t_done("launch_test preinit"));
	}
	if (tmp == NULL || *tmp != '/') {
		fprintf(stderr, "launch_test: TMPDIR must be absolute\n");
		return (2);
	}
	snprintf(helper_dir, sizeof(helper_dir), "%s/launch-test.XXXXXX", tmp);
	if (mkdtemp(helper_dir) == NULL) {
		perror("mkdtemp");
		return (2);
	}
	check_names_and_errors();
	check_scan();
	check_scan_refusals();
	check_code_parse();
	check_compiler();
	check_nvrm_launch();
	check_module_api();
	check_no_backend();
	check_launch_in_flight();
	check_kernel_shape();
	remove_helpers();
	return (t_done("launch_test"));
}
