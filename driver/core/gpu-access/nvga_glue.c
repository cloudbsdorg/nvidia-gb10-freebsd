/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_glue.c - the GPU access check (Track #2374) and the wired GPU memory
 * accounting (Track #2376).  Our own file, compiled into nvidia.ko; the
 * rules are in nvga_policy.h and the interface is in nvga_glue.h.
 *
 * The access check answers two questions:
 *   - may this credential use this GPU?  (nvga_may_use_unit())
 *   - may this caller attach this GPU?  (nvga_check_attach())
 * The credential is the one of the calling thread, and the answer is per
 * credential and per jail: outside a jail the group that owns the device
 * nodes decides, in a jail the grant the administrator gave that jail
 * decides.  A jail is granted nothing by default.
 *
 * The RM asks its own question from its own threads, where there is no
 * credential of a user behind the question.  The credential of the client
 * that attached the GPU is kept for that reason, and a question without a
 * credential behind it is refused: the check fails closed.
 *
 * The accounting charges the memory the RM takes to the credential that
 * asked for it.  On this board the GPU has no memory of its own: every
 * allocation is wired system RAM, so an allocation without a limit lets one
 * user take the host's memory.  The bytes are charged per uid and per jail,
 * the kernel's own racct containers are charged too (so the uid and the jail
 * see the wired memory of the GPU), and an allocation over a limit is
 * refused before the memory is handed out.
 *
 * Locking: nvga_mtx is a leaf lock.  It is taken around the tables and the
 * counters only; it is never held across an RM call, and it is never held
 * while the racct lock is taken (the racct calls are made with it dropped).
 */
#ifdef NVGA_FAKE_KERNEL
/*
 * The userland test (tests/gpu_access_test.sh) compiles this file against
 * fakes of the kernel: tests/data/nvga_fakes.h stands in for the kernel
 * headers below and for the kernel calls this file makes.
 */
#include "nvga_fakes.h"
#else
#include "nv.h"
#include "nv-freebsd.h"

#include <sys/param.h>
#include <sys/bus.h>
#include <sys/conf.h>
#include <sys/jail.h>
#include <sys/kernel.h>
#include <sys/mutex.h>
#include <sys/osd.h>
#include <sys/racct.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/sx.h>
#include <sys/syslog.h>
#include <sys/time.h>
#include <sys/ucred.h>
#endif

#include "nvga_glue.h"

/*
 * NVGA_KERNEL_ACCOUNTING - 1 when this module was built against a kernel
 * that has the RACCT option, so racct_add_cred(), racct_sub_cred() and
 * racct_get_available() are the kernel's own functions; 0 when it was not.
 * Without RACCT, <sys/racct.h> turns the three calls into inline no-ops
 * that charge nothing and report no rule, so the module does not make
 * them: the memory is then charged to the driver's own per-uid and per-jail
 * buckets only, and hw.nvidia.gpu_kernel_accounting says 0.  The build
 * (scripts/build-shim.sh) passes -DRACCT exactly when the kernel has it.
 */
#ifdef RACCT
#define	NVGA_KERNEL_ACCOUNTING	1
#else
#define	NVGA_KERNEL_ACCOUNTING	0
#endif
#include "nvga_nodes.h"

/*
 * The mode and the group of the RM nodes are in nvga_nodes.h, so
 * nvidia-modeset.ko, which makes a node of its own, carries the same rule
 * without needing a symbol of ours.
 */
gid_t
nvga_device_gid(void)
{
	return (nvga_nodes_gid());
}

mode_t
nvga_device_mode(void)
{
	return (NVGA_NODES_MODE);
}

/* the state of the check and of the accounting */
static struct mtx nvga_mtx;
static int nvga_ready;
static struct nvga_rules nvga_rules;
static struct nvga_counter nvga_uid_totals[NVGA_UID_SLOTS];
static struct nvga_counter nvga_jail_totals[NVGA_UID_SLOTS];
static uint64_t nvga_wired_total;
static uint64_t nvga_wired_limit;		/* per credential, 0: unlimited */
static uint64_t nvga_wired_total_limit;	/* host wide, 0: unlimited */
static uint64_t nvga_denied_attaches;
static uint64_t nvga_refused_allocs;
static int nvga_max_clients = NVGA_MAX_CLIENTS;	/* per GPU, set by the administrator */

/*
 * Which jail is which.  A jail id is handed out again when a jail is
 * removed, so a grant written for "jail 3" would otherwise pass to the
 * next jail that takes the id 3.  Each jail that a grant is written for
 * gets a generation number (never used twice), kept in the jail's own OSD
 * slot: the kernel drops that data when the jail is destroyed, so a new
 * jail with the same id has none and no grant applies to it until the
 * administrator writes the grants again.
 */
static u_int nvga_osd_slot;		/* 0: no slot (the driver is not up) */
static uint64_t nvga_jail_gen_next = 1;
static struct sx nvga_stamp_sx;		/* one stamp at a time: the jail's value is set once */

/*
 * The clients of each GPU unit: one record per attach, with the credential
 * that attached it and the owner (the open file of the client) that will
 * give it back.
 *
 * The RM asks whether it may use a GPU from its own threads, where there
 * is no credential of a user behind the question.  The question is then
 * about the clients that hold the GPU, and not about the thread that asks.
 * Every client is asked, and one that is no longer allowed refuses the
 * question: a revoked grant, or a client that is not allowed, is never
 * covered by the right of another one.  A GPU with no client has nobody to
 * ask, and the answer is then no.
 */
struct nvga_client {
	const void	*owner;		/* NULL: the record is free */
	uint32_t	gpu_id;		/* the GPU as the RM named it when it was attached */
	struct ucred	*cred;		/* a reference */
};

static struct nvga_client nvga_clients[NVGA_MAX_UNITS][NVGA_MAX_CLIENTS];

/*
 * The size of the buffer the two string sysctls are read into is in
 * nvga_policy.h: it is derived from the longest string the two of them can
 * hold, so that a read never cuts a string in half.
 */

/* one charged allocation: what the memory was charged to, and to how much */
struct nvga_charge {
	void		*private;
	uint64_t	bytes;
	struct ucred	*cred;		/* a reference: the release needs it */
	uint32_t	uid;
	int		jail_id;
	int		system;		/* the driver's own: only the host total holds it */
	struct nvga_charge *next;
};

static struct nvga_charge *nvga_charges;

/* the log of the refusals is rate limited: this many lines a second */
#define	NVGA_LOG_PPS	5
static struct timeval nvga_log_last;
static int nvga_log_count;


/*
 * The parts of this file, one concern each.  They are included here, in
 * order, because the state above is static and shared by all of them.
 */
#include "nvga_init.inc"
#include "nvga_check.inc"
#include "nvga_wired.inc"
#include "nvga_format.inc"
#include "nvga_sysctl.inc"
