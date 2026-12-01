/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_profile.c - the platform profile registry and the host page.
 *
 * A profile says how the memory of a kind of machine behaves (see
 * nvrm_profile in nvrm_internal.h).  The core never names a chip: a
 * provider registers a profile whose match function reads only what the
 * device reported, and the best match wins.  Two providers are built in.
 *
 *   discrete  video memory behind a BAR1 aperture; matches every device
 *             with the lowest score, so it is what a device that reports
 *             nothing gets.
 *   unified   one memory that the GPU and the CPU share.  It matches a GPU
 *             that reports no video memory, a system on a chip, or no BAR1
 *             aperture: video memory cannot be mapped for the CPU without
 *             one, so a VRAM allocation is system memory there.  A GPU
 *             whose "video memory" is the system memory reports a size
 *             (the RM sizes it as all of it), so the size alone does not
 *             decide.
 *
 * NVRM_PLATFORM (not read in a set-user-ID process; nvrm_mem.c) names a
 * profile and overrides the match, for a machine whose reports the
 * providers do not recognise yet.
 */
#include <sys/types.h>

#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"

#define MAX_PROFILES	8

static const nvrm_profile *profiles[MAX_PROFILES];
static unsigned nprofiles;
static pthread_once_t profiles_once = PTHREAD_ONCE_INIT;
long (*nvrm_host_page_hook)(void);

int
nvrm_profile_register(const nvrm_profile *p)
{
	if (nprofiles == MAX_PROFILES)
		return (NVRM_E_INVAL);
	if (p->name == NULL || p->match == NULL)
		return (NVRM_E_INVAL);
	if (p->usermode_desc != NVRM_DESC_MAP &&
	    p->usermode_desc != NVRM_DESC_MAP_CTL)
		return (NVRM_E_INVAL);
	if (p->sysmem_coherency < NVRM_COH_CACHED ||
	    p->sysmem_coherency > NVRM_COH_UNCACHED)
		return (NVRM_E_INVAL);
	profiles[nprofiles++] = p;
	return (NVRM_OK);
}

/* A known value of a field: the property the device reported. */
static int
known(const nvrm_u64 *f, uint64_t *v)
{
	if (!NVRM_HAVE(*f))
		return (0);
	*v = f->value;
	return (1);
}

static int
match_discrete(const nvrm_device_info *info)
{
	return (1);
}

static int
match_unified(const nvrm_device_info *info)
{
	uint64_t v;

	if (known(&info->vram_size, &v) && v == 0)
		return (30);
	if (known(&info->caps[NVRM_P_CAP_SOC - NVRM_P_CAP_DMABUF], &v) &&
	    v != 0)
		return (20);
	if (known(&info->bar1_size, &v) && v == 0)
		return (10);
	return (0);
}

const nvrm_profile nvrm_profile_discrete = {
	.name = "discrete",
	.match = match_discrete,
	.vidmem = 1,
	.usermode_desc = NVRM_DESC_MAP,
	.usermode_bar1 = 0,
	.sysmem_coherency = NVRM_COH_CACHED,
};

const nvrm_profile nvrm_profile_unified = {
	.name = "unified",
	.match = match_unified,
	.vidmem = 0,
	.usermode_desc = NVRM_DESC_MAP,
	.usermode_bar1 = 0,
	.sysmem_coherency = NVRM_COH_CACHED,
};

static void
register_builtins(void)
{
	(void)nvrm_profile_register(&nvrm_profile_discrete);
	(void)nvrm_profile_register(&nvrm_profile_unified);
}

void
nvrm_profile_reset(void)
{
	pthread_once(&profiles_once, register_builtins);
	nprofiles = 0;
}

void
nvrm_profile_builtin(void)
{
	nvrm_profile_reset();
	register_builtins();
}

unsigned
nvrm_profile_count(void)
{
	return (nprofiles);
}

const nvrm_profile *
nvrm_profile_select(const nvrm_device_info *info, const char *name)
{
	const nvrm_profile *best = NULL;
	int score, best_score = 0;
	unsigned i;

	pthread_once(&profiles_once, register_builtins);
	for (i = 0; i < nprofiles; i++) {
		if (name != NULL) {
			if (strcmp(profiles[i]->name, name) == 0)
				return (profiles[i]);
			continue;
		}
		score = profiles[i]->match(info);
		if (score > best_score) {
			best = profiles[i];
			best_score = score;
		}
	}
	return (best);
}

/* ---- the host page ------------------------------------------------------ */

uint64_t
nvrm_host_page(void)
{
	long pg = nvrm_host_page_hook != NULL ? nvrm_host_page_hook() :
	    sysconf(_SC_PAGESIZE);

	if (pg < 4096 || (pg & (pg - 1)) != 0)
		return (4096);
	return ((uint64_t)pg);
}
