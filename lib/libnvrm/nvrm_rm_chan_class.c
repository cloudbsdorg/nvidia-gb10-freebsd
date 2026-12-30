/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_chan_class.c - the classes the channel backend binds.
 */

#include <class/cl2080.h>
#include <class/cla06c.h>
#include <class/clc661.h>

#include <nvstatus.h>
#include <nvtypes.h>
#include <stdint.h>
#include <string.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

#include "nvrm_rm_ops_priv.h"

/*
 * The class of a channel slot comes from the chips' data (chips/<family>/):
 * the first chip's class for the slot that the device lists.  Nothing here
 * names a chip.  The slot is one of NVRM_RM_CLS_*.
 */
uint32_t
nvrm_rm_chan_class(const nvrm_bclient *c, unsigned slot)
{
	return (nvrm_chip_chan_class(slot, c->classes, c->nclasses));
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
	return (nvrm_chip_usermode_class(c->classes, c->nclasses));
}

/* The client's own objects for the channel backend: a subdevice of the
 * device and the usermode object under it, where the doorbell is written.
 * A subdevice the client already has is the one: a device has one at a time.
 * The class and the parameters are the RM backend's own. */
int
nvrm_rm_usermode_alloc(nvrm_bclient *c, char *err, size_t errlen)
{
	NV2080_ALLOC_PARAMETERS sp;
	NV_HOPPER_USERMODE_A_PARAMS up;
	NvU32 st;
	uint32_t cls;

	if (c->subdevice == 0) {
		memset(&sp, 0, sizeof(sp));
		sp.subDeviceId = 0;
		c->subdevice = nvrm_rm_new_handle(c->s);
		st = nvrm_rm_alloc(c->s, c->device, &c->subdevice,
		    NV20_SUBDEVICE_0, &sp, sizeof(sp));
		if (st != NV_OK) {
			c->subdevice = 0;
			return (nvrm_rmm_status_fail(err, errlen,
			    "the subdevice allocation", st));
		}
	}
	cls = nvrm_rm_usermode_class(c);
	if (cls == 0) {
		snprintf(err, errlen, "the usermode object: the device lists "
		    "no usermode class that a chip of this library names "
		    "(it lists %u classes)", c->nclasses);
		return (NVRM_E_NOTSUP);
	}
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
