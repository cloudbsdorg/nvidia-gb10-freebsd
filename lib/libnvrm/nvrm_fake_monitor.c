/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_monitor.c - the fake backend's monitor provider: the statistics
 *   and the process list of a profile.
 */

#include <string.h>

#include "nvrm_fake_priv.h"

/* ---- the monitor (the fake provider) ----------------------------------- */

/*
 * The monitor of the fake backend: the values of the profile.  The fake
 * stands in for the NVIDIA provider, so its values are reported as coming
 * from the RM; they are made-up examples, not measurements.
 */
static unsigned
fake_monitor_flags(const fake_profile *p)
{
	return (nvrm_fake_inject_monitor_on ? nvrm_fake_inject_monitor_bits : p->mon.flags);
}

int
nvrm_fake_gpu_monitor(nvrm_gpu *g, nvrm_monitor_stats *out)
{
	const nvrm_fake_monitor *m = &g->p->mon;
	unsigned flags = fake_monitor_flags(g->p);
	unsigned i, e;

	if (strcmp(g->be->fail, "monitor") == 0)
		return (NVRM_E_IO);
	if (nvrm_fake_roundtrip(g) != 0) {
		for (i = 0; i < nvrm_monitor_nfields; i++)
			nvrm_monitor_unavail((nvrm_u64 *)((char *)out +
			    nvrm_monitor_fields[i].offset),
			    NVRM_R_OS_CALL_FAILED, NVRM_S_RM);
		return (NVRM_OK);
	}
	for (e = 0; e < NVRM_ENGINE__COUNT; e++) {
		if (flags & NVRM_FAKE_MON_NO_SAMPLE)
			nvrm_monitor_unavail(&out->utilization[e],
			    NVRM_R_NO_SAMPLE, NVRM_S_RM);
		else
			nvrm_monitor_set(&out->utilization[e], m->util[e],
			    NVRM_S_RM);
	}
	nvrm_monitor_set(&out->memory_total, m->memory_total, NVRM_S_RM);
	nvrm_monitor_set(&out->memory_used, m->memory_used, NVRM_S_RM);
	nvrm_monitor_set(&out->memory_free, m->memory_free, NVRM_S_RM);
	if (flags & NVRM_FAKE_MON_NO_CLOCKS) {
		nvrm_monitor_unavail(&out->clock_sm, NVRM_R_NO_CONTROL,
		    NVRM_S_RM);
		nvrm_monitor_unavail(&out->clock_memory, NVRM_R_NO_CONTROL,
		    NVRM_S_RM);
		nvrm_monitor_unavail(&out->clock_video, NVRM_R_NO_CONTROL,
		    NVRM_S_RM);
	} else {
		nvrm_monitor_set(&out->clock_sm, m->clock_sm, NVRM_S_RM);
		nvrm_monitor_set(&out->clock_memory, m->clock_memory,
		    NVRM_S_RM);
		nvrm_monitor_set(&out->clock_video, m->clock_video, NVRM_S_RM);
	}
	if (flags & NVRM_FAKE_MON_NO_POWER) {
		nvrm_monitor_unavail(&out->power_draw, NVRM_R_NO_CONTROL,
		    NVRM_S_RM);
		nvrm_monitor_unavail(&out->power_limit, NVRM_R_NO_CONTROL,
		    NVRM_S_RM);
	} else {
		nvrm_monitor_set(&out->power_draw, m->power_draw, NVRM_S_RM);
		nvrm_monitor_set(&out->power_limit, m->power_limit, NVRM_S_RM);
	}
	if (flags & NVRM_FAKE_MON_NO_TEMP) {
		nvrm_monitor_unavail(&out->temperature_gpu, NVRM_R_NO_CONTROL,
		    NVRM_S_RM);
		nvrm_monitor_unavail(&out->temperature_memory,
		    NVRM_R_NO_CONTROL,
		    NVRM_S_RM);
	} else {
		nvrm_monitor_set(&out->temperature_gpu, m->temperature_gpu,
		    NVRM_S_RM);
		nvrm_monitor_set(&out->temperature_memory,
		    m->temperature_memory, NVRM_S_RM);
	}
	nvrm_monitor_set(&out->ecc_corrected, m->ecc_corrected, NVRM_S_RM);
	nvrm_monitor_set(&out->ecc_uncorrected, m->ecc_uncorrected, NVRM_S_RM);
	nvrm_monitor_set(&out->xid_last, m->xid_last, NVRM_S_OS);
	nvrm_monitor_set(&out->xid_count, m->xid_count, NVRM_S_OS);
	nvrm_monitor_set(&out->pstate, m->pstate, NVRM_S_RM);
	return (NVRM_OK);
}

int
nvrm_fake_gpu_processes(nvrm_gpu *g, nvrm_monitor_process *list, unsigned max,
    unsigned *count, int *reason)
{
	const nvrm_fake_monitor *m = &g->p->mon;
	unsigned i, n = 0;

	*count = 0;
	if (reason != NULL)
		*reason = NVRM_R_NONE;
	if (nvrm_fake_roundtrip(g) != 0)
		return (NVRM_E_IO);
	if (strcmp(g->be->fail, "processes") == 0) {
		if (reason != NULL)
			*reason = NVRM_R_OS_CALL_FAILED;
		return (NVRM_E_IO);
	}
	for (i = 0; i < m->nprocs && n < max; i++) {
		list[n].pid = m->procs[i].pid;
		list[n].engine = nvrm_fake_inject_engine != NVRM_ENGINE__COUNT ?
		    nvrm_fake_inject_engine : m->procs[i].engine;
		nvrm_monitor_set(&list[n].utilization,
		    m->procs[i].utilization, NVRM_S_RM);
		nvrm_monitor_process_name(m->procs[i].pid, list[n].name,
		    sizeof(list[n].name));
		n++;
	}
	*count = n;
	return (NVRM_OK);
}
