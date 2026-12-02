/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_monitor.c - the monitor: the values a provider fills, and the rules
 * the library keeps about them.
 *
 * The monitor is a provider capability: the provider registry holds the
 * providers, the NVIDIA provider (the RM backend) fills the values from the
 * RM controls, and the fake provider fills them from the test profiles.
 * Nothing here names a vendor: the shared code holds the values, the
 * providers hold where they come from.
 *
 * Every value is either available or carries the reason it is not.  A value
 * the provider did not read keeps the reason it was given, and a provider
 * that has no such value at all says so with NVRM_R_NO_CONTROL: the provider
 * has no control that reports it.
 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "nvrm_internal.h"

/* ---- the values -------------------------------------------------------- */

/*
 * The field table: one row per value of nvrm_monitor_stats.  The JSON
 * emitter and the schema generator both read this table, so a value added
 * to it appears in both or in neither.  The group is the JSON object the
 * value is in; the name is the member of it.
 */
#define F(g, n, d)	{ g, #n, offsetof(nvrm_monitor_stats, n), d }
/* A value whose name in the JSON is not the name of its member. */
#define FL(g, l, n, d)	{ g, l, offsetof(nvrm_monitor_stats, n), d }
/* One engine of the utilization array. */
#define FU(g, n, i, d)	{ g, #n, offsetof(nvrm_monitor_stats, utilization) + \
			    (i) * sizeof(nvrm_u64), d }

const nvrm_monitor_field nvrm_monitor_fields[] = {
	FU("utilization", graphics, NVRM_ENGINE_GRAPHICS,
	    "the graphics and compute engines, in percent"),
	FU("utilization", memory, NVRM_ENGINE_MEMORY,
	    "the memory engine, in percent"),
	FU("utilization", video_encoder, NVRM_ENGINE_VIDEO_ENCODER,
	    "the video encoder, in percent"),
	FU("utilization", video_decoder, NVRM_ENGINE_VIDEO_DECODER,
	    "the video decoder, in percent"),
	FL("memory", "total", memory_total,
	    "the video memory of the GPU, in bytes"),
	FL("memory", "used", memory_used, "the video memory in use, in bytes"),
	FL("memory", "free", memory_free, "the video memory free, in bytes"),
	FL("clocks", "sm", clock_sm,
	    "the clock of the graphics and compute engines, in MHz"),
	FL("clocks", "memory", clock_memory, "the clock of the memory, in MHz"),
	FL("clocks", "video", clock_video,
	    "the clock of the video engines, in MHz"),
	FL("power", "draw", power_draw,
	    "the power the GPU draws, in milliwatts"),
	FL("power", "limit", power_limit,
	    "the power the GPU may draw, in milliwatts"),
	FL("temperature", "gpu", temperature_gpu,
	    "the temperature of the GPU, in degrees Celsius"),
	FL("temperature", "memory", temperature_memory,
	    "the temperature of the memory, in degrees Celsius"),
	FL("ecc", "corrected", ecc_corrected,
	    "the corrected ECC errors counted"),
	FL("ecc", "uncorrected", ecc_uncorrected,
	    "the uncorrected ECC errors counted"),
	FL("xid", "last", xid_last,
	    "the number of the last Xid error, 0 when there was none"),
	FL("xid", "count", xid_count,
	    "how many Xid errors the driver saw"),
	FL("performance", "pstate", pstate,
	    "the performance state of the GPU"),
};

const unsigned nvrm_monitor_nfields =
    sizeof(nvrm_monitor_fields) / sizeof(nvrm_monitor_fields[0]);

const char *const nvrm_monitor_group_names[] = {
	"utilization", "memory", "clocks", "power", "temperature", "ecc",
	"xid", "performance"
};

const unsigned nvrm_monitor_ngroups =
    sizeof(nvrm_monitor_group_names) / sizeof(nvrm_monitor_group_names[0]);

/* ---- filling a value --------------------------------------------------- */

void
nvrm_monitor_set(nvrm_u64 *v, uint64_t value, int source)
{
	v->value = value;
	v->reason = NVRM_R_NONE;
	v->source = source;
}

void
nvrm_monitor_unavail(nvrm_u64 *v, int reason, int source)
{
	v->value = 0;
	v->reason = reason;
	v->source = source;
}

/* Every value starts out as not queried: the provider says otherwise. */
static void
init_stats(nvrm_monitor_stats *out)
{
	unsigned i;

	memset(out, 0, sizeof(*out));
	for (i = 0; i < nvrm_monitor_nfields; i++)
		nvrm_monitor_unavail((nvrm_u64 *)((char *)out +
		    nvrm_monitor_fields[i].offset), NVRM_R_NOT_QUERIED,
		    NVRM_S_RM);
}

/* ---- the name of a process --------------------------------------------- */

/*
 * The name of a process, from the OS.  FreeBSD's procfs has the name of a
 * process in /proc/<pid>/status; the file may be gone (the process ended)
 * or not readable (it belongs to another user), and then the name stays
 * empty: a process without a name is still a process.
 */
int
nvrm_monitor_process_name_from_file(const char *path, char *buf, size_t len)
{
	char line[256];
	FILE *fp;

	if (buf == NULL || len == 0)
		return (-1);
	buf[0] = '\0';
	if (path == NULL)
		return (-1);
	fp = fopen(path, "r");
	if (fp == NULL)
		return (-1);
	while (fgets(line, sizeof(line), fp) != NULL) {
		char *name;

		if (strncmp(line, "name:", 5) != 0)
			continue;
		name = line + 5;
		while (*name == ' ' || *name == '\t')
			name++;
		name[strcspn(name, "\r\n")] = '\0';
		snprintf(buf, len, "%s", name);
		break;
	}
	fclose(fp);
	return (0);
}

void
nvrm_monitor_process_name(int32_t pid, char *buf, size_t len)
{
	char path[64];

	if (buf == NULL || len == 0)
		return;
	buf[0] = '\0';
	if (pid <= 0)
		return;
	if (nvrm_procname_lookup(pid, buf, len))
		return;
	snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
	(void)nvrm_monitor_process_name_from_file(path, buf, len);
}

/* ---- the API ----------------------------------------------------------- */

int
nvrm_monitor_query(const nvrm_device *dev, nvrm_monitor_stats *out)
{
	const nvrm_backend_ops *ops;

	if (dev == NULL || out == NULL)
		return (NVRM_E_INVAL);
	init_stats(out);
	if (dev->ctx == NULL || dev->ctx->ops == NULL)
		return (NVRM_E_INVAL);
	ops = dev->ctx->ops;
	if (ops->gpu_monitor == NULL) {
		unsigned i;

		for (i = 0; i < nvrm_monitor_nfields; i++)
			nvrm_monitor_unavail((nvrm_u64 *)((char *)out +
			    nvrm_monitor_fields[i].offset),
			    NVRM_R_BACKEND_NONE, NVRM_S_RM);
		return (NVRM_E_NOTSUP);
	}
	return (ops->gpu_monitor(dev->gpu, out));
}

int
nvrm_monitor_processes(const nvrm_device *dev, nvrm_monitor_process *list,
    unsigned max, unsigned *count, int *reason)
{
	const nvrm_backend_ops *ops;

	if (dev == NULL || count == NULL)
		return (NVRM_E_INVAL);
	*count = 0;
	if (reason != NULL)
		*reason = NVRM_R_NOT_QUERIED;
	if (list == NULL && max != 0)
		return (NVRM_E_INVAL);
	if (dev->ctx == NULL || dev->ctx->ops == NULL)
		return (NVRM_E_INVAL);
	ops = dev->ctx->ops;
	if (ops->gpu_processes == NULL) {
		if (reason != NULL)
			*reason = NVRM_R_BACKEND_NONE;
		return (NVRM_E_NOTSUP);
	}
	return (ops->gpu_processes(dev->gpu, list, max, count, reason));
}

const char *
nvrm_engine_name(unsigned index)
{
	static const char *const names[NVRM_ENGINE__COUNT] = {
		"graphics", "memory", "video_encoder", "video_decoder"
	};

	if (index >= NVRM_ENGINE__COUNT)
		return (NULL);
	return (names[index]);
}
