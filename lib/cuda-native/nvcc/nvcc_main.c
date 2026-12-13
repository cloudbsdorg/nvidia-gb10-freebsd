/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_main.c - nvcc of the cuda-native SDK: read the command line, then
 * either answer --help or --version, or run the job with clang.  See nvcc(1).
 */

#include "nvcc.h"

int
main(int argc, char **argv)
{
	struct nvcc_job job;
	struct nvcc_env env;

	nvcc_job_init(&job);
	nvcc_parse(argc, argv, &job);
	if (job.help) {
		nvcc_print_help(stdout);
		return (0);
	}
	if (job.version) {
		nvcc_print_version(job.json);
		return (0);
	}
	if (job.json)
		nvcc_fail("--json belongs to --version; use nvcc --version --json");
	nvcc_env_init(&env, argv[0]);
	nvcc_arch_finish(&job, env.sdk);
	if (job.verbose)
		nvcc_verbose_record(&job, &env);
	if (job.ninputs == 0)
		nvcc_fail("no input file; give a source file, or nvcc --help");
	nvcc_clang_find(&env);
	return (nvcc_run_job(&job, &env));
}
