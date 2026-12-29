/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_ops_priv.h - what the files of the RM backend's operations
 * share (nvrm_rm*.c); the backend follows, from the file they were split
 * out of.
 *
 * nvrm_rm.c - the RM backend: talks to the NVIDIA kernel module through
 * /dev/nvidiactl with the RM escape ioctls, and nothing else.  There is no
 * foreign-OS compatibility layer anywhere in this path.
 *
 * Every structure and constant comes from NVIDIA's open-gpu-kernel-modules
 * 580.178.04 (MIT): nvos.h, the class and control headers of
 * src/common/sdk/nvidia/inc and the OS-layer ioctl headers of
 * src/nvidia/arch/nvalloc/unix/include.
 *
 * Flow of nvrm_enumerate(): open the control device, NV_ESC_CHECK_VERSION_STR
 * (strict: the kernel module must be the RM this library was built for),
 * NV_ESC_CARD_INFO, NV_ESC_ATTACH_GPUS_TO_FD, allocate the RM client,
 * NV0000_CTRL_CMD_GPU_GET_PROBED_IDS and ..._ATTACH_IDS; per GPU:
 * GET_ID_INFO_V2,
 * a device (NV01_DEVICE_0) and a subdevice (NV20_SUBDEVICE_0); then every
 * property is one RM control on the client, device or subdevice.
 *
 * The values only the OS layer knows (PCI location from the card list, the
 * hw.nvidia.* sysctls) are read once at attach and cached: sysctl and open are
 * not available once the process is in capability mode.
 */
#ifndef NVRM_RM_OPS_PRIV_H
#define NVRM_RM_OPS_PRIV_H

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

/* The fields of a PCI location: domain, bus, slot, function. */
#define DBSF_FIELDS	4

/* A PCI id word holds two 16-bit halves: the low and the high one. */
#define PCI_ID_HALF_BITS	16
#define PCI_ID_HALF_MASK	0xffffU

/* The four numbers of a BIOS revision word, most significant byte first. */
#define BIOS_REV_BYTE_BITS	8
#define BIOS_REV_BYTE_MASK	0xffU
#define BIOS_REV_BYTES		4

/* The system call table in use (nvrm_rm_call.c). */
#define SYS	(nvrm_rm_get_sys())

static inline unsigned
pci_id_low(uint32_t id)
{
	return (id & PCI_ID_HALF_MASK);
}

static inline unsigned
pci_id_high(uint32_t id)
{
	return (id >> PCI_ID_HALF_BITS);
}

/* Byte n (0 is the most significant) of a BIOS revision word. */
static inline unsigned
bios_rev_byte(uint32_t rev, unsigned n)
{
	return ((rev >> (BIOS_REV_BYTE_BITS * (BIOS_REV_BYTES - 1 - n))) &
	    BIOS_REV_BYTE_MASK);
}

int	nvrm_rm_status_reason(NvU32 st);
int	nvrm_rm_probe(void);
int	nvrm_rm_unit_function(const nvrm_backend *be,
	    const nv_pci_info_t *pci, uint64_t *out);
void	nvrm_rm_read_sysctls(nvrm_backend *be);
int	nvrm_rm_system_memory(uint64_t *free_bytes, uint64_t *total_bytes);
int	nvrm_rm_gpu_memory(nvrm_gpu *g, bool shared, uint64_t *free_bytes,
	    uint64_t *total_bytes);
NvU32	nvrm_rm_fb_memory(nvrm_gpu *g, NvU32 size_index, uint64_t *free_kib,
	    uint64_t *total_kib);
void	nvrm_rm_read_rm_api_version(nvrm_backend *be);
void	nvrm_rm_backend_running_version(nvrm_backend *be, nvrm_str *out);
void	nvrm_rm_driver_version(nvrm_backend *be, nvrm_version *out);
void	nvrm_rm_backend_api_version(nvrm_backend *be, nvrm_version *out);
int	nvrm_rm_list_gpus(nvrm_backend *be, uint32_t *ids, unsigned max,
	    unsigned *n, char *err, size_t errlen);
int	nvrm_rm_gpu_open(nvrm_backend *be, uint32_t id, nvrm_gpu **gpup,
	    char *err, size_t errlen);
bool	nvrm_rm_gpu_device_instance(const nvrm_gpu *g, uint32_t *instance);
void	nvrm_rm_gpu_close(nvrm_gpu *g);
int	nvrm_rm_gpu_u64(nvrm_gpu *g, enum nvrm_prop p, uint32_t arg,
	    uint64_t *out);
int	nvrm_rm_gpu_str(nvrm_gpu *g, enum nvrm_sprop p, char *buf,
	    size_t len);

#endif
