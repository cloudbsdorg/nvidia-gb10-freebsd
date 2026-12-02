/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_monitor.c - the NVIDIA provider of the monitor: what the RM
 * reports about the GPU now.
 *
 * Every value comes from an RM control on the GPU's subdevice, all of them
 * from NVIDIA's open-gpu-kernel-modules 580.178.04 (MIT) headers:
 *
 *   NV2080_CTRL_CMD_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2
 *       the utilization of each engine, in percent, and the process that
 *       was active on it;
 *   NV2080_CTRL_CMD_FB_GET_INFO_V2
 *       the video memory: the total size and the free heap, in KiB;
 *   NV2080_CTRL_CMD_ECC_GET_CLIENT_EXPOSED_COUNTERS
 *       the ECC error counters;
 *   NV2080_CTRL_CMD_PERF_GET_CURRENT_PSTATE
 *       the performance state of the GPU.
 *
 * The clocks, the power and the temperature have no control in the MIT
 * headers, and the Xid errors are counted by the OS layer, not by the RM:
 * those values carry the reason they are not there (NVRM_R_NO_CONTROL).
 * Nothing is invented to fill them.
 */
#include <sys/param.h>

#include <stdlib.h>
#include <string.h>

#include <nvtypes.h>
#include <nvstatus.h>
#include <nvos.h>
#include <class/cl2080.h>
#include <ctrl/ctrl2080/ctrl2080ecc.h>
#include <ctrl/ctrl2080/ctrl2080gpumon.h>
#include <ctrl/ctrl2080/ctrl2080fb.h>
#include <ctrl/ctrl2080/ctrl2080perf.h>

#include "nvrm_internal.h"
#include "nvrm_rm_priv.h"

/* What an RM refusal means for a value: the control is not supported, or
 * it failed. */
static int
refusal_reason(NvU32 st)
{
	return (st == NV_ERR_NOT_SUPPORTED ? NVRM_R_RM_UNSUPPORTED :
	    NVRM_R_RM_FAILED);
}

/* The sample buffer of the perfmon control: the RM answers with the whole
 * ring, so the structure is large and lives on the heap. */
typedef NV2080_CTRL_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2_PARAMS
    perfmon_params;

/* The engines the perfmon sample names, in the order of enum nvrm_engine. */
static const unsigned sample_engines[NVRM_ENGINE__COUNT] = {
	NVRM_ENGINE_GRAPHICS,		/* gr */
	NVRM_ENGINE_MEMORY,		/* fb */
	NVRM_ENGINE_VIDEO_ENCODER,	/* nvenc */
	NVRM_ENGINE_VIDEO_DECODER	/* nvdec */
};

/* The utilization of one engine of one sample, and the process on it. */
static const NV2080_CTRL_PERF_GPUMON_ENGINE_UTIL_SAMPLE *
sample_engine(const perfmon_params *p, unsigned index, unsigned engine)
{
	switch (sample_engines[engine]) {
	case NVRM_ENGINE_GRAPHICS:
		return (&p->samples[index].gr);
	case NVRM_ENGINE_MEMORY:
		return (&p->samples[index].fb);
	case NVRM_ENGINE_VIDEO_ENCODER:
		return (&p->samples[index].nvenc);
	default:
		return (&p->samples[index].nvdec);
	}
}

/*
 * The newest sample of the ring: the one with the largest timestamp.  The
 * ring is written by the GSP, which keeps its own tracker; the timestamp is
 * what says which entry is the last one.
 */
static int
newest_sample(const perfmon_params *p, unsigned *index)
{
	uint64_t newest = 0;
	unsigned i, found = 0;

	for (i = 0; i < NV2080_CTRL_PERF_GPUMON_SAMPLE_COUNT_PERFMON_UTIL; i++) {
		if (p->samples[i].base.timeStamp == 0)
			continue;
		if (!found || p->samples[i].base.timeStamp > newest) {
			newest = p->samples[i].base.timeStamp;
			*index = i;
			found = 1;
		}
	}
	return (found);
}

/* The utilization of one engine, in percent. */
static uint64_t
engine_percent(const NV2080_CTRL_PERF_GPUMON_ENGINE_UTIL_SAMPLE *s)
{
	/* The RM counts in hundredths of a percent. */
	return ((uint64_t)s->util / 100);
}

/*
 * Read the perfmon samples: the utilization of every engine and the
 * process that was active on it.  The samples are kept in the GPU, so the
 * process list does not have to ask the RM a second time.
 */
static int
read_samples(nvrm_gpu *g, nvrm_monitor_stats *out)
{
	perfmon_params *p;
	unsigned index, e;
	NvU32 st;

	/* out may be NULL: the caller only wants the cache.  The cache is
	 * dropped first: a failed or empty read must not leave the sample of
	 * an earlier reading behind to be reported as the current one. */
	g->mon.valid = 0;
	g->mon.reason = NVRM_R_NOT_QUERIED;

	p = NVRM_CALLOC(1, sizeof(*p));
	if (p == NULL)
		return (NVRM_E_NOMEM);
	p->type = NV2080_CTRL_GPUMON_SAMPLE_TYPE_PERFMON_UTIL;
	p->bufSize = NV2080_CTRL_PERF_GPUMON_PERFMON_UTIL_BUFFER_SIZE;
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2, p,
	    sizeof(*p));
	if (st != NV_OK) {
		int reason = refusal_reason(st);

		if (out != NULL)
			for (e = 0; e < NVRM_ENGINE__COUNT; e++)
				nvrm_monitor_unavail(&out->utilization[e],
				    reason, NVRM_S_RM);
		g->mon.reason = reason;
		free(p);
		return (NVRM_OK);
	}
	if (!newest_sample(p, &index)) {
		/* The ring is empty: the GSP has not sampled yet. */
		if (out != NULL)
			for (e = 0; e < NVRM_ENGINE__COUNT; e++)
				nvrm_monitor_unavail(&out->utilization[e],
				    NVRM_R_NO_SAMPLE, NVRM_S_RM);
		g->mon.reason = NVRM_R_NO_SAMPLE;
		free(p);
		return (NVRM_OK);
	}
	for (e = 0; e < NVRM_ENGINE__COUNT; e++) {
		const NV2080_CTRL_PERF_GPUMON_ENGINE_UTIL_SAMPLE *s =
		    sample_engine(p, index, e);
		uint64_t percent = engine_percent(s);

		if (out != NULL)
			nvrm_monitor_set(&out->utilization[e], percent,
			    NVRM_S_RM);
		g->mon.util[e] = percent;
		g->mon.pid[e] = s->procId == NV2080_GPUMON_PID_INVALID ? 0 :
		    (int32_t)s->procId;
	}
	g->mon.valid = 1;
	g->mon.reason = NVRM_R_NONE;
	free(p);
	return (NVRM_OK);
}

/* The video memory: the total size and the free heap. */
static int
read_memory(nvrm_gpu *g, nvrm_monitor_stats *out)
{
	NV2080_CTRL_FB_GET_INFO_V2_PARAMS p;
	NvU32 st;
	uint64_t total_kb, free_kb;

	memset(&p, 0, sizeof(p));
	p.fbInfoListSize = 2;
	p.fbInfoList[0].index = NV2080_CTRL_FB_INFO_INDEX_TOTAL_RAM_SIZE;
	p.fbInfoList[1].index = NV2080_CTRL_FB_INFO_INDEX_HEAP_FREE;
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_FB_GET_INFO_V2, &p, sizeof(p));
	if (st != NV_OK) {
		int reason = refusal_reason(st);

		nvrm_monitor_unavail(&out->memory_total, reason, NVRM_S_RM);
		nvrm_monitor_unavail(&out->memory_used, reason, NVRM_S_RM);
		nvrm_monitor_unavail(&out->memory_free, reason, NVRM_S_RM);
		return (NVRM_OK);
	}
	total_kb = p.fbInfoList[0].data;
	free_kb = p.fbInfoList[1].data;
	if (free_kb > total_kb) {
		/* The two numbers contradict each other: the used memory
		 * would be a guess, so it is not reported. */
		nvrm_monitor_unavail(&out->memory_total, NVRM_R_VALUE_UNUSABLE,
		    NVRM_S_RM);
		nvrm_monitor_unavail(&out->memory_used, NVRM_R_VALUE_UNUSABLE,
		    NVRM_S_RM);
		nvrm_monitor_unavail(&out->memory_free, NVRM_R_VALUE_UNUSABLE,
		    NVRM_S_RM);
		return (NVRM_OK);
	}
	nvrm_monitor_set(&out->memory_total, total_kb * 1024, NVRM_S_RM);
	nvrm_monitor_set(&out->memory_free, free_kb * 1024, NVRM_S_RM);
	nvrm_monitor_set(&out->memory_used, (total_kb - free_kb) * 1024,
	    NVRM_S_RM);
	return (NVRM_OK);
}

/* The ECC error counters. */
static int
read_ecc(nvrm_gpu *g, nvrm_monitor_stats *out)
{
	NV2080_CTRL_ECC_GET_CLIENT_EXPOSED_COUNTERS_PARAMS c;
	NvU32 st;

	memset(&c, 0, sizeof(c));
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_ECC_GET_CLIENT_EXPOSED_COUNTERS, &c, sizeof(c));
	if (st != NV_OK) {
		int reason = refusal_reason(st);

		nvrm_monitor_unavail(&out->ecc_corrected, reason, NVRM_S_RM);
		nvrm_monitor_unavail(&out->ecc_uncorrected, reason, NVRM_S_RM);
		return (NVRM_OK);
	}
	nvrm_monitor_set(&out->ecc_corrected,
	    c.sramCorrectedUnique + c.dramCorrectedTotal, NVRM_S_RM);
	nvrm_monitor_set(&out->ecc_uncorrected,
	    c.sramParityUncorrectedUnique + c.sramSecDedUncorrectedUnique +
	    c.dramUncorrectedTotal, NVRM_S_RM);

	/* The volatile counts (NV2080_CTRL_CMD_ECC_GET_VOLATILE_COUNTS) are
	 * not read: they may overlap the exposed counters above, and adding
	 * them could count one error twice. */
	return (NVRM_OK);
}

/* The performance state of the GPU. */
static int
read_pstate(nvrm_gpu *g, nvrm_monitor_stats *out)
{
	NV2080_CTRL_PERF_GET_CURRENT_PSTATE_PARAMS p;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	st = nvrm_rm_control(g->be, g->subdevice,
	    NV2080_CTRL_CMD_PERF_GET_CURRENT_PSTATE, &p, sizeof(p));
	if (st != NV_OK) {
		int reason = refusal_reason(st);

		nvrm_monitor_unavail(&out->pstate, reason, NVRM_S_RM);
		return (NVRM_OK);
	}
	nvrm_monitor_set(&out->pstate, p.currPstate, NVRM_S_RM);
	return (NVRM_OK);
}

int
nvrm_rm_gpu_monitor(nvrm_gpu *g, nvrm_monitor_stats *out)
{
	int rc;

	rc = read_samples(g, out);
	if (rc != NVRM_OK)
		return (rc);
	(void)read_memory(g, out);
	(void)read_ecc(g, out);
	(void)read_pstate(g, out);

	/* The clocks, the power and the temperature: the MIT headers hold no
	 * control that reports them, so the values are not there. */
	/* CPD-OFF -- one unavailable value per member, as the device information's */
	nvrm_monitor_unavail(&out->clock_sm, NVRM_R_NO_CONTROL, NVRM_S_RM);
	nvrm_monitor_unavail(&out->clock_memory, NVRM_R_NO_CONTROL, NVRM_S_RM);
	nvrm_monitor_unavail(&out->clock_video, NVRM_R_NO_CONTROL, NVRM_S_RM);
	nvrm_monitor_unavail(&out->power_draw, NVRM_R_NO_CONTROL, NVRM_S_RM);
	nvrm_monitor_unavail(&out->power_limit, NVRM_R_NO_CONTROL, NVRM_S_RM);
	nvrm_monitor_unavail(&out->temperature_gpu, NVRM_R_NO_CONTROL,
	    NVRM_S_RM);
	nvrm_monitor_unavail(&out->temperature_memory, NVRM_R_NO_CONTROL,
	    NVRM_S_RM);
	/* The Xid errors are counted by the OS layer (the driver logs them);
	 * the RM does not keep them. */
	nvrm_monitor_unavail(&out->xid_last, NVRM_R_OS_NOT_REPORTED, NVRM_S_OS);
	nvrm_monitor_unavail(&out->xid_count, NVRM_R_OS_NOT_REPORTED, NVRM_S_OS);
	/* CPD-ON */
	return (NVRM_OK);
}

/*
 * The processes: the ones the perfmon sample saw on an engine.  A process
 * that was on several engines is one entry, on the engine where it was
 * busiest.
 */
int
nvrm_rm_gpu_processes(nvrm_gpu *g, nvrm_monitor_process *list, unsigned max,
    unsigned *count, int *reason)
{
	unsigned e, i, n = 0;

	*count = 0;
	/* The processes come from the perfmon sample: read it when nobody
	 * has read it yet. */
	if (!g->mon.valid) {
		int rc = read_samples(g, NULL);

		if (rc != NVRM_OK)
			return (rc);
	}
	if (reason != NULL)
		*reason = g->mon.reason;
	if (g->mon.reason == NVRM_R_RM_FAILED)
		return (NVRM_E_IO);	/* a failure is not an empty list */
	if (!g->mon.valid)
		return (NVRM_OK);
	for (e = 0; e < NVRM_ENGINE__COUNT && n < max; e++) {
		int32_t pid = g->mon.pid[e];

		if (pid == 0)
			continue;
		/* One entry per process: the busiest engine wins. */
		for (i = 0; i < n; i++)
			if (list[i].pid == pid)
				break;
		if (i < n) {
			if (g->mon.util[e] > list[i].utilization.value) {
				list[i].engine = e;
				nvrm_monitor_set(&list[i].utilization,
				    g->mon.util[e], NVRM_S_RM);
			}
			continue;
		}
		list[n].pid = pid;
		list[n].engine = e;
		nvrm_monitor_set(&list[n].utilization, g->mon.util[e], NVRM_S_RM);
		nvrm_monitor_process_name(pid, list[n].name,
		    sizeof(list[n].name));
		n++;
	}
	*count = n;
	return (NVRM_OK);
}
