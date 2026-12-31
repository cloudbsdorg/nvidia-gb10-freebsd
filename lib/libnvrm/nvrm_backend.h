/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_backend.h - the backend provider table and the device model: the
 *   registry, the properties, the owner, the board decorators and the device and
 *   context records.  Included only through nvrm_internal.h.
 */
#ifndef _NVRM_BACKEND_H_
#define _NVRM_BACKEND_H_

#include <stdbool.h>

/* ---- the monitor (nvrm_monitor.c) --------------------------------------- */

/* One value of nvrm_monitor_stats: the group it is in, its name, where it
 * lives in the structure and what it means.  The JSON emitter and the
 * schema generator both read this table, so the output and the schema
 * cannot drift apart. */
typedef struct nvrm_monitor_field {
	const char	*group;
	const char	*name;
	size_t		offset;		/* into nvrm_monitor_stats */
	const char	*desc;
} nvrm_monitor_field;

extern const nvrm_monitor_field nvrm_monitor_fields[];
extern const unsigned nvrm_monitor_nfields;
extern const char *const nvrm_monitor_group_names[];
extern const unsigned nvrm_monitor_ngroups;

/* Fill one value: available (from a source), or unavailable (with a
 * reason and the source that could not report it). */
void	nvrm_monitor_set(nvrm_u64 *v, uint64_t value, int source);
void	nvrm_monitor_unavail(nvrm_u64 *v, int reason, int source);
/* The name of a process, from the OS; empty when the OS does not say. */
void	nvrm_monitor_names_snapshot(void);
int	nvrm_procname_lookup(int32_t pid, char *buf, size_t len);
void	nvrm_monitor_process_name(int32_t pid, char *buf, size_t len);
/* The same, from a file: the status file of a process holds its name. */
int	nvrm_monitor_process_name_from_file(const char *path, char *buf,
	    size_t len);

/* The JSON writers shared by the emitters (nvrm_json.c). */
void	nvrm_json_put_str(FILE *fp, const char *s);
void	nvrm_json_put_unavail(FILE *fp, int reason, int source);
void	nvrm_json_put_u64(FILE *fp, const nvrm_u64 *v);
void	nvrm_json_put_strv(FILE *fp, const nvrm_str *v);
void	nvrm_json_put_version(FILE *fp, const nvrm_version *v, int source);
void	nvrm_json_put_versions(const nvrm_ctx *ctx, FILE *fp);
void	nvrm_json_schema_common(FILE *fp);
void	nvrm_json_schema_group_begin(FILE *fp, const char *group);
void	nvrm_json_schema_group_name(FILE *fp, unsigned n, const char *name);
void	nvrm_json_schema_group_props(FILE *fp);
void	nvrm_json_schema_group_prop(FILE *fp, unsigned n, const char *name,
	    const char *ref, const char *desc);
void	nvrm_json_schema_group_end(FILE *fp);
void	nvrm_json_schema_value(FILE *fp, const char *name, const char *vtype,
	    int is_list);

/*
 * Properties a backend can report.  A backend returns 0 and sets *out, or a
 * nonzero enum nvrm_reason.  Properties are RM-shaped but backend-neutral:
 * the core decides how to combine them.
 */
enum nvrm_prop {
	NVRM_P_PCI_DOMAIN,
	NVRM_P_PCI_BUS,
	NVRM_P_PCI_SLOT,
	NVRM_P_PCI_FUNCTION,
	NVRM_P_PCI_VENDOR,
	NVRM_P_PCI_DEVICE,
	NVRM_P_PCI_SUBSYSTEM_VENDOR,
	NVRM_P_PCI_SUBSYSTEM_DEVICE,
	NVRM_P_PCI_REVISION,
	NVRM_P_RM_GPU_ID,
	NVRM_P_ARCHITECTURE,
	NVRM_P_IMPLEMENTATION,
	NVRM_P_SM_VERSION,		/* raw RM encoding: major << 8 | minor */
	NVRM_P_SM_PER_TPC,
	NVRM_P_GPC_MASK,
	NVRM_P_TPC_MASK,		/* arg: GPC index */
	NVRM_P_VRAM_KB,
	NVRM_P_BAR1_KB,
	NVRM_P_MAX_PAGE_SIZE,
	NVRM_P_NUMA_NODE,		/* -1 reported as NVRM_R_NO_NUMA */
	/* The warps of one multiprocessor, and the video memory heap. */
	NVRM_P_MAX_WARPS_PER_MP,
	NVRM_P_VRAM_HEAP,		/* the video memory heap, in kilobytes (the RM's unit) */
	NVRM_P_VRAM_FREE,		/* the video memory still free, in kilobytes */
	NVRM_P_CAP_DMABUF,		/* capability flags: value 0 or 1 */
	NVRM_P_CAP_ATS,
	NVRM_P_CAP_SELF_HOSTED,
	NVRM_P_CAP_DISPLAY,
	NVRM_P_CAP_SOC,
	NVRM_P_CAP_COHERENT_MEMORY,
	NVRM_P_CAP_OS_DEVICE_WC,
	NVRM_P_COUNT
};

enum nvrm_sprop {
	NVRM_SP_UUID,
	NVRM_SP_VBIOS,
	NVRM_SP_GSP_FIRMWARE,
	NVRM_SP_DEVICE_NAME,		/* the marketing name of the GPU */
	NVRM_SP_COUNT
};

/* The zcull (zero cull) information of the graphics engine: what the
 * driver needs to allocate and manage the zcull regions. */
typedef struct nvrm_zcull_info {
	uint64_t	width_align_pixels;
	uint64_t	height_align_pixels;
	uint64_t	aliquot_total;
	uint64_t	region_multiplier;	/* the RM's multiplier of the aliquot count, not bytes */
	uint64_t	region_header_bytes;
	uint64_t	subregion_header_bytes;
} nvrm_zcull_info;

/* The order of the properties is part of the code: the capability flags are
 * the last NVRM_NCAPS properties, in the order of nvrm_cap_name(), and
 * rm_gpu_u64() dispatches on ranges (pci, gpu, memory, engine, memory
 * heap, capabilities). */
_Static_assert(NVRM_P_CAP_OS_DEVICE_WC - NVRM_P_CAP_DMABUF + 1 == NVRM_NCAPS,
    "NVRM_NCAPS must equal the number of capability properties");
_Static_assert(NVRM_P_CAP_OS_DEVICE_WC + 1 == NVRM_P_COUNT,
    "the capability properties must come last");

typedef struct nvrm_backend nvrm_backend;	/* backend private */
typedef struct nvrm_gpu nvrm_gpu;		/* one GPU, backend private */

typedef struct nvrm_backend_ops {
	const char *name;
	int	score;			/* higher wins among usable backends */
	/* 1 when this backend can run on this host. */
	int	(*probe)(void);
	/* Open, check the version, attach.  Returns enum nvrm_error. */
	int	(*open)(nvrm_backend **be, char *err, size_t errlen);
	void	(*close)(nvrm_backend *be);
	/* The running kernel module's legacy short version and parsed versions. */
	void	(*running_version)(nvrm_backend *be, nvrm_str *out);
	void	(*driver_version)(nvrm_backend *be, nvrm_version *out);
	void	(*rm_api_version)(nvrm_backend *be, nvrm_version *out);
	/* Probed GPU ids, attached.  Returns enum nvrm_error. */
	int	(*list_gpus)(nvrm_backend *be, uint32_t *ids, unsigned max,
		    unsigned *n, char *err, size_t errlen);
	int	(*gpu_open)(nvrm_backend *be, uint32_t id, nvrm_gpu **gpu,
		    char *err, size_t errlen);
	void	(*gpu_close)(nvrm_gpu *gpu);
	int	(*gpu_u64)(nvrm_gpu *gpu, enum nvrm_prop p, uint32_t arg,
		    uint64_t *out);
	int	(*gpu_str)(nvrm_gpu *gpu, enum nvrm_sprop p, char *buf,
		    size_t len);
	/* Class ids the GPU supports; returns 0 or an enum nvrm_reason. */
	int	(*gpu_classes)(nvrm_gpu *gpu, uint32_t *list, unsigned max,
		    unsigned *n);
	/* The zcull information of the graphics engine; returns 0 or an
	 * enum nvrm_reason. */
	int	(*gpu_zcull)(nvrm_gpu *gpu, nvrm_zcull_info *out);
	/* The host's cache line size in bytes; returns 0 or a reason. */
	int	(*host_atom_size)(nvrm_gpu *gpu, uint64_t *out);
	/* Limit the descriptors for Capsicum.  Returns enum nvrm_error. */
	int	(*limit)(nvrm_backend *be, int allow_alloc);
	/* The monitor: what the GPU is doing now.  NULL when the provider has
	 * no monitor.  The provider fills every value, available or with the
	 * reason it is not; it returns NVRM_OK, or an enum nvrm_error. */
	int	(*gpu_monitor)(nvrm_gpu *gpu, nvrm_monitor_stats *out);
	/* Current allocation pool. The shared flag selects system memory. */
	int	(*gpu_memory)(nvrm_gpu *gpu, bool shared, uint64_t *free_bytes,
		    uint64_t *total_bytes);
	/* The processes the provider saw on the GPU.  NULL when the provider
	 * has no process list.  The provider fills *count (never more than
	 * max) and *reason (an enum nvrm_reason: NVRM_R_NONE when it
	 * answered) and returns NVRM_OK, or an enum nvrm_error. */
	int	(*gpu_processes)(nvrm_gpu *gpu, nvrm_monitor_process *list,
		    unsigned max, unsigned *count, int *reason);
	/* Memory and VA; NULL when the backend has none. */
	const struct nvrm_mem_ops *mem;
	/* GPFIFO channels; NULL when the backend has none. */
	const struct nvrm_chan_ops *chan;
	/* OS events; NULL when the backend has none. */
	const struct nvrm_event_ops *event;
	/* The RM device instance at attach: false, writing nothing, when this
	 * GPU has none; NULL when the provider never has one. */
	bool (*gpu_rm_instance)(const nvrm_gpu *gpu, uint32_t *instance);
} nvrm_backend_ops;

/* Registry. */
int	nvrm_backend_register(const nvrm_backend_ops *ops);
const nvrm_backend_ops *nvrm_backend_select(const char *name);
void	nvrm_registry_reset(void);	/* tests: drop every provider */
void	nvrm_registry_builtin(void);	/* the two built-in providers */
unsigned nvrm_registry_count(void);	/* tests: providers registered */
/* Fake backend: what its memory model needs from a GPU of its own. */
uint64_t nvrm_fake_gpu_vram_kb(const nvrm_gpu *g);
uint64_t nvrm_fake_gpu_system_bytes(const nvrm_gpu *g);
unsigned nvrm_fake_gpu_va_bits(const nvrm_gpu *g);
uint64_t nvrm_fake_gpu_va_granule(const nvrm_gpu *g);
uint64_t nvrm_fake_gpu_va_big_page(const nvrm_gpu *g);
uint64_t nvrm_fake_va_granule_now(uint64_t device_granule);
uint32_t nvrm_fake_gpu_id(const nvrm_gpu *g);
/* Test seam: runs between the two built-in registrations. */
extern void (*nvrm_registry_pause_hook)(void);
extern const nvrm_backend_ops nvrm_backend_rm_ops;
extern const nvrm_backend_ops nvrm_backend_fake_ops;
/* The NVIDIA provider of the monitor (nvrm_rm_monitor.c). */
int	nvrm_rm_gpu_monitor(nvrm_gpu *gpu, nvrm_monitor_stats *out);
int	nvrm_rm_gpu_processes(nvrm_gpu *gpu, nvrm_monitor_process *list,
	    unsigned max, unsigned *count, int *reason);
/* The process and fork generation that own backend objects. */
typedef struct nvrm_owner {
	pid_t		pid;
	unsigned long	generation;
} nvrm_owner;
void	nvrm_owner_set(nvrm_owner *o);
int	nvrm_owner_is_me(const nvrm_owner *o);
/* Test seam: stands in for getpid(); NULL = the real one. */
extern pid_t (*nvrm_getpid_hook)(void);
/* Test seam: runs the pthread_atfork(3) child handler. */
void	nvrm_owner_fork_seam(void);
/* Test seam: stands in for issetugid(); NULL = the real one. */
extern int (*nvrm_issetugid_hook)(void);

/* Board decorators: add or override options, never decide support. */
typedef struct nvrm_decorator {
	const char	*name;
	uint16_t	subsystem_vendor, subsystem_device;
	struct { int index; int value; } caps[NVRM_NCAPS];	/* index -1 ends */
} nvrm_decorator;
extern const nvrm_decorator nvrm_decorator_table[];

/* Core steps, split so the tests drive each one (nvrm.c). */
void	nvrm_info_init(nvrm_device_info *info);
const nvrm_family *nvrm_family_match(const nvrm_family *table, unsigned n,
	    uint64_t architecture, uint64_t implementation);
void	nvrm_apply_family(nvrm_device_info *info, const nvrm_family *table,
	    unsigned n);
void	nvrm_apply_decorators(nvrm_device_info *info,
	    const nvrm_decorator *table);
void	nvrm_query_device(const nvrm_backend_ops *ops, nvrm_gpu *g,
	    nvrm_device_info *info);

struct nvrm_device {
	nvrm_ctx	*ctx;
	unsigned	index;
	nvrm_gpu	*gpu;
	nvrm_device_info info;
};

struct nvrm_ctx {
	const nvrm_backend_ops *ops;
	nvrm_backend	*be;
	unsigned	ndev;
	nvrm_str	running;
	nvrm_version	driver, rm_api;
	nvrm_device	dev[NVRM_MAX_GPUS];
};

#endif /* _NVRM_BACKEND_H_ */
