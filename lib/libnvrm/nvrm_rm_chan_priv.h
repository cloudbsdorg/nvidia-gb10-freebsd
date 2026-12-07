/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_chan_priv.h - what the files of the RM backend's channel
 * operations share (nvrm_rm_chan*.c).
 */
#ifndef NVRM_RM_CHAN_PRIV_H
#define NVRM_RM_CHAN_PRIV_H

#include <nvtypes.h>
#include "nvrm_internal.h"
#include "nvrm_rm_priv.h"

#include <sys/param.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <nvstatus.h>
#include <nvos.h>
#include <nvgputypes.h>
#include <alloc/alloc_channel.h>
#include <class/cl2080_notification.h>
#include <class/clc361.h>
#include <ctrl/ctrl0080/ctrl0080gpu.h>
#include <ctrl/ctrlc36f.h>
#include <ctrl/ctrla06c.h>

/* The GPFIFO control words of the channel, in the userd page: the get and
 * the put offsets.  The control structure of the GPFIFO class has them at
 * these offsets (the same in both classes the backend binds). */
#define GP_GET_OFF	0x88
#define GP_PUT_OFF	0x8c

/* A page of system memory: the userd page and the error notifier. */
#define PAGE_BYTES	4096ULL

/* The engines the mask asks for, and the class slot of each: the slots
 * are the subchannels in the RM's own order. */
static const struct {
	uint32_t	mask;	/* NVRM_ENG_* */
	unsigned	slot;	/* NVRM_RM_CLS_* */
	const char	*name;
} engine_tab[] = {
	{ NVRM_ENG_3D, NVRM_RM_CLS_3D, "3D" },
	{ NVRM_ENG_COMPUTE, NVRM_RM_CLS_COMPUTE, "compute" },
	{ NVRM_ENG_I2M, NVRM_RM_CLS_I2M, "I2M" },
	{ NVRM_ENG_2D, NVRM_RM_CLS_2D, "2D" },
	{ NVRM_ENG_COPY, NVRM_RM_CLS_COPY, "copy" }
};

/* A page of system memory the backend mapped for the CPU: the object, the
 * descriptor of its mapping, the address and the RM's cookie for it. */
struct bpage {
	nvrm_bmem	*m;
	int		fd;
	void		*cpu;
	uint64_t	cookie;
	int		stuck;	/* the RM refused the free: it keeps the object */
};

/* What the backend holds of one channel. */
struct nvrm_bchan {
	nvrm_bclient	*c;
	NvHandle	tsg, chan;	/* the group and the channel */
	NvHandle	eng[8];		/* one per engine slot */
	struct bpage	userd, notif;
	uint32_t	token, last_get;
};

int	nvrm_rm_chan_named_fail(int rc, char *err, size_t errlen,
	    const char *what, const char *detail);
int	nvrm_rm_chan_client_init(nvrm_bclient *c, char *err, size_t errlen);
int	nvrm_rm_chan_chan_unwind(nvrm_bchan *b, char *err, size_t errlen);
void	nvrm_rm_chan_client_release(nvrm_bclient *c);
uint32_t	nvrm_rm_chan_engine_type(uint32_t runlist);
int	nvrm_rm_chan_pick_class(nvrm_bchan *b, const nvrm_bchan_cfg *cfg,
	    nvrm_bchan_info *out, char *err, size_t errlen);
int	nvrm_rm_chan_alloc_page(nvrm_bchan *b, struct bpage *pg,
	    unsigned prot, const char *name, char *err, size_t errlen);
int	nvrm_rm_chan_alloc_tsg(nvrm_bchan *b, uint32_t engine, char *err,
	    size_t errlen);
int	nvrm_rm_chan_alloc_channel(nvrm_bchan *b,
	    const nvrm_bchan_cfg *cfg, uint32_t engine, char *err,
	    size_t errlen);
int	nvrm_rm_chan_alloc_engines(nvrm_bchan *b,
	    const nvrm_bchan_cfg *cfg, char *err, size_t errlen);
int	nvrm_rm_chan_get_token(nvrm_bchan *b, char *err, size_t errlen);
int	nvrm_rm_chan_schedule(nvrm_bchan *b, char *err, size_t errlen);

#endif
