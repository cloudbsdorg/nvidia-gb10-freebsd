/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_priv.h - what the files of the fake backend share
 * (nvrm_fake*.c). The fake backend (NVRM_BACKEND=fake) has the same ops as
 * the RM backend, over synthetic data, for the hardware-free test suite and
 * for CI on machines without a GPU.
 *
 *
 * Environment:
 *   NVRM_FAKE_PROFILE  comma list of profiles, one GPU each (default
 *                      "discrete"): discrete, unified, untabled, unknown,
 * sparse,
 *                      altra
 *   NVRM_FAKE_FAIL     open, version, list, gpu_open, limit: make that step
 *                      fail, so callers' error paths run without hardware;
 *                      nogpu: list no GPU (a success with zero devices);
 *                      processes, monitor: the process list, or the
 *                      statistics, fail (NVRM_E_IO), so the callers'
 *                      provider-failure paths run.
 *                      chancreate: refuse the channel create with a
 *                      message of its own;
 *                      nocopygraphics: refuse a channel that has the copy
 *                      engine and a graphics engine (NVRM_E_NOTSUP), as the
 *                      RM backend does today;
 *                      stall: the second doorbell of each channel does not
 *                      start the engine, so the work published for it is
 *                      not answered (a wait for it runs into its deadline).
 *
 * Every query makes one real ioctl round trip on a descriptor the backend
 * owns, so the Capsicum limits (rights and the ioctl allow list) are
 * exercised exactly like the RM backend's.
 */
#ifndef NVRM_FAKE_PRIV_H
#define NVRM_FAKE_PRIV_H

#include "nvrm_internal.h"

#include <sys/types.h>
#include <sys/filio.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "nvrm_fake.h"

/* Sizes of the fake memory, in the unit they are written in. */
#define FAKE_KIB(n)	((uint64_t)(n) * 1024)
#define FAKE_MIB(n)	(FAKE_KIB(n) * 1024)
/* The longest part of an unknown profile name the refusal repeats. */
#define PROFILE_NAME_ECHO_MAX	32
/* A GPU id of the fake backend: the index is above, the profile below. */
#define FAKE_GPU_ID_INDEX_SHIFT	8
#define FAKE_GPU_ID_PROFILE_MASK	0xffU

#define NO_REASON	0

typedef struct fake_profile {
	const char	*name;
	uint64_t	val[NVRM_P_COUNT];
	uint64_t	tpc_mask[NVRM_MAX_GPCS];
	int		fail[NVRM_P_COUNT];	/* reason, or 0 */
	const char	*uuid;
	const char	*vbios;
	const char	*gsp_firmware;
	const char	*device_name;
	int		sfail[NVRM_SP_COUNT];
	const uint32_t	*classes;
	unsigned	nclasses;
	int		classes_fail;
	nvrm_fake_monitor mon;
	/* The zcull information of the graphics engine. */
	nvrm_zcull_info	zcull;
	int		zcull_fail;
	/* The host's cache line size. */
	uint64_t	atom_size;
	int		atom_fail;
} fake_profile;

/* room for a name and the ", " after it in the message about an unknown one
 * (core_test checks that every name of the table is shorter) */
#define PROFILE_NAME_MAX	24

struct nvrm_backend {
	int		fd;
	const char	*fail;		/* NVRM_FAKE_FAIL, or "" */
	unsigned	nprofiles;
	const fake_profile *sel[NVRM_MAX_GPUS];
};

struct nvrm_gpu {
	nvrm_backend		*be;
	const fake_profile	*p;
	uint32_t		id;
};

/* The most profiles the fake backend lists: the room of the names in the
 * message about an unknown one. */
#define NVRM_FAKE_PROFILES_MAX	16
extern const unsigned nvrm_fake_profile_total;

extern fake_profile nvrm_fake_profiles[];
extern int nvrm_fake_inject_monitor_on;
extern unsigned nvrm_fake_inject_monitor_bits;
extern uint32_t nvrm_fake_inject_engine;

void	nvrm_fake_profile_names(char *buf, size_t len);
int	nvrm_fake_roundtrip(nvrm_gpu *g);
int	nvrm_fake_gpu_monitor(nvrm_gpu *g, nvrm_monitor_stats *out);
int	nvrm_fake_gpu_processes(nvrm_gpu *g, nvrm_monitor_process *list,
	    unsigned max, unsigned *count, int *reason);

#endif
