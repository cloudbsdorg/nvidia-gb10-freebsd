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
 *   NVRM_FAKE_PROFILE  comma list of profiles, one GPU each.  The profiles
 *                      are made-up test data, linked into test builds only
 *                      (tests/libnvrm/fixtures/nvrm_fake_profiles.c): discrete
 *                      (the default), unified, untabled, unknown, gb100,
 *                      sparse, altra.  The installed library has none: it
 *                      refuses every name, and a run without the variable
 *                      lists no GPU.
 *   NVRM_FAKE_PROGRESS thread[:MICROSECONDS]: the engine is a thread that runs one
 *                      ring entry of each channel per tick, so submitted
 *                      work finishes while the program goes on; the doorbell
 *                      runs nothing.  Unset: everything runs at the doorbell.
 *   NVRM_FAKE_MAX_CHANNELS  N: the fake gives at most N live channels (the RM's
 *                      own limit is a property of the board, not known here;
 *                      unset: no limit).
 *   NVRM_FAKE_VA_PLACEMENT  high: the fake places each address-space reservation
 *                      at the top of the space of the profile (top down), as an
 *                      RM may for a 57-bit space; unset: the address the core
 *                      picked.
 *   NVRM_FAKE_HOST     arm64: the host the altra profile stands for.
 *   NVRM_FAKE_FAIL     a comma separated list (an unknown name refuses every
 *                      open; a name asked for that never happened is said
 *                      at close): open, version, list, gpu_open, limit: make that step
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
 *                      submit: the doorbell faults the channel: a submit
 *                      reports the loss (NVRM_E_LOST) with its point and
 *                      its accepted count already recorded;
 *                      stall: the second doorbell of each channel does not
 *                      start the engine, so the work published for it is
 *                      not answered (a wait for it runs into its deadline);
 *                      noevent: the work is done and the semaphore written,
 *                      and no event wakes anything: every wait ends by its
 *                      slice, as on a card whose completion event never
 *                      arrives.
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
#define PROFILE_NAME_ECHO_MAX	8
/* A GPU id of the fake backend: the index is above, the profile below. */
#define FAKE_GPU_ID_INDEX_SHIFT	8
#define FAKE_GPU_ID_PROFILE_MASK	0xffU

#define NO_REASON	0
#define FAKE_VA_BIG_PAGE	(64ULL * 1024)
#define FAKE_VA_GRANULE	(128ULL * 1024)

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
	/* The system memory the GPU can reach, in bytes: the size of the pool
	 * of shared memory (0: the small default pool of the tests). */
	uint64_t	system_bytes;
	/* The width of the GPU virtual address space (0: 49).  The RM takes it from
	 * the highest GMMU format the chip has (kern_gmmu_gm107.c, maxVASize):
	 * version 2 is 49 bits (Turing, Ampere, Ada), version 3 is 57 bits
	 * (Hopper and the Blackwell parts). */
	unsigned	va_bits;
	/* The host's cache line size. */
	uint64_t	atom_size;
	/* The big page size of the VA space and the alignment of a fixed
	 * reservation (the larger of the big page size and the compression
	 * page size), in bytes, when a card said them (0: the simulated 64 KiB
	 * and 128 KiB). */
	uint64_t	va_big_page, va_granule;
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
/* The profile a run without NVRM_FAKE_PROFILE uses: the first made-up one in a
 * test build, none (an empty name: no GPU) in the installed library. */
extern const char *const nvrm_fake_profile_default;

extern const fake_profile *const nvrm_fake_profiles;
extern int nvrm_fake_inject_monitor_on;
extern unsigned nvrm_fake_inject_monitor_bits;
extern uint32_t nvrm_fake_inject_engine;

int	nvrm_fake_progress_check(char *err, size_t errlen);
void	nvrm_fake_progress_stop(void);
/* NVRM_FAKE_FAIL is a comma separated list (nvrm_fake_fail.c). */
int	nvrm_fake_fail_asked(const char *name);
int	nvrm_fake_fail(const char *name);
int	nvrm_fake_fail_check(char *err, size_t errlen);
void	nvrm_fake_fail_report(void);
void	nvrm_fake_fail_closed(void);
void	nvrm_fake_fail_opened(void);
void	nvrm_fake_profile_names(char *buf, size_t len);
int	nvrm_fake_roundtrip(nvrm_gpu *g);
int	nvrm_fake_gpu_monitor(nvrm_gpu *g, nvrm_monitor_stats *out);
int	nvrm_fake_gpu_memory(nvrm_gpu *g, bool shared, uint64_t *free_bytes,
	    uint64_t *total_bytes);
int	nvrm_fake_gpu_processes(nvrm_gpu *g, nvrm_monitor_process *list,
	    unsigned max, unsigned *count, int *reason);

#endif
