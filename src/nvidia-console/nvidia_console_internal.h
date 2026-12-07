/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _NVIDIA_CONSOLE_INTERNAL_H_
#define _NVIDIA_CONSOLE_INTERNAL_H_
#include <sys/param.h>
#include <sys/systm.h>
#include <machine/atomic.h>
#include <sys/bus.h>
#include <sys/errno.h>
#include <sys/kassert.h>
#include <sys/kdb.h>
#include <sys/kernel.h>
#include <sys/linker.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/rman.h>
#include <sys/sx.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <machine/metadata.h>
#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>
#include <nvkms-kapi.h>
#include "nvidia_console_lost.h"
#include "nvidia_console_kapi_guard.h"
#include "nvidia_console_memattr.h"
#include "nvidia_console_policy.h"
#include "vt_share.h"
#include "vt_share_core.h"

#define NVC_MAX_MODES		256
#define NVC_CONNECTOR_SIZE	(VSC_CONNECTOR_LENGTH_MAX + 1)
#define NVC_ALPHA_OPAQUE	0xff
#define NVC_HEAD_DISPLAY_SLOT	0	/* the one slot a head's display takes */
#define NVC_DISPLAYS_PER_HEAD	(NVC_HEAD_DISPLAY_SLOT + 1)
#define NVC_PROVIDER_NAME	"nvidia"
#define NVC_EVENTS_OF_INTEREST	((1U << NVKMS_EVENT_TYPE_DPY_CHANGED) | \
				 (1U << NVKMS_EVENT_TYPE_DYNAMIC_DPY_CONNECTED))

#define NVC_MODE_SIZE		16

struct nvc_head {
	struct NvKmsKapiMemory *memory;
	struct NvKmsKapiSurface *surface;
	void *output;			/* struct vt_share_output, a head slot */
	struct NvKmsKapiDisplayMode mode;
	NvKmsKapiDisplay display;
	void *mapping;
	uint64_t mapping_size;
	uint32_t pitch;
	int configured;
	int connector_order;
	const char *why;
	char connector[NVC_CONNECTOR_SIZE];
};

struct nvc_gpu {
	struct task rescan_task;
	struct task reclaim_task;
	struct NvKmsKapiDevice *device;
	device_t pci_dev;
	nv_gpu_info_t info;
	struct NvKmsKapiDeviceResourcesInfo resources;
	struct nvc_head heads[NVKMS_KAPI_MAX_HEADS];
	struct ncp_lost lost;		/* the owed work and its flags */
	int owns;
	int console_owner;
	struct mtx heads_lock;		/* guards the head slots against yield */
	struct ncp_slots slots;
};

struct nvc_display {
	struct NvKmsKapiStaticDisplayInfo static_info;
	struct NvKmsKapiConnectorInfo connector_info;
	struct NvKmsKapiDisplayMode selected;
	struct ncp_mode modes[NVC_MAX_MODES];
	unsigned int nmodes;
	unsigned int order;
	const char *why;
};

struct nvc_enum_state {
	struct NvKmsKapiGpuInfo info[NV_MAX_GPUS];
	unsigned int count;
};

MALLOC_DECLARE(M_NVIDIA_CONSOLE);

/* Shared between the files of this module. */
extern struct NvKmsKapiFunctionsTable nvc_kapi;
extern struct nvc_gpu nvc_gpu[NV_MAX_GPUS];
extern struct nvc_enum_state nvc_enum;
extern struct sx nvc_lock;
extern struct mtx nvc_gate_lock;
extern struct vsc_gate nvc_gate;
extern struct task nvc_probe_task;
extern int nvc_lit_gpus;
extern struct sysctl_ctx_list nvc_sysctl;
extern struct ncp_mode_req nvc_mode_request;
extern char nvc_version[];
extern uint32_t nvc_version_major;
extern uint32_t nvc_version_minor;
extern uint32_t nvc_version_patch;
extern enum ncp_enable nvc_enable;
int nvc_sysctl_init(void);
void nvc_load_tunables(void);
extern const struct vsc_gate_ops nvc_gate_ops;
void nvc_enum_callback(const struct NvKmsKapiGpuInfo *info);
void nvc_event_callback(const struct NvKmsKapiEvent *event);
void nvc_yield(void *arg);
void nvc_reclaim(void *arg);
extern const struct ncp_slot_ops nvc_slot_ops;
extern const struct ncp_lost_ops nvc_lost_ops;
void nvc_probe_task_fn(void *context, int pending);
void nvc_rescan_task_fn(void *context, int pending);
void nvc_reclaim_task_fn(void *context, int pending);
void nvc_replay_refused(void);
void nvc_drain_tasks(void);
void nvc_head_release(struct nvc_gpu *gpu, unsigned int head);
unsigned int nvc_configured_count(const struct nvc_gpu *gpu);
unsigned int nvc_registered_count(const struct nvc_gpu *gpu);
void nvc_update_gpu_count(void);
int nvc_modeset_commit(struct nvc_gpu *gpu);
int nvc_modeset_validate(struct nvc_gpu *gpu);
int nvc_modeset_off(struct nvc_gpu *gpu);
int nvc_head_prepare(struct nvc_gpu *gpu, unsigned int number);
int nvc_get_displays(struct nvc_gpu *gpu, struct nvc_display **displays_out, unsigned int *count_out);
extern const struct vt_share_output_ops nvc_output_ops;
const char *nvc_memattr(void);
void nvc_firmware_mode(device_t dev, int *width, int *height, int *is_firmware);
int nvc_stop_gpu(struct nvc_gpu *gpu);
int nvc_open_device(struct nvc_gpu *gpu);
int nvc_query_resources(struct nvc_gpu *gpu);
void nvc_probe_all(void);
int nvc_start_gpu(struct nvc_gpu *gpu);

#endif
