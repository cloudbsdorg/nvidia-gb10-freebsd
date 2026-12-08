/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test_internal.h - what the units of the launch test share: the
 * PTX text of the tests, the directory of the helper scripts, the state of
 * the fake backend and the checks that more than one unit calls.
 *
 * The program is one program in several translation units, one per
 * concern: launch_test.c (the modes and the order of the checks),
 * launch_test_preinit.c (the module calls before the library is
 * initialized), launch_test_scan.c (the PTX scan),
 * launch_test_compiler.c (the compiler seam), launch_test_nvrm.c (the nvrm
 * launch backend), launch_test_module.c (the module API on the fake
 * backend), launch_test_launch.c (the launch of a kernel),
 * launch_test_concurrency.c (a launch in flight) and
 * launch_test_kernel_shape.c (the shape of a kernel).
 *
 * Every unit includes t_shared.h, so the checks of every unit count into
 * the same total, and the program links t_counters.c.  A function or a
 * variable that one unit alone uses keeps its "static" and stays in that
 * unit; only what is shared is named here.
 */
#ifndef LIBCUDA_TEST_LAUNCH_TEST_INTERNAL_H_
#define LIBCUDA_TEST_LAUNCH_TEST_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

#include <cuda.h>

/* t.h's t_done is a static function: every unit of this program has its
 * own copy of it, and a copy that no code of the unit calls is a warning
 * the build must not have.  The unit that owns main() prints the summary
 * of the run with it; the other units make this one reference instead. */
#define LAUNCH_TEST_T_DONE_IS_USED()	((void)&t_done)

/* A launch of a kernel: the call of the driver, with the shape of the grid
 * and of the block, and the list of the packed parameters. */
#define LAUNCH(f, gx, gy, gz, bx, by, bz, sh, st, kp, ex)                  \
	cuLaunchKernel(f, gx, gy, gz, bx, by, bz, sh, st, kp, ex)

/* A launch of one thread, with the parameters of the kernel. */
#define OK_LAUNCH(f, kp) LAUNCH(f, 1, 1, 1, 1, 1, 1, 0, NULL, kp, NULL)

/* The PTX text of the tests: three kernels, two globals of its own and a
 * reference to a global of another module. */
extern const char vecadd_ptx[];

/* The directory of the helper scripts of the compiler seam: the unit that
 * ends the run makes it, the compiler unit writes into it. */
extern char helper_dir[];

/* What the module tests share: a context, a module and its functions. */
struct launch_fx {
	CUcontext ctx, ctx2;
	CUmodule m;
	CUfunction f, fnoargs, fpacked;
	CUdeviceptr da, db, dc;
	uint64_t pa, pb, pc;
	uint32_t pn;
	void *kp[4];
};
extern struct launch_fx fx;

/* The recording of the fake executor: what the launch that reached the
 * backend looked like. */
struct launch_seen {
	unsigned calls;
	unsigned grid[3], block[3], shared;
	size_t param_bytes;
	unsigned char params[64];
	int run_vecadd;
	CUresult result;
};
extern struct launch_seen seen;

/* Load a module: the tests of the module, of the launch in flight and of
 * the shape of a kernel load one. */
CUmodule load(const char *text);

/* The checks of the program, one per concern.  The unit that ends the run
 * calls them, in the order of the modes. */
void check_preinit(void);
void check_names_and_errors(void);
void check_scan(void);
void check_scan_refusals(void);
void check_code_parse(void);
void check_compiler(void);
void check_nvrm_launch(void);
void check_module_api(void);
void check_no_backend(void);
void check_launch_in_flight(void);
void check_kernel_shape(void);

/* The checks of the launch, called by the driver of the module API. */
void check_vecadd(void);
void check_param_layouts(void);
void check_param_refusals(void);
void check_config_refusals(void);

#endif
