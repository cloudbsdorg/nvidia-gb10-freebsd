/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _VT_SHARE_H_
#define _VT_SHARE_H_

#include <sys/types.h>
#include <sys/bus.h>

#include "vt_share_abi.h"

struct vt_share_output;
struct vt_share_output_desc {
	uint32_t	 vso_abi;		/* VT_SHARE_ABI_VERSION */
	const char	*vso_provider;		/* provider name, <= 15 chars */
	device_t	 vso_dev;		/* the PCI device that scans it out (required) */
	const char	*vso_connector;		/* connector name, 1..31 chars [A-Za-z0-9._-] */
	uintptr_t	 vso_vbase;		/* kernel mapping, provider-owned */
	uint32_t	 vso_width, vso_height, vso_stride, vso_bpp;	/* bpp 16, 24 or 32 */
	uint32_t	 vso_roff, vso_goff, vso_boff, vso_rlen, vso_glen, vso_blen;
	const char	*vso_memattr;		/* for the JSON only, e.g. "WC" or "Device-nGnRE" */
	int		 vso_connector_order;
};
struct vt_share_output_ops {
	void	(*vso_enter)(void *softc);
	void	(*vso_leave)(void *softc);
};
int	vt_share_output_register(const struct vt_share_output_desc *,
	    const struct vt_share_output_ops *, void *softc, struct vt_share_output **);
void	vt_share_output_park(struct vt_share_output *);
void	vt_share_output_unpark(struct vt_share_output *);
int	vt_share_output_unregister(struct vt_share_output *);
int	vt_share_firmware_live(device_t dev);

#endif
