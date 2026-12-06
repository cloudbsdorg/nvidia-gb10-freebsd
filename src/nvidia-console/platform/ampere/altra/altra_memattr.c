/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The scanout memory attribute on a platform whose PCIe host bridge cannot
 * take Normal non-cacheable mappings of device memory: the attribute the
 * nvidia driver reports for its write-combining mappings.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/proc.h>
#include <sys/sysctl.h>

#include "nvidia_console_memattr.h"

#define ALTRA_WC_ACTIVE_SYSCTL	"hw.nvidia.altra_device_wc_active"
#define ALTRA_WC_DEVICE		"Device-nGnRE"
#define ALTRA_WC_NORMAL		"Normal-NC"

static const char *
altra_memattr(void)
{
	char name[] = ALTRA_WC_ACTIVE_SYSCTL;
	size_t length;
	int active, error;

	active = 0;
	length = sizeof(active);
	error = kernel_sysctlbyname(curthread, name, &active, &length, NULL, 0,
	    NULL, 0);
	if (error != 0)
		return (NULL);	/* the sysctl exists only on this platform */
	return (active != 0 ? ALTRA_WC_DEVICE : ALTRA_WC_NORMAL);
}

static struct nvc_memattr_provider altra_memattr_provider = {
	.memattr = altra_memattr
};
NVC_MEMATTR_PROVIDER(altra_memattr_provider);
