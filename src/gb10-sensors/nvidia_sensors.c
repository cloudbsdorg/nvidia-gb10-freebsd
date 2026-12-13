/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_sensors.ko: GPU sensors as sysctls under dev.nvidia.N.
 *
 * NVML (nvidia-smi) reads temperature, power, utilisation, clocks and the
 * performance state from one read-only page set that the RM shares with its
 * clients: an RM_USER_SHARED_DATA object (class 0x00de), filled by the GSP
 * firmware at the RM's polling interval (500 ms unless RMRusdPollingInterval
 * says otherwise).  This module is a kernel RM client, like nvidia-modeset.ko:
 * it takes the RM entry points from nvidia_get_rm_ops(), allocates
 * client / device / subdevice / shared data, maps the shared data into the
 * kernel and publishes the fields.  A sysctl read is a lock-free copy of one
 * field and never calls the RM.  The one exception is the process list, which
 * the RM keeps itself: reading dev.nvidia.N.processes asks it.
 *
 * The layout of NV00DE_SHARED_DATA belongs to one driver version.
 * nvidia_get_rm_ops() refuses a module built from another version's headers.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/proc.h>
#include <sys/sbuf.h>
#include <sys/sx.h>
#include <sys/sysctl.h>

#include <machine/atomic.h>
#include <machine/cpu.h>

#include <dev/pci/pcivar.h>

#include "nvtypes.h"
#include "nvlimits.h"
#include "nvos.h"
#include "nvstatus.h"
#include "nv-modeset-interface.h"
#include "nv-kernel-rmapi-ops.h"
#include "class/cl0000.h"
#include "class/cl0080.h"
#include "class/cl2080.h"
#include "class/cl00de.h"
#include "ctrl/ctrl0000/ctrl0000gpu.h"
#include "ctrl/ctrl00de.h"
#include "ctrl/ctrl2080/ctrl2080gpu.h"

#define	NVS_PREFIX	"nvidia_sensors: "

/* Object handles are names inside our own RM client; any distinct values do. */
#define	NVS_H_DEVICE(i)	(0x5e500000 | ((i) << 8) | 1)
#define	NVS_H_SUBDEV(i)	(0x5e500000 | ((i) << 8) | 2)
#define	NVS_H_RUSD(i)	(0x5e500000 | ((i) << 8) | 3)

#define	NVS_POLL_DEFAULT	(NV00DE_RUSD_POLL_CLOCK | NV00DE_RUSD_POLL_PERF | \
	    NV00DE_RUSD_POLL_POWER | NV00DE_RUSD_POLL_THERMAL | NV00DE_RUSD_POLL_FAN)
#define	NVS_POLL_ALL		(NV00DE_RUSD_POLL_CLOCK | NV00DE_RUSD_POLL_PERF | \
	    NV00DE_RUSD_POLL_MEMORY | NV00DE_RUSD_POLL_POWER | \
	    NV00DE_RUSD_POLL_THERMAL | NV00DE_RUSD_POLL_PCI | NV00DE_RUSD_POLL_FAN)

static MALLOC_DEFINE(M_NVSENSORS, "nvidia_sensors", "NVIDIA sensor sysctls");

static u_long nvs_poll_default = NVS_POLL_DEFAULT;
TUNABLE_ULONG("hw.nvidia_sensors.poll_mask", &nvs_poll_default);

struct nvs_gpu {
	device_t			 dev;
	NvU32				 gpu_id;
	int				 index;
	bool				 opened;
	bool				 has_objs;
	const NV00DE_SHARED_DATA	*sd;
	uint64_t			 poll_mask;
	struct sysctl_ctx_list		 ctx;
};

static nvidia_modeset_rm_ops_t	 nvs_rm;
static NvHandle			 nvs_client;
static struct nvs_gpu		*nvs_gpus[NV_MAX_DEVICES];
static int			 nvs_ngpus;
static struct sx		 nvs_sx;	/* serialises our RM calls */

/* ---- RM calls ---------------------------------------------------------- */

static NvU32
nvs_rm_op(nvidia_kernel_rmapi_ops_t *ops)
{
	nvidia_modeset_stack_ptr sp = NULL;

	if (nvs_rm.alloc_stack(&sp) != 0)
		return (NV_ERR_NO_MEMORY);
	nvs_rm.op(sp, ops);
	nvs_rm.free_stack(sp);
	return (NV_OK);
}

static NvU32
nvs_alloc(NvHandle parent, NvHandle *obj, NvU32 class, void *params)
{
	nvidia_kernel_rmapi_ops_t ops = { .op = NV04_ALLOC };
	NvU32 st;

	ops.params.alloc.hRoot = nvs_client;
	ops.params.alloc.hObjectParent = parent;
	ops.params.alloc.hObjectNew = *obj;
	ops.params.alloc.hClass = class;
	ops.params.alloc.pAllocParms = NV_PTR_TO_NvP64(params);
	if ((st = nvs_rm_op(&ops)) != NV_OK)
		return (st);
	*obj = ops.params.alloc.hObjectNew;
	return (ops.params.alloc.status);
}

static void
nvs_free(NvHandle parent, NvHandle obj)
{
	nvidia_kernel_rmapi_ops_t ops = { .op = NV01_FREE };

	ops.params.free.hRoot = nvs_client;
	ops.params.free.hObjectParent = parent;
	ops.params.free.hObjectOld = obj;
	(void)nvs_rm_op(&ops);
}

static NvU32
nvs_control(NvHandle obj, NvU32 cmd, void *params, NvU32 size)
{
	nvidia_kernel_rmapi_ops_t ops = { .op = NV04_CONTROL };
	NvU32 st;

	ops.params.control.hClient = nvs_client;
	ops.params.control.hObject = obj;
	ops.params.control.cmd = cmd;
	ops.params.control.params = NV_PTR_TO_NvP64(params);
	ops.params.control.paramsSize = size;
	if ((st = nvs_rm_op(&ops)) != NV_OK)
		return (st);
	return (ops.params.control.status);
}

/* ---- reading the shared page ------------------------------------------- */

/*
 * Copy one field of the shared data.  Every field starts with a 64-bit
 * sequence word that the writer changes before and after an update; a copy is
 * good when the word was valid and is the same before and after.
 * Returns false when the RM does not provide the field (word never written).
 */
static bool
nvs_read(const void *field, void *dst, size_t len)
{
	uint64_t *seqp = __DECONST(uint64_t *, field);
	uint64_t seq;
	int i;

	for (i = 0; i < 10; i++) {
		seq = atomic_load_acq_64(seqp);
		if (seq == RUSD_TIMESTAMP_INVALID)
			return (false);
		if (!RUSD_SEQ_DATA_VALID(seq)) {
			cpu_spinwait();
			continue;
		}
		memcpy(dst, field, len);
		if (atomic_load_acq_64(seqp) == seq)
			return (true);
	}
	return (false);
}

#define	NVS_READ(g, f, dst)	nvs_read(&(g)->sd->f, (dst), sizeof(*(dst)))

/* NvTemp is signed 24.8 fixed-point Celsius; sysctl wants dK. */
#define	NVS_DK(t)	((uint64_t)(((int64_t)(t) * 10) / 256 + 2732))

/*
 * T.Limit, as nvidia-smi -q -d TEMPERATURE shows it: how far the sensor that
 * limits the GPU is below its slowdown point.  The control is in the thermal
 * interface but not in the open SDK; the RM hands it to the GSP.  Layout
 * traced from nvidia-smi on driver 620.85.02: the input is zero except word 2,
 * which is 1; the output holds NvTemp values.  The RM checks the size, so a
 * driver with a different layout fails the call and the sysctls go away.
 */
#define	NVS_CTRL_TLIMIT		0x2080852bU
#define	NVS_TLIMIT_SIZE		3324
#define	NVS_TLIMIT_MARGIN	0x10	/* degrees below the limit */
#define	NVS_TLIMIT_SENSOR	0x300	/* the sensor it is measured on */

static bool
nvs_tlimit(struct nvs_gpu *g, u_int off, int32_t *t)
{
	uint32_t *p;
	bool locked;
	NvU32 st;

	p = malloc(NVS_TLIMIT_SIZE, M_NVSENSORS, M_WAITOK | M_ZERO);
	p[2] = 1;
	/* Attach already holds the lock when it publishes the sysctls. */
	locked = sx_xlocked(&nvs_sx);
	if (!locked)
		sx_xlock(&nvs_sx);
	st = nvs_control(NVS_H_SUBDEV(g->index), NVS_CTRL_TLIMIT, p,
	    NVS_TLIMIT_SIZE);
	if (!locked)
		sx_xunlock(&nvs_sx);
	if (st == NV_OK)
		memcpy(t, (uint8_t *)p + off, sizeof(*t));
	free(p, M_NVSENSORS);
	return (st == NV_OK);
}

enum nvs_field {
	NVS_TEMP_FIRST,		/* + RUSD_TEMPERATURE_TYPE_* */
	NVS_TEMP_LAST = NVS_TEMP_FIRST + RUSD_TEMPERATURE_TYPE_MAX - 1,
	NVS_PWR_INST_GPU, NVS_PWR_INST_MODULE, NVS_PWR_INST_CPU,
	NVS_PWR_AVG_GPU, NVS_PWR_AVG_MODULE, NVS_PWR_AVG_MEMORY,
	NVS_PWR_LIMIT_REQUESTED, NVS_PWR_LIMIT_ENFORCED, NVS_PWR_TGP,
	NVS_UTIL_GPU, NVS_UTIL_MEMORY,
	NVS_UTIL_ENG_FIRST,	/* + RUSD_ENG_UTILIZATION_VID_ENG_* */
	NVS_UTIL_ENG_LAST = NVS_UTIL_ENG_FIRST + RUSD_ENG_UTILIZATION_COUNT - 1,
	NVS_CLK_FIRST,		/* + RUSD_CLK_PUBLIC_DOMAIN_* */
	NVS_CLK_LAST = NVS_CLK_FIRST + RUSD_CLK_PUBLIC_DOMAIN_MAX_TYPE - 1,
	NVS_PSTATE, NVS_THROTTLE,
	NVS_FAN_FIRST,
	NVS_FAN_LAST = NVS_FAN_FIRST + RUSD_FAN_COOLER_MAX_COOLERS - 1,
	NVS_PMA_TOTAL, NVS_PMA_FREE,
	NVS_TLIMIT, NVS_TLIMIT_TEMP,
};

/* The value of one field; false when the RM does not provide it. */
static bool
nvs_value(struct nvs_gpu *g, int f, uint64_t *v)
{
	if (f >= NVS_TEMP_FIRST && f <= NVS_TEMP_LAST) {
		RUSD_TEMPERATURE t;

		if (!NVS_READ(g, temperatures[f - NVS_TEMP_FIRST], &t))
			return (false);
		*v = NVS_DK(t.temperature);
		return (true);
	}
	if (f >= NVS_PWR_INST_GPU && f <= NVS_PWR_INST_CPU) {
		RUSD_INST_POWER_USAGE p;

		if (!NVS_READ(g, instPowerUsage, &p))
			return (false);
		*v = f == NVS_PWR_INST_GPU ? p.info.instGpuPower :
		    f == NVS_PWR_INST_MODULE ? p.info.instModulePower :
		    p.info.instCpuPower;
		return (true);
	}
	if (f >= NVS_PWR_AVG_GPU && f <= NVS_PWR_AVG_MEMORY) {
		RUSD_AVG_POWER_USAGE p;

		if (!NVS_READ(g, avgPowerUsage, &p))
			return (false);
		*v = f == NVS_PWR_AVG_GPU ? p.info.averageGpuPower :
		    f == NVS_PWR_AVG_MODULE ? p.info.averageModulePower :
		    p.info.averageMemoryPower;
		return (true);
	}
	if (f == NVS_PWR_LIMIT_REQUESTED || f == NVS_PWR_LIMIT_ENFORCED) {
		RUSD_POWER_LIMITS p;

		if (!NVS_READ(g, powerLimitGpu, &p))
			return (false);
		*v = f == NVS_PWR_LIMIT_REQUESTED ? p.info.requestedmW :
		    p.info.enforcedmW;
		return (true);
	}
	if (f == NVS_PWR_TGP) {
		RUSD_POWER_POLICY_STATUS p;

		if (!NVS_READ(g, powerPolicyStatus, &p))
			return (false);
		*v = p.info.tgpmW;
		return (true);
	}
	if (f >= NVS_UTIL_GPU && f <= NVS_UTIL_ENG_LAST) {
		RUSD_PERF_DEVICE_UTILIZATION u;

		if (!NVS_READ(g, perfDevUtil, &u))
			return (false);
		*v = f == NVS_UTIL_GPU ? u.info.gpuPercentBusy :
		    f == NVS_UTIL_MEMORY ? u.info.memoryPercentBusy :
		    u.info.engUtil[f - NVS_UTIL_ENG_FIRST].clkPercentBusy;
		return (true);
	}
	if (f >= NVS_CLK_FIRST && f <= NVS_CLK_LAST) {
		RUSD_CLK_PUBLIC_DOMAIN_INFOS c;

		if (!NVS_READ(g, clkPublicDomainInfos, &c))
			return (false);
		*v = c.info[f - NVS_CLK_FIRST].targetClkMHz;
		return (true);
	}
	if (f == NVS_PSTATE) {
		RUSD_PERF_CURRENT_PSTATE p;

		if (!NVS_READ(g, perfCurrentPstate, &p))
			return (false);
		/* The RM reports a one-hot mask: bit n set means P-state n. */
		if (p.currentPstate == 0)
			return (false);
		*v = ffs(p.currentPstate) - 1;
		return (true);
	}
	if (f == NVS_THROTTLE) {
		/* Only the head of the (large) structure is needed. */
		struct {
			uint64_t seq;
			NvU32 reasonMask;
		} t;

		if (!nvs_read(&g->sd->clkThrottleInfo, &t, sizeof(t)))
			return (false);
		*v = t.reasonMask;
		return (true);
	}
	if (f >= NVS_FAN_FIRST && f <= NVS_FAN_LAST) {
		RUSD_FAN_COOLER_STATUS c;

		if (!NVS_READ(g, fanCoolerStatus, &c))
			return (false);
		*v = c.info.rpmCurr[f - NVS_FAN_FIRST];
		return (true);
	}
	if (f == NVS_PMA_TOTAL || f == NVS_PMA_FREE) {
		RUSD_PMA_MEMORY_INFO m;

		if (!NVS_READ(g, pmaMemoryInfo, &m))
			return (false);
		*v = f == NVS_PMA_TOTAL ? m.totalPmaMemory : m.freePmaMemory;
		return (true);
	}
	if (f == NVS_TLIMIT || f == NVS_TLIMIT_TEMP) {
		int32_t t;

		if (!nvs_tlimit(g, f == NVS_TLIMIT ? NVS_TLIMIT_MARGIN :
		    NVS_TLIMIT_SENSOR, &t))
			return (false);
		*v = NVS_DK(t);
		return (true);
	}
	return (false);
}

/* ---- sysctl ------------------------------------------------------------ */

static int
nvs_sysctl_u32(SYSCTL_HANDLER_ARGS)
{
	struct nvs_gpu *g = arg1;
	uint64_t v;
	uint32_t v32;

	if (!nvs_value(g, arg2, &v))
		return (ENXIO);
	v32 = (uint32_t)v;
	return (SYSCTL_OUT(req, &v32, sizeof(v32)));
}

static int
nvs_sysctl_u64(SYSCTL_HANDLER_ARGS)
{
	struct nvs_gpu *g = arg1;
	uint64_t v;

	if (!nvs_value(g, arg2, &v))
		return (ENXIO);
	return (SYSCTL_OUT(req, &v, sizeof(v)));
}

static NvU32
nvs_set_poll(struct nvs_gpu *g, uint64_t mask)
{
	NV00DE_CTRL_REQUEST_DATA_POLL_PARAMS p = { .polledDataMask = mask };
	NvU32 st;

	sx_assert(&nvs_sx, SA_XLOCKED);
	st = nvs_control(NVS_H_RUSD(g->index), NV00DE_CTRL_CMD_REQUEST_DATA_POLL,
	    &p, sizeof(p));
	if (st == NV_OK)
		g->poll_mask = mask;
	return (st);
}

static int
nvs_sysctl_poll(SYSCTL_HANDLER_ARGS)
{
	struct nvs_gpu *g = arg1;
	uint64_t mask = g->poll_mask;
	NvU32 st;
	int error;

	error = sysctl_handle_64(oidp, &mask, 0, req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	if ((mask & ~(uint64_t)NVS_POLL_ALL) != 0)
		return (EINVAL);
	sx_xlock(&nvs_sx);
	st = nvs_set_poll(g, mask);
	sx_xunlock(&nvs_sx);
	return (st == NV_OK ? 0 : EIO);
}

/*
 * dev.nvidia.N.processes: one "pid:command:bytes" word per process that
 * holds GPU memory, the figure nvidia-smi prints (private plus shared-owned).
 */
static int
nvs_sysctl_procs(SYSCTL_HANDLER_ARGS)
{
	struct nvs_gpu *g = arg1;
	NV2080_CTRL_GPU_GET_PIDS_PARAMS *pids;
	NV2080_CTRL_GPU_GET_PID_INFO_PARAMS *info;
	NV2080_CTRL_GPU_PID_INFO *pi;
	char comm[MAXCOMLEN + 1];
	struct sbuf *sb;
	struct proc *p;
	uint64_t bytes;
	NvU32 st, i, j, n;
	int error;

	pids = malloc(sizeof(*pids), M_NVSENSORS, M_WAITOK | M_ZERO);
	info = malloc(sizeof(*info), M_NVSENSORS, M_WAITOK);
	sb = sbuf_new_auto();
	pids->idType = NV2080_CTRL_GPU_GET_PIDS_ID_TYPE_CLASS;
	pids->id = NV20_SUBDEVICE_0;

	sx_xlock(&nvs_sx);
	st = nvs_control(NVS_H_SUBDEV(g->index), NV2080_CTRL_CMD_GPU_GET_PIDS,
	    pids, sizeof(*pids));
	n = st == NV_OK ? MIN(pids->pidTblCount, nitems(pids->pidTbl)) : 0;
	for (i = 0; st == NV_OK && i < n; i += j) {
		memset(info, 0, sizeof(*info));
		for (j = 0; j < nitems(info->pidInfoList) && i + j < n; j++) {
			info->pidInfoList[j].pid = pids->pidTbl[i + j];
			info->pidInfoList[j].index =
			    NV2080_CTRL_GPU_PID_INFO_INDEX_VIDEO_MEMORY_USAGE;
		}
		info->pidInfoListCount = j;
		st = nvs_control(NVS_H_SUBDEV(g->index),
		    NV2080_CTRL_CMD_GPU_GET_PID_INFO, info, sizeof(*info));
		if (st != NV_OK)
			break;
		for (j = 0; j < info->pidInfoListCount; j++) {
			pi = &info->pidInfoList[j];
			bytes = pi->data.vidMemUsage.memPrivate +
			    pi->data.vidMemUsage.memSharedOwned;
			if (pi->result != NV_OK || bytes == 0)
				continue;
			strlcpy(comm, "?", sizeof(comm));
			if ((p = pfind(pi->pid)) != NULL) {
				strlcpy(comm, p->p_comm, sizeof(comm));
				PROC_UNLOCK(p);
			}
			sbuf_printf(sb, "%s%u:%s:%ju",
			    sbuf_len(sb) > 0 ? " " : "", pi->pid, comm,
			    (uintmax_t)bytes);
		}
	}
	sx_xunlock(&nvs_sx);

	free(info, M_NVSENSORS);
	free(pids, M_NVSENSORS);
	if (st != NV_OK) {
		sbuf_delete(sb);
		return (EIO);
	}
	error = sbuf_finish(sb);
	if (error == 0)
		error = SYSCTL_OUT(req, sbuf_data(sb), sbuf_len(sb) + 1);
	sbuf_delete(sb);
	return (error);
}

static void
nvs_add(struct nvs_gpu *g, int f, const char *name, const char *fmt,
    const char *descr)
{
	struct sysctl_oid_list *top =
	    SYSCTL_CHILDREN(device_get_sysctl_tree(g->dev));
	uint64_t v;

	/*
	 * Publish only what this GPU reports.  A clock domain or a power rail
	 * that reads 0 when the GPU is up does not exist on this board.
	 */
	if (!nvs_value(g, f, &v))
		return;
	if (v == 0 && ((f >= NVS_CLK_FIRST && f <= NVS_CLK_LAST) ||
	    (f >= NVS_PWR_INST_GPU && f <= NVS_PWR_AVG_MEMORY)))
		return;
	if (fmt[0] == 'Q')
		SYSCTL_ADD_PROC(&g->ctx, top, OID_AUTO, name,
		    CTLTYPE_U64 | CTLFLAG_RD | CTLFLAG_MPSAFE, g, f,
		    nvs_sysctl_u64, fmt, descr);
	else if (fmt[1] == 'K')
		SYSCTL_ADD_PROC(&g->ctx, top, OID_AUTO, name,
		    CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_MPSAFE, g, f,
		    nvs_sysctl_u32, fmt, descr);
	else
		SYSCTL_ADD_PROC(&g->ctx, top, OID_AUTO, name,
		    CTLTYPE_UINT | CTLFLAG_RD | CTLFLAG_MPSAFE, g, f,
		    nvs_sysctl_u32, fmt, descr);
}

static void
nvs_sysctl_init(struct nvs_gpu *g)
{
	static const struct {
		int f; const char *name, *fmt, *descr;
	} tab[] = {
	{ NVS_TEMP_FIRST + RUSD_TEMPERATURE_TYPE_GPU, "temperature", "IK",
	    "GPU temperature" },
	{ NVS_TEMP_FIRST + RUSD_TEMPERATURE_TYPE_MEMORY, "temperature_memory",
	    "IK", "GPU memory temperature" },
	{ NVS_TEMP_FIRST + RUSD_TEMPERATURE_TYPE_BOARD, "temperature_board",
	    "IK", "Board temperature" },
	{ NVS_TEMP_FIRST + RUSD_TEMPERATURE_TYPE_POWER_SUPPLY,
	    "temperature_power_supply", "IK", "Power supply temperature" },
	{ NVS_TEMP_FIRST + RUSD_TEMPERATURE_TYPE_HBM, "temperature_hbm", "IK",
	    "HBM temperature" },
	{ NVS_PWR_INST_GPU, "power", "IU", "GPU power draw now (mW)" },
	{ NVS_PWR_INST_MODULE, "power_module", "IU",
	    "Module power draw now (mW)" },
	{ NVS_PWR_INST_CPU, "power_cpu", "IU", "CPU power draw now (mW)" },
	{ NVS_PWR_AVG_GPU, "power_average", "IU",
	    "GPU power draw, averaged (mW)" },
	{ NVS_PWR_AVG_MODULE, "power_average_module", "IU",
	    "Module power draw, averaged (mW)" },
	{ NVS_PWR_AVG_MEMORY, "power_average_memory", "IU",
	    "GPU memory power draw, averaged (mW)" },
	{ NVS_PWR_LIMIT_REQUESTED, "power_limit_requested", "IU",
	    "Requested GPU power limit (mW)" },
	{ NVS_PWR_LIMIT_ENFORCED, "power_limit_enforced", "IU",
	    "Enforced GPU power limit (mW)" },
	{ NVS_PWR_TGP, "power_tgp", "IU", "Total GPU power policy (mW)" },
	{ NVS_UTIL_GPU, "utilization", "IU", "GPU busy (%)" },
	{ NVS_UTIL_MEMORY, "utilization_memory", "IU",
	    "GPU memory controller busy (%)" },
	{ NVS_UTIL_ENG_FIRST + RUSD_ENG_UTILIZATION_VID_ENG_NVENC,
	    "utilization_encoder", "IU", "Video encoder busy (%)" },
	{ NVS_UTIL_ENG_FIRST + RUSD_ENG_UTILIZATION_VID_ENG_NVDEC,
	    "utilization_decoder", "IU", "Video decoder busy (%)" },
	{ NVS_UTIL_ENG_FIRST + RUSD_ENG_UTILIZATION_VID_ENG_NVJPG,
	    "utilization_jpeg", "IU", "JPEG engine busy (%)" },
	{ NVS_UTIL_ENG_FIRST + RUSD_ENG_UTILIZATION_VID_ENG_NVOFA,
	    "utilization_ofa", "IU", "Optical flow engine busy (%)" },
	{ NVS_CLK_FIRST + RUSD_CLK_PUBLIC_DOMAIN_GRAPHICS, "clock_graphics",
	    "IU", "Graphics clock (MHz)" },
	{ NVS_CLK_FIRST + RUSD_CLK_PUBLIC_DOMAIN_MEMORY, "clock_memory", "IU",
	    "Memory clock (MHz)" },
	{ NVS_CLK_FIRST + RUSD_CLK_PUBLIC_DOMAIN_VIDEO, "clock_video", "IU",
	    "Video clock (MHz)" },
	{ NVS_CLK_FIRST + RUSD_CLK_PUBLIC_DOMAIN_SM, "clock_sm", "IU",
	    "SM clock (MHz)" },
	{ NVS_PSTATE, "pstate", "IU", "Performance state (0 is fastest)" },
	{ NVS_THROTTLE, "throttle_reasons", "IU",
	    "Clock throttle reasons: 1 idle, 2 application clocks, "
	    "4 software power cap, 8 hardware slowdown, 16 sync boost, "
	    "32 software thermal, 64 hardware thermal, 128 power brake, "
	    "256 display clock, 512 board limit, 1024 reliability" },
	{ NVS_TLIMIT, "tlimit", "IK",
	    "T.Limit: degrees below the slowdown point, negative when over" },
	{ NVS_TLIMIT_TEMP, "temperature_tlimit", "IK",
	    "Temperature of the sensor T.Limit is measured on" },
	{ NVS_FAN_FIRST, "fan_rpm", "IU", "Fan 0 speed (RPM)" },
	{ NVS_PMA_TOTAL, "memory_total", "QU",
	    "GPU memory managed by the RM (bytes)" },
	{ NVS_PMA_FREE, "memory_free", "QU",
	    "Free GPU memory managed by the RM (bytes)" },
	};
	u_int i;

	sysctl_ctx_init(&g->ctx);
	for (i = 0; i < nitems(tab); i++)
		nvs_add(g, tab[i].f, tab[i].name, tab[i].fmt, tab[i].descr);
	SYSCTL_ADD_PROC(&g->ctx,
	    SYSCTL_CHILDREN(device_get_sysctl_tree(g->dev)), OID_AUTO,
	    "processes", CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, g, 0,
	    nvs_sysctl_procs, "A",
	    "Processes holding GPU memory, as pid:command:bytes");
	SYSCTL_ADD_PROC(&g->ctx,
	    SYSCTL_CHILDREN(device_get_sysctl_tree(g->dev)), OID_AUTO,
	    "sensors_poll_mask", CTLTYPE_U64 | CTLFLAG_RW | CTLFLAG_MPSAFE, g,
	    0, nvs_sysctl_poll, "QU",
	    "Data the firmware refreshes: 1 clocks, 2 performance, 4 memory "
	    "errors, 8 power, 16 temperature, 32 PCIe, 64 fan; 0 stops polling");
}

/* ---- attach / detach --------------------------------------------------- */

static device_t
nvs_find_device(NvU32 domain, NvU32 bus, NvU32 slot)
{
	devclass_t dc = devclass_find("nvidia");
	device_t dev, pdev;
	int unit;

	if (dc == NULL)
		return (NULL);
	for (unit = 0; unit < devclass_get_maxunit(dc); unit++) {
		dev = devclass_get_device(dc, unit);
		if (dev == NULL || !device_is_attached(dev))
			continue;
		pdev = device_get_parent(dev);	/* vgapci, a PCI device */
		if (pci_get_domain(pdev) == domain && pci_get_bus(pdev) == bus &&
		    pci_get_slot(pdev) == slot)
			return (dev);
	}
	return (NULL);
}

static void
nvs_gpu_detach(struct nvs_gpu *g)
{
	nvidia_modeset_stack_ptr sp = NULL;

	sx_assert(&nvs_sx, SA_XLOCKED);
	/* Waits for running handlers, so the page is unused afterwards. */
	sysctl_ctx_free(&g->ctx);
	if (g->sd != NULL) {
		nvidia_kernel_rmapi_ops_t ops = { .op = NV04_UNMAP_MEMORY };

		ops.params.unmapMemory.hClient = nvs_client;
		ops.params.unmapMemory.hDevice = NVS_H_DEVICE(g->index);
		ops.params.unmapMemory.hMemory = NVS_H_RUSD(g->index);
		ops.params.unmapMemory.pLinearAddress =
		    NV_PTR_TO_NvP64(__DECONST(void *, g->sd));
		(void)nvs_rm_op(&ops);
		g->sd = NULL;
	}
	if (g->has_objs) {
		/* Frees the subdevice and the shared data object with it. */
		nvs_free(nvs_client, NVS_H_DEVICE(g->index));
		g->has_objs = false;
	}
	if (g->opened && nvs_rm.alloc_stack(&sp) == 0) {
		nvs_rm.close_gpu(g->gpu_id, sp, NV_FALSE);
		nvs_rm.free_stack(sp);
	}
	free(g, M_NVSENSORS);
}

static int
nvs_gpu_attach(NvU32 gpu_id, int index)
{
	NV0000_CTRL_GPU_GET_PCI_INFO_PARAMS pci = { .gpuId = gpu_id };
	NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS id = { .gpuId = gpu_id };
	NV0080_ALLOC_PARAMETERS dp = { 0 };
	NV2080_ALLOC_PARAMETERS sp = { 0 };
	NV00DE_ALLOC_PARAMETERS rp = { 0 };
	nvidia_kernel_rmapi_ops_t map = { .op = NV04_MAP_MEMORY };
	nvidia_modeset_stack_ptr stack = NULL;
	NvHandle h;
	struct nvs_gpu *g;
	uint64_t v;
	NvU32 st;
	int i;

	sx_assert(&nvs_sx, SA_XLOCKED);
	g = malloc(sizeof(*g), M_NVSENSORS, M_WAITOK | M_ZERO);
	g->gpu_id = gpu_id;
	g->index = index;
	sysctl_ctx_init(&g->ctx);

	st = nvs_control(nvs_client, NV0000_CTRL_CMD_GPU_GET_PCI_INFO, &pci,
	    sizeof(pci));
	if (st != NV_OK) {
		printf(NVS_PREFIX "GPU 0x%x: no PCI info (0x%x)\n", gpu_id, st);
		goto fail;
	}
	g->dev = nvs_find_device(pci.domain, pci.bus, pci.slot);
	if (g->dev == NULL) {
		printf(NVS_PREFIX "GPU 0x%x: no nvidia device at %u:%u:%u\n",
		    gpu_id, pci.domain, pci.bus, pci.slot);
		goto fail;
	}

	/* Like an open of /dev/nvidiaN: keeps the GPU initialised. */
	if (nvs_rm.alloc_stack(&stack) != 0)
		goto fail;
	i = nvs_rm.open_gpu(gpu_id, stack, NV_FALSE);
	nvs_rm.free_stack(stack);
	if (i != 0) {
		device_printf(g->dev, NVS_PREFIX "cannot open the GPU (%d)\n", i);
		goto fail;
	}
	g->opened = true;

	st = nvs_control(nvs_client, NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2, &id,
	    sizeof(id));
	if (st != NV_OK) {
		device_printf(g->dev, NVS_PREFIX "no ID info (0x%x)\n", st);
		goto fail;
	}

	dp.deviceId = id.deviceInstance;
	h = NVS_H_DEVICE(index);
	st = nvs_alloc(nvs_client, &h, NV01_DEVICE_0, &dp);
	if (st != NV_OK) {
		device_printf(g->dev, NVS_PREFIX "device alloc failed (0x%x)\n", st);
		goto fail;
	}
	g->has_objs = true;

	sp.subDeviceId = id.subDeviceInstance;
	h = NVS_H_SUBDEV(index);
	st = nvs_alloc(NVS_H_DEVICE(index), &h, NV20_SUBDEVICE_0, &sp);
	if (st != NV_OK) {
		device_printf(g->dev, NVS_PREFIX "subdevice alloc failed (0x%x)\n",
		    st);
		goto fail;
	}

	/*
	 * Polling is requested after the alloc: an alloc with a mask fails
	 * outright on a GPU without polling support, where the page still
	 * carries the unpolled fields.
	 */
	h = NVS_H_RUSD(index);
	st = nvs_alloc(NVS_H_SUBDEV(index), &h, RM_USER_SHARED_DATA, &rp);
	if (st != NV_OK) {
		device_printf(g->dev, NVS_PREFIX
		    "shared data alloc failed (0x%x)\n", st);
		goto fail;
	}

	map.params.mapMemory.hClient = nvs_client;
	map.params.mapMemory.hDevice = NVS_H_DEVICE(index);
	map.params.mapMemory.hMemory = NVS_H_RUSD(index);
	map.params.mapMemory.offset = 0;
	map.params.mapMemory.length = sizeof(NV00DE_SHARED_DATA);
	map.params.mapMemory.flags = NVOS33_FLAGS_ACCESS_READ_ONLY;
	st = nvs_rm_op(&map);
	if (st == NV_OK)
		st = map.params.mapMemory.status;
	if (st != NV_OK || map.params.mapMemory.pLinearAddress == 0) {
		device_printf(g->dev, NVS_PREFIX
		    "shared data map failed (0x%x)\n", st);
		goto fail;
	}
	g->sd = NvP64_VALUE(map.params.mapMemory.pLinearAddress);

	st = nvs_set_poll(g, nvs_poll_default & NVS_POLL_ALL);
	if (st != NV_OK)
		device_printf(g->dev, NVS_PREFIX
		    "polling not available (0x%x)\n", st);

	/* Give the firmware up to 3 s for its first round of data. */
	for (i = 0; i < 30 && g->poll_mask != 0; i++) {
		if (nvs_value(g, NVS_TEMP_FIRST + RUSD_TEMPERATURE_TYPE_GPU, &v))
			break;
		pause("nvsens", hz / 10);
	}
	pause("nvsens", hz / 5);	/* the other fields of the same round */

	sysctl_ctx_free(&g->ctx);
	nvs_sysctl_init(g);
	nvs_gpus[nvs_ngpus++] = g;
	device_printf(g->dev, "sensors: GPU 0x%x, poll mask 0x%jx\n", gpu_id,
	    (uintmax_t)g->poll_mask);
	return (0);
fail:
	nvs_gpu_detach(g);
	return (ENXIO);
}

static void
nvs_unload(void)
{
	sx_xlock(&nvs_sx);
	while (nvs_ngpus > 0)
		nvs_gpu_detach(nvs_gpus[--nvs_ngpus]);
	if (nvs_client != 0) {
		nvs_free(NV01_NULL_OBJECT, nvs_client);
		nvs_client = 0;
	}
	sx_xunlock(&nvs_sx);
}

static int
nvs_load(void)
{
	NV0000_CTRL_GPU_GET_PROBED_IDS_PARAMS *ids;
	nvidia_kernel_rmapi_ops_t ops = { .op = NV04_ALLOC };
	NvU32 st;
	u_int i;

	nvs_rm.version_string = NV_VERSION_STRING;
	if (nvidia_get_rm_ops(&nvs_rm) != NV_OK) {
		printf(NVS_PREFIX "built for %s, nvidia.ko is %s\n",
		    NV_VERSION_STRING, nvs_rm.version_string);
		return (EINVAL);
	}

	sx_xlock(&nvs_sx);
	ops.params.alloc.hClass = NV01_ROOT;
	ops.params.alloc.pAllocParms = NV_PTR_TO_NvP64(&nvs_client);
	st = nvs_rm_op(&ops);
	if (st == NV_OK)
		st = ops.params.alloc.status;
	if (st != NV_OK) {
		nvs_client = 0;
		sx_xunlock(&nvs_sx);
		printf(NVS_PREFIX "RM client alloc failed (0x%x)\n", st);
		return (ENXIO);
	}

	ids = malloc(sizeof(*ids), M_NVSENSORS, M_WAITOK | M_ZERO);
	st = nvs_control(nvs_client, NV0000_CTRL_CMD_GPU_GET_PROBED_IDS, ids,
	    sizeof(*ids));
	if (st != NV_OK)
		printf(NVS_PREFIX "cannot list GPUs (0x%x)\n", st);
	for (i = 0; st == NV_OK && i < nitems(ids->gpuIds); i++) {
		if (ids->gpuIds[i] == NV0000_CTRL_GPU_INVALID_ID)
			continue;
		(void)nvs_gpu_attach(ids->gpuIds[i], i);
	}
	free(ids, M_NVSENSORS);
	sx_xunlock(&nvs_sx);

	if (nvs_ngpus == 0) {
		nvs_unload();
		return (ENXIO);
	}
	return (0);
}

static int
nvs_modevent(module_t mod, int what, void *arg)
{
	int error = 0;

	switch (what) {
	case MOD_LOAD:
		sx_init(&nvs_sx, "nvidia_sensors");
		error = nvs_load();
		if (error != 0)
			sx_destroy(&nvs_sx);
		break;
	case MOD_UNLOAD:
		nvs_unload();
		sx_destroy(&nvs_sx);
		break;
	default:
		error = EOPNOTSUPP;
		break;
	}
	return (error);
}

static moduledata_t nvs_mod = { "nvidia_sensors", nvs_modevent, NULL };
DECLARE_MODULE(nvidia_sensors, nvs_mod, SI_SUB_DRIVERS, SI_ORDER_ANY);
MODULE_VERSION(nvidia_sensors, 1);
MODULE_DEPEND(nvidia_sensors, nvidia, 2, 2, 2);
