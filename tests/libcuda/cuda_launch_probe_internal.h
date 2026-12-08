/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_launch_probe_internal.h - what the units of the launch probe share:
 * the constants of the program, the structs that cross a unit, the state of
 * the run and the functions that more than one unit calls.
 *
 * The program is one program in several translation units, one per concern:
 * cuda_launch_probe.c (the main unit: the state and main()), 
 * cuda_launch_probe_options.c (the command line),
 * cuda_launch_probe_compile.c (the PTX and the compiler),
 * cuda_launch_probe_launch.c (the driver run),
 * cuda_launch_probe_runtime.c (the runtime run) and
 * cuda_launch_probe_report.c (the records and the summary).
 *
 * A function or a variable that one unit alone uses keeps its "static" and
 * stays in that unit; only what is shared is named here.
 */
#ifndef LIBCUDA_TEST_CUDA_LAUNCH_PROBE_INTERNAL_H_
#define LIBCUDA_TEST_CUDA_LAUNCH_PROBE_INTERNAL_H_

#include <stddef.h>

#include <cuda.h>

/* the version of the tool and the schema of its output */
#define SCHEMA_VERSION	1
#define VERSION_MAJOR	1
#define VERSION_MINOR	0
#define VERSION_PATCH	0
/* the defaults and the limits of the options */
#define DEFAULT_SM	120
#define DEFAULT_COUNT	(1u << 20)
#define BLOCK		256u
#define MAX_RECORDS	128
#define IMG_MAX		(1u << 20)
#define COMPILE_TIMEOUT_MS	60000
#define TIMEOUT_MAX_MS		3600000
#define DEFAULT_CUDART	"libcudart-native.so.13"

/* One step of one kernel: what the probe reports of it. */
struct record {
	char	kernel[16];
	char	step[24];
	char	status[8];	/* pass, fail or not-run */
	char	detail[400];
	double	ms;		/* < 0: no time */
};

/* The host side of a run: the buffers, the input and the 0xa5 output. */
struct run {
	const char	*name;
	const char	*ptx;		/* the text, with the target of this run */
	CUmodule	module;
	CUfunction	fn;
	CUdeviceptr	d_in, d_out;
	void		*h_in, *h_out;
	size_t		bytes;
};

/* The state of the run: the options, the records and the device. */
struct probe_state {
	int		json, jsonl, launch_only, cudart;
	const char	*cudart_path;
	const void	*rt_stub;
	int		device_index;
	unsigned	sm, count, timeout_ms;
	const char	*compiler;
	struct record	rec[MAX_RECORDS];
	int		nrec, nfail, nnotrun;
	char		gpu[128];
};

/* The state of the run: the main unit defines it, every unit reads it. */
extern struct probe_state P;

/*
 * The reporting: one record per step, printed in text or in jsonl, kept
 * for the summary and for the json document.
 */
int step(const char *kernel, const char *name, const char *status, double ms,
    const char *fmt, ...);
void finish(void);

/* The clock of the steps, in milliseconds. */
double now_ms(void);

#define PASS(k, n, ms, ...)	step(k, n, "pass", ms, __VA_ARGS__)
#define FAIL(k, n, ...)		step(k, n, "fail", -1.0, __VA_ARGS__)

/*
 * The compile step: the PTX of the two kernels, rewritten for the target of
 * this run, and the compiler that makes the image of it.
 */
int ptx_prepare(void);
const char *ptx_saxpy(void);
const char *ptx_revblock(void);
int run_compiler(const char *kernel, const char *ptx);

/*
 * The driver run: the device, the buffers, the launch and the check of the
 * data.  The runtime run uses the buffers and the check of saxpy too.
 */
int open_device(CUcontext *ctx);
int run_kernel(struct run *r, const char *entry, int is_float);
int setup_host(struct run *r, int is_float);
int verify_saxpy(const struct run *r, float a, float b);

/* The runtime run: saxpy through the runtime of the SDK. */
int cudart_run(void);

/* The command line. */
int parse_args(int argc, char **argv);

#endif /* LIBCUDA_TEST_CUDA_LAUNCH_PROBE_INTERNAL_H_ */
