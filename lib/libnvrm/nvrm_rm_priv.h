/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_priv.h - what the two halves of the RM backend share: nvrm_rm.c
 * (discovery) and nvrm_rm_mem.c (memory and VA).  Not installed.
 */
#ifndef _NVRM_RM_PRIV_H_
#define _NVRM_RM_PRIV_H_

#include <nvtypes.h>
#include <nvstatus.h>
#include <nvos.h>
#include <nv-ioctl.h>
#include <nv_escape.h>
#include <ctrl/ctrl0080/ctrl0080gpu.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"

/* ---- ioctl numbers ----------------------------------------------------- */

#define IOC_CHECK_VERSION	_IOWR(NV_IOCTL_MAGIC, NV_ESC_CHECK_VERSION_STR, \
				    nv_ioctl_rm_api_version_t)
#define IOC_XFER		_IOWR(NV_IOCTL_MAGIC, NV_ESC_IOCTL_XFER_CMD, \
				    nv_ioctl_xfer_t)
#define IOC_RM_ALLOC		_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_ALLOC, \
				    NVOS21_PARAMETERS)
#define IOC_RM_CONTROL		_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_CONTROL, \
				    NVOS54_PARAMETERS)
#define IOC_RM_FREE		_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_FREE, \
				    NVOS00_PARAMETERS)
/* ATTACH_GPUS_TO_FD carries 4 bytes per GPU: its size is the GPU count. */
#define IOC_ATTACH(n)		_IOC(IOC_INOUT, NV_IOCTL_MAGIC, \
				    NV_ESC_ATTACH_GPUS_TO_FD, \
				    (n) * sizeof(NvU32))

#define HANDLE_BASE		0xd1a00000u
/* Status of a call whose ioctl(2) itself failed: not an RM status. */
#define IOCTL_FAILED		0xfffffff0u

/* ---- backend state ----------------------------------------------------- */

struct nvrm_backend {
	nvrm_owner		owner;		/* the process that opened it */
	int			fd;
	NvHandle		client;
	uint32_t		next_handle;
	nv_ioctl_card_info_t	cards[NV_MAX_DEVICES];
	nvrm_str		running;
	/* The PCI location of every dev.nvidia unit, read when the backend
	 * opens (the RM does not say the function number, the bus driver
	 * does).  unit_bad counts units whose location could not be read or
	 * parsed, unit_none units that have no location and no parent. */
	struct nvrm_unit_loc {
		uint32_t	domain, bus, slot, function;
	}			units[NV_MAX_DEVICES];
	unsigned		nunits, unit_bad, unit_none;
	nvrm_version		driver, rm_api;
	int			wc, wc_reason;
	/* The host's cache line size, read when the backend opens. */
	uint64_t	atom_size;
};

/* Derive the running version (nvrm_rm_running_version) from the driver one. */
void	nvrm_rm_sync_running_version(nvrm_backend *be);

struct nvrm_gpu {
	nvrm_backend		*be;
	uint32_t		id;
	uint32_t		device_instance;
	NvHandle		device, subdevice;
	nv_ioctl_card_info_t	card;
	int			have_card;
	/* The newest perfmon sample the monitor read: the utilization of
	 * each engine and the process that was active on it.  The process
	 * list comes from it, so the RM is not asked a second time. */
	struct {
		uint64_t	util[NVRM_ENGINE__COUNT];
		int32_t		pid[NVRM_ENGINE__COUNT];
		int		valid;
		int		reason;	/* why there is no sample */
	} mon;
};

struct nvrm_bres;

/* One client on one GPU: the RM session, the device and the VA space of the
 * client, and what the channel backend adds to them. */
struct nvrm_bclient {
	nvrm_backend	*s;		/* the RM session: descriptor and client */
	NvHandle	device, vaspace;
	/* The limits of the VA space, as the RM reported them: the low part
	 * of a space is reserved, so a reservation is placed inside them. */
	uint64_t	va_base, va_end;
	unsigned	minor;
	int		have_minor;
	struct nvrm_bres *res;		/* every reservation not yet released */
	/* the channel backend (nvrm_rm_chan.c) */
	NvHandle	subdevice;	/* the subdevice of this client */
	NvHandle	usermode;	/* the usermode object under it */
	void		*usermode_cpu;	/* its CPU mapping (the doorbell) */
	int		usermode_fd;	/* the descriptor it was mapped on */
	NvP64		usermode_cookie;	/* the RM's address for it */
	/* The class list of the device: as many entries as the RM's own
	 * class-list control holds (NVIDIA's number, not one of ours: the
	 * device lists more than 64 of them, and the channel's class is
	 * among the ones past 64). */
	uint32_t	classes[NV0080_CTRL_GPU_CLASSLIST_MAX_SIZE];
	unsigned	nclasses;
	int		have_classes;	/* the list was asked for already */
	/* The one row of the chip data the device is: its architecture and
	 * implementation, as the RM reports them, resolved once with the class
	 * list: a copy, as the registry's own rows may be rebuilt. */
	nvrm_family	row;
	int		have_row;
	uint64_t	progress;	/* the progress count of the client */
	uint64_t	poll_ns;	/* the next sleep of the polling wait (0: spin first) */
	uint64_t	poll_gen;	/* the progress count of the last look of the polling wait */
	uint64_t	poll_sum;	/* the sleeping done in the current wait (ns), for the hold */
	/* The parameters of the last channel allocation this client
	 * submitted to the RM, whether the RM took them or refused them:
	 * the caller prints them when the RM refused. */
	nvrm_chan_alloc	last_alloc;
	int	have_last_alloc;
};

/* RM calls on a session (a descriptor and its RM client). */
NvU32	nvrm_rm_alloc(nvrm_backend *be, NvHandle parent, NvHandle *hnew,
	    NvU32 cls, void *params, NvU32 size);
NvU32	nvrm_rm_free(nvrm_backend *be, NvHandle parent, NvHandle obj);
NvU32	nvrm_rm_control(nvrm_backend *be, NvHandle obj, NvU32 cmd,
	    void *params, NvU32 size);
NvHandle nvrm_rm_new_handle(nvrm_backend *be);
int	nvrm_rm_open(nvrm_backend **bep, char *err, size_t errlen);
void	nvrm_rm_close(nvrm_backend *be);
int	nvrm_rm_owner(const nvrm_backend *be);
const nvrm_rm_sys *nvrm_rm_get_sys(void);

/* ---- what the two halves of the RM backend share ------------------------- */

/* The RM's name for a memory object. */
NvHandle nvrm_rmm_handle(const nvrm_bmem *m);

/* A CPU mapping of an RM object: the address the CPU sees and the address
 * the RM gave it. */
struct nvrm_rm_map {
	void	*addr;
	NvP64	cookie;
};

/* What a CPU mapping by handle asks for: the object, how much of it, the
 * protection, the fixed address (0: the kernel picks) and the descriptor of
 * the mapping. */
struct nvrm_rm_map_req {
	NvHandle	h;
	uint64_t	bytes;
	unsigned	prot;
	uint64_t	fixed;
	int		fd;
};

/* A CPU mapping of an RM object by handle: the RM names the address, the OS
 * layer maps the descriptor.  The cookie is the RM's address for the
 * mapping; the unmap gives it back. */
int	nvrm_rmm_map_handle(nvrm_bclient *c, const struct nvrm_rm_map_req *req,
	    struct nvrm_rm_map *map, char *err, size_t errlen);
int	nvrm_rmm_unmap_handle(nvrm_bclient *c, NvHandle h, NvP64 cookie,
	    void *addr, uint64_t bytes, char *err, size_t errlen);

/* Say what an RM call failed with: an RM status, or the system call. */
int	nvrm_rmm_status_fail(char *err, size_t errlen, const char *what,
	    NvU32 st);

/* The class of a slot, from the row the device resolves to: 0 when the row
 * has none or the device does not list it. */
uint32_t nvrm_rm_chan_class(const nvrm_bclient *c, unsigned slot);

/* The class of the channel group (one per channel). */
uint32_t nvrm_rm_chan_group_class(void);

/* The class of the usermode object: the doorbell page of the client. */
uint32_t nvrm_rm_usermode_class(const nvrm_bclient *c);
/* The polling schedule of one wait (nvrm_rm_chan.c): given the progress count read before the look, the sleep to take in ns, or 0
 * for the short spin; the next call doubles it up to NVRM_RM_POLL_CEILING_NS, and a changed count starts again from the spin. */
uint64_t nvrm_rm_poll_step(nvrm_bclient *bc, uint64_t gen);

/* The subdevice of the client, made when it has none. */
int nvrm_rm_subdevice_ensure(nvrm_bclient *c, char *err, size_t errlen);
/* Ask the RM for the architecture and the implementation of the device and
 * resolve them, with the class list, to the one row of the chip data. */
int nvrm_rm_chip_resolve(nvrm_bclient *c, char *err, size_t errlen);

/* The client's own objects for the channel backend: a subdevice and the
 * usermode object under it. */
int	nvrm_rm_usermode_alloc(nvrm_bclient *c, char *err, size_t errlen);

/* The channel backend: give back what the client holds when it closes. */
void	nvrm_rm_chan_client_close(nvrm_bclient *c);

/* The RM backend's channel operations. */
extern const nvrm_chan_ops nvrm_rm_chan_ops;

#endif
