/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <nvrm/nvrm_monitor.h> - what a GPU is doing now: utilization, memory,
 * clocks, power, temperature, ECC, Xid errors and the processes on it.
 * See nvrm_monitor(3).
 *
 * The monitor is a provider capability, not a vendor one: the provider
 * registry fills these values, the NVIDIA provider (the RM backend) is the
 * first one, and the fake provider (NVRM_BACKEND=fake) is the one the tests
 * use.  A value is either available or carries the reason it is not; nothing
 * is ever a made-up number.
 *
 * The statistics are a snapshot: nvrm_monitor_query() asks the provider once
 * and fills the structure.  The units are named in the members below.
 *
 * Threads and fork: a context and its devices are not safe for concurrent
 * use (see nvrm(3)); use one context per thread.  After fork() the child
 * must not use a context except to call nvrm_close().
 */
#ifndef _NVRM_NVRM_MONITOR_H_
#define _NVRM_NVRM_MONITOR_H_

#include <sys/types.h>
#include <stdint.h>
#include <stdio.h>

#include <nvrm/nvrm.h>

/* The monitor interface: API minor 1 of the monitor itself (the library's
 * symbol version is NVRM_2.2). */
#define NVRM_MONITOR_API_MAJOR	1
#define NVRM_MONITOR_API_MINOR	0

/* The engines a utilization sample names.  The order is the order of
 * nvrm_engine_name(); a new engine is appended, never reordered. */
enum nvrm_engine {
	NVRM_ENGINE_GRAPHICS = 0,	/* the graphics and compute engines */
	NVRM_ENGINE_MEMORY,		/* the memory (frame buffer) engine */
	NVRM_ENGINE_VIDEO_ENCODER,
	NVRM_ENGINE_VIDEO_DECODER,
	NVRM_ENGINE__COUNT
};

/* The processes a provider saw on one GPU. */
#define NVRM_MONITOR_MAX_PROCESSES	64

typedef struct nvrm_monitor_stats {
	/* The share of the time each engine was busy, in percent (0 to 100).
	 * The graphics engine carries the graphics and the compute work
	 * together; a provider that cannot tell them apart says so. */
	nvrm_u64	utilization[NVRM_ENGINE__COUNT];
	/* The video memory of the GPU, in bytes. */
	nvrm_u64	memory_total;
	nvrm_u64	memory_used;
	nvrm_u64	memory_free;
	/* The clock frequencies, in MHz. */
	nvrm_u64	clock_sm;
	nvrm_u64	clock_memory;
	nvrm_u64	clock_video;
	/* The power, in milliwatts. */
	nvrm_u64	power_draw;
	nvrm_u64	power_limit;
	/* The temperatures, in degrees Celsius. */
	nvrm_u64	temperature_gpu;
	nvrm_u64	temperature_memory;
	/* The ECC error counts, since the counters were last cleared. */
	nvrm_u64	ecc_corrected;
	nvrm_u64	ecc_uncorrected;
	/* The Xid errors the driver saw: the number of the last one (0 when
	 * there was none) and how many there were. */
	nvrm_u64	xid_last;
	nvrm_u64	xid_count;
	/* The performance state of the GPU, as the provider numbers it. */
	nvrm_u64	pstate;
} nvrm_monitor_stats;

typedef struct nvrm_monitor_process {
	int32_t		pid;		/* the process, 0 when unknown */
	uint32_t	engine;		/* enum nvrm_engine it was active on */
	nvrm_u64	utilization;	/* percent, 0 to 100 */
	char		name[NVRM_STR_MAX];	/* its name, empty when unknown */
} nvrm_monitor_process;

/*
 * Read the statistics of one GPU.  Returns NVRM_OK, or an enum nvrm_error.
 * Every value the provider could not read keeps its reason; a provider with
 * no monitor at all leaves every value unavailable and returns
 * NVRM_E_NOTSUP.
 */
int	nvrm_monitor_query(const nvrm_device *dev, nvrm_monitor_stats *out);

/*
 * The processes the provider saw on one GPU.  Returns NVRM_OK, or an enum
 * nvrm_error.  *count is the number of processes filled (never more than
 * max); *reason is an enum nvrm_reason: NVRM_R_NONE when there are
 * processes, and why there are none when there are not.  A provider that
 * failed to read returns NVRM_E_IO, not an empty list.  list may be NULL
 * only when max is 0; otherwise NVRM_E_INVAL.
 */
int	nvrm_monitor_processes(const nvrm_device *dev,
	    nvrm_monitor_process *list, unsigned max, unsigned *count,
	    int *reason);

/* The name of an engine, or NULL when the index is out of range. */
const char *nvrm_engine_name(unsigned index);

/*
 * The JSON output of the monitor (schema gpu-smi.v1).  Each returns 0, or
 * -1 when the stream failed.  The document and the sample return
 * NVRM_MONITOR_JSON_PROVIDER when the provider failed to read a GPU: nothing
 * of that record is written, and the caller reports the failure.
 *
 * nvrm_monitor_json_document() prints one document with every GPU.
 * nvrm_monitor_json_header() prints the header of a stream,
 * nvrm_monitor_json_sample() one sample (the statistics read now) of a
 * stream, and nvrm_monitor_json_end() the record that closes it.
 * nvrm_monitor_json_error() prints the record of a failure.
 * nvrm_monitor_json_schema() prints the schema of every one of them.
 */
#define NVRM_MONITOR_JSON_PROVIDER	(-2)

int	nvrm_monitor_json_document(const nvrm_ctx *ctx, FILE *fp);
int	nvrm_monitor_json_header(const nvrm_ctx *ctx, FILE *fp);
int	nvrm_monitor_json_sample(const nvrm_ctx *ctx, FILE *fp,
	    unsigned long seq);
int	nvrm_monitor_json_end(unsigned count, FILE *fp);
int	nvrm_monitor_json_error(const char *code, const char *message,
	    FILE *fp);
int	nvrm_monitor_json_schema(FILE *fp);

#endif /* _NVRM_NVRM_MONITOR_H_ */
