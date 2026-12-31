/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_chan_class.c - the classes the channel backend binds.
 */

#include <class/cl2080.h>
#include <class/cla06c.h>
#include <class/clc661.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>

#include <nvstatus.h>
#include <nvtypes.h>
#include <stdint.h>
#include <string.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

#include "nvrm_rm_ops_priv.h"

/*
 * The class of a channel slot comes from the one row of the chips' data the
 * device is (nvrm_rm_chip_resolve): never chosen slot by slot.  Nothing here
 * names a chip.  The slot is one of NVRM_RM_CLS_*.
 */
uint32_t
nvrm_rm_chan_class(const nvrm_bclient *c, unsigned slot)
{
	return (nvrm_family_slot_class(&c->row, slot, c->classes, c->nclasses));
}

/* The class of the channel group (one per channel). */
uint32_t
nvrm_rm_chan_group_class(void)
{
	return (KEPLER_CHANNEL_GROUP_A);
}

/* The class of the usermode object: the one the library allocates, and the
 * one the channel backend names when a step of it fails (a chip's data). */
uint32_t
nvrm_rm_usermode_class(const nvrm_bclient *c)
{
	return (c->row.cls_usermode);
}

/* The architecture and the implementation of the device and the class list
 * it reports are one row of the chip data, or the open is refused naming
 * what is missing.  The board and the PCI subsystem are not asked. */
int
nvrm_rm_chip_resolve(nvrm_bclient *c, char *err, size_t errlen)
{
	NV2080_CTRL_MC_GET_ARCH_INFO_PARAMS a;
	NvU32 st;
	int rc;

	if (c->have_row)
		return (NVRM_OK);
	memset(&a, 0, sizeof(a));
	st = nvrm_rm_control(c->s, c->subdevice,
	    NV2080_CTRL_CMD_MC_GET_ARCH_INFO, &a, sizeof(a));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV2080_CTRL_CMD_MC_GET_ARCH_INFO", st));
	rc = nvrm_chip_resolve(a.architecture, a.implementation, c->classes,
	    c->nclasses, &c->row, err, errlen);
	c->have_row = rc == NVRM_OK;
	return (rc);
}

/* The client's own objects for the channel backend: a subdevice of the
 * device and the usermode object under it, where the doorbell is written.
 * A subdevice the client already has is the one: a device has one at a time.
 * The class and the parameters are the RM backend's own. */
int
nvrm_rm_subdevice_ensure(nvrm_bclient *c, char *err, size_t errlen)
{
	NV2080_ALLOC_PARAMETERS sp;
	NvU32 st;

	if (c->subdevice != 0)
		return (NVRM_OK);
	memset(&sp, 0, sizeof(sp));
	sp.subDeviceId = 0;
	c->subdevice = nvrm_rm_new_handle(c->s);
	st = nvrm_rm_alloc(c->s, c->device, &c->subdevice, NV20_SUBDEVICE_0,
	    &sp, sizeof(sp));
	if (st != NV_OK) {
		c->subdevice = 0;
		return (nvrm_rmm_status_fail(err, errlen,
		    "the subdevice allocation", st));
	}
	return (NVRM_OK);
}

int
nvrm_rm_usermode_alloc(nvrm_bclient *c, char *err, size_t errlen)
{
	NV_HOPPER_USERMODE_A_PARAMS up;
	NvU32 st;
	uint32_t cls;
	int rc;

	rc = nvrm_rm_subdevice_ensure(c, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	rc = nvrm_rm_chip_resolve(c, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	cls = nvrm_rm_usermode_class(c);
	memset(&up, 0, sizeof(up));
	up.bBar1Mapping = NV_FALSE;
	up.bPriv = NV_FALSE;
	c->usermode = nvrm_rm_new_handle(c->s);
	/* The RM reads the parameters from HOPPER_USERMODE_A on only
	 * (usermode_api.c); the older classes take none. */
	st = nvrm_rm_alloc(c->s, c->subdevice, &c->usermode, cls,
	    cls >= HOPPER_USERMODE_A ? (void *)&up : NULL,
	    cls >= HOPPER_USERMODE_A ? sizeof(up) : 0);
	if (st != NV_OK) {
		c->usermode = 0;
		return (nvrm_rmm_status_fail(err, errlen,
		    "the usermode object allocation", st));
	}
	return (NVRM_OK);
}
