/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_platform.h - what differs by host CPU architecture, behind one
 * capability.  A platform is one directory, platform/<arch>/, that defines one
 * nvrm_platform and names it once in platform/nvrm_platforms.def; the memory
 * core and the backends ask the platform and name no architecture.  Not
 * installed.
 *
 * The capability today is the memory attribute of a CPU mapping of video
 * memory (README, "Memory attributes on arm64").
 */
#ifndef _NVRM_PLATFORM_H_
#define _NVRM_PLATFORM_H_

#include <stdbool.h>

#include <nvrm/nvrm.h>

typedef struct nvrm_platform {
	bool		native;		/* this is the host the library was built for */
	bool		fallback;	/* the host when no platform is native */
	/* The attribute (NVRM_ATTR_*) a CPU mapping of video memory gets, given
	 * what the OS layer reported about write-combining being the device
	 * attribute (NVRM_HAVE() false: it did not say). */
	int		(*vidmem_attr)(const nvrm_u64 *device_wc);
} nvrm_platform;

/* The host the library runs on: the native platform, else the fallback. */
const nvrm_platform *nvrm_platform_host(void);
/* A platform by the name platform/nvrm_platforms.def gives it, or NULL (the
 * fake backend's NVRM_FAKE_HOST). */
const nvrm_platform *nvrm_platform_by_name(const char *name);

#endif /* _NVRM_PLATFORM_H_ */
