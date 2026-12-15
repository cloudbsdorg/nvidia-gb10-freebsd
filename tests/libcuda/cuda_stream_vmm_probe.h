/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_stream_vmm_probe.h - what the three files of cuda_stream_vmm_probe
 * share: the run's settings, the state its two parts hold and the reporting
 * calls.
 */
#ifndef CUDA_STREAM_VMM_PROBE_H_
#define CUDA_STREAM_VMM_PROBE_H_

#include <stddef.h>
#include <stdio.h>

#include <cuda.h>

#define SCHEMA_VERSION	1
#define VERSION_MAJOR	1
#define VERSION_MINOR	0
#define VERSION_PATCH	0
#define TOOL_NAME	"cuda-stream-vmm-probe"
#define DEFAULT_SM	120
#define SM_MIN		50
#define SM_MAX		999
#define DEVICE_MAX	63
#define DEFAULT_COUNT	(1u << 20)
#define COUNT_MAX	(1u << 26)
#define BLOCK		256u
#define DETAIL_MAX	400
/* the output before the kernel: an unwritten element shows */
#define FILL_BYTE	0xa5
#define SAXPY_A		1.5f
#define SAXPY_B		(-0.25f)
#define USEC_PER_MS	1000.0
#define NSEC_PER_MS	1e6
#define MSEC_PER_SEC	1e3

#define PTX_MAX		2048

enum probe_exit {
	PROBE_EXIT_OK = 0,
	PROBE_EXIT_STEP_FAILED = 1,
	PROBE_EXIT_USAGE = 2
};

enum status { ST_PASS, ST_FAIL, ST_NOT_RUN };

/* The settings and the counts of this run. */
struct probe {
	int		launch_only;
	unsigned	device_index, sm, count;
	const char	*compiler;
	int		passed, failed, not_run;
	char		gpu[128];
	char		ptx[PTX_MAX];
};
extern struct probe P;

/* Everything the two parts hold, so one cleanup can undo it in order. */
typedef struct state {
	CUcontext	ctx;
	CUmodule	module;
	CUfunction	fn;
	CUstream	sa, sb;
	CUevent		ev_start, ev_done, ev_end;
	CUdeviceptr	d_in, d_a, d_b, d_c;
	float		*h_in, *h_out;
	size_t		bytes;
	CUdeviceptr	va;		/* the reserved range, 0 when none */
	size_t		va_size;
	CUmemGenericAllocationHandle phys;
	int		have_phys, mapped;
} state;

/* the reporting (cuda_stream_vmm_report.c) */
int step(const char *kernel, const char *name, enum status st, double ms,
    const char *fmt, ...) __attribute__((format(printf, 5, 6)));
int cu_fail(const char *kernel, const char *what, CUresult r);
void finish(void);
double now_ms(void);

/* the steps (cuda_stream_vmm_steps.c) */
int open_device(state *s);
int run_parts(state *s);
void cleanup(state *s);

#define PASS(k, n, ms, ...)	step(k, n, ST_PASS, ms, __VA_ARGS__)
#define FAIL(k, n, ...)		step(k, n, ST_FAIL, -1.0, __VA_ARGS__)

/* A call that must succeed: otherwise the step is a FAIL record and the
 * function returns 0. */
#define TRY(k, name, expr) do { \
	CUresult r_ = (expr); \
	if (r_ != CUDA_SUCCESS) \
		return (cu_fail(k, name, r_)); \
} while (0)
/* The same, and the step passes with its detail when the call did. */
#define CALL(k, name, expr, ...) do { \
	TRY(k, name, expr); \
	PASS(k, name, -1.0, __VA_ARGS__); \
} while (0)

#endif /* CUDA_STREAM_VMM_PROBE_H_ */
