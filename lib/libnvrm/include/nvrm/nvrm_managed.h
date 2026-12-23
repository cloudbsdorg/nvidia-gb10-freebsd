/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_managed.h - libnvrm: the managed-memory session (nvrm_managed(3)).
 */
#ifndef _NVRM_MANAGED_H_
#define _NVRM_MANAGED_H_

#include <sys/cdefs.h>
#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_mem.h>

/*
 * ---- The managed session (nvrm_managed(3)) --------------------------------
 *
 * A session is the process's view of the UVM device: one VA space shared by
 * every GPU added to it.  nvrm_managed_open() binds the session to the
 * calling process; nvrm_managed_gpu_add() registers one client's GPU, its
 * VA space and, when it names one, its compute channel; nvrm_managed_alloc()
 * makes a managed range, which has the same address on the CPU and on every
 * GPU of the session.  A session opened here is only for the process that
 * opened it: a fork() child may close it and release what it holds, nothing
 * else (NVRM_E_DENIED, the queries too).
 *
 * Errors are the library's: NVRM_E_OPEN (the UVM device node is missing),
 * NVRM_E_IO (a system call failed), NVRM_E_RM (the module refused a request;
 * the status is in the session's message), NVRM_E_BUSY (the address is taken,
 * or work is still running), NVRM_E_RANGE (no room, or a length that does
 * not fit), NVRM_E_NOTSUP (the backend has no UVM transport), NVRM_E_AGAIN
 * (the module answered EAGAIN: its lock was busy, or a resource is short for
 * now; repeat the call).
 *
 * Where the message of a failure is: nvrm_managed_open() has no session yet
 * and tells it only in its err buffer.  nvrm_managed_close() tells it in its
 * err buffer (when there is one); when the channels do not drain
 * (NVRM_E_BUSY) the session is still open and nvrm_managed_errmsg() has the
 * same text, but after any other answer the session is closed, the handle
 * must not be used again, and nvrm_managed_errmsg() only says so.  Every
 * other call (gpu_add, gpu_remove, chan_register, chan_unregister, alloc,
 * free, range_get, info_get) has no buffer and tells it only in
 * nvrm_managed_errmsg().
 *
 * Structures with a size member: 0 or the size of the structure.
 */
typedef struct nvrm_managed nvrm_managed;

/*
 * What the module is asked at initialisation.  NVRM_MANAGED_DISABLE_HMM turns
 * the module's heterogeneous memory management off; NVRM_MANAGED_MULTI_PROCESS
 * asks for its multi-process sharing mode.  Both only select the module's
 * mode: neither relaxes the ownership rule above, a fork() child is refused
 * (NVRM_E_DENIED) whatever the flags.  0 is the default of both; leave them 0
 * unless the module's own documentation asks for a mode.
 */
#define NVRM_MANAGED_DISABLE_HMM	0x1
#define NVRM_MANAGED_MULTI_PROCESS	0x2
#define NVRM_MANAGED_KNOWN_FLAGS	(NVRM_MANAGED_DISABLE_HMM | \
					    NVRM_MANAGED_MULTI_PROCESS)

typedef struct nvrm_managed_params {
	uint32_t	size;		/* sizeof(nvrm_managed_params); 0 means that */
	uint32_t	flags;		/* NVRM_MANAGED_* */
} nvrm_managed_params;

typedef struct nvrm_managed_gpu_params {
	uint32_t	size;		/* sizeof(nvrm_managed_gpu_params); 0 means that */
	uint32_t	flags;		/* none yet: must be 0 */
	nvrm_chan	*chan;		/* a channel to register (any engine), or NULL */
} nvrm_managed_gpu_params;

#define NVRM_MANAGED_HUGE_PAGE		(2ULL * 1024 * 1024)

typedef struct nvrm_managed_alloc_params {
	uint32_t	size;		/* sizeof(nvrm_managed_alloc_params); 0 means that */
	uint32_t	flags;		/* none yet: must be 0 */
	uint64_t	bytes;		/* the length asked for */
	/* 0: the library picks an address NVRM_MANAGED_HUGE_PAGE aligned.
	 * Else the address, a multiple of the host page size: it is both the
	 * CPU address and the GPU address. */
	uint64_t	fixed;
} nvrm_managed_alloc_params;

typedef struct nvrm_managed_range_info {
	uint32_t	size;
	uint32_t	reserved;
	uint64_t	addr;		/* CPU address = GPU address */
	uint64_t	requested;	/* bytes asked for */
	uint64_t	length;		/* bytes mapped: requested, rounded up */
} nvrm_managed_range_info;

typedef struct nvrm_managed_info {
	uint32_t	size;
	uint32_t	gpus;		/* GPUs registered */
	uint32_t	channels;	/* channels registered */
	uint32_t	ranges;		/* live ranges */
	uint64_t	requested_bytes, mapped_bytes;
} nvrm_managed_info;

__BEGIN_DECLS
/* cl names the backend the session talks through (its UVM transport) and the
 * process that owns it; the client is not registered: nvrm_managed_gpu_add()
 * does that.  A failure says why in err, a buffer of at least one byte (the
 * message is cut to fit; NVRM_MANAGED_ERRLEN holds all of it). */
#define NVRM_MANAGED_ERRLEN	160
int	nvrm_managed_open(nvrm_client *cl, const nvrm_managed_params *p,
	    nvrm_managed **mp, char *err, size_t errlen);
/* One line about the most recent call on the session: "" when it succeeded.
 * Not the message of nvrm_managed_open() (its err has it) and, once
 * nvrm_managed_close() has closed the session, not that of the close (its
 * err has it). */
const char *nvrm_managed_errmsg(nvrm_managed *m);
/* Drain the registered channels, unmap every range, unregister in reverse
 * order and close the descriptors.  NVRM_E_BUSY when work did not drain:
 * the session is left as it was.  Any other error is the first refusal of a
 * step, close(2) of the two descriptors included (NVRM_E_IO); the later
 * steps still ran and the session is gone, and err (which may be NULL) says
 * what was refused, cut to errlen bytes with the NUL.  Accepts NULL.  A
 * handle that was closed is refused with NVRM_E_INVAL, and err says so;
 * after NVRM_OK err is "". */
int	nvrm_managed_close(nvrm_managed *m, char *err, size_t errlen);
int	nvrm_managed_gpu_add(nvrm_managed *m, nvrm_client *cl,
	    const nvrm_managed_gpu_params *p);
int	nvrm_managed_gpu_remove(nvrm_managed *m, nvrm_client *cl);
int	nvrm_managed_chan_register(nvrm_managed *m, nvrm_chan *ch);
/* Waits for the work of a live channel first (a dead one is not waited for),
 * for NVRM_CHAN_WAIT_DEFAULT_NS; NVRM_E_BUSY when it does not drain, and the
 * channel stays registered.  The session's other calls wait meanwhile. */
int	nvrm_managed_chan_unregister(nvrm_managed *m, nvrm_chan *ch);
int	nvrm_managed_alloc(nvrm_managed *m, const nvrm_managed_alloc_params *p,
	    nvrm_managed_range_info *out);
int	nvrm_managed_free(nvrm_managed *m, uint64_t addr);
int	nvrm_managed_range_get(nvrm_managed *m, uint64_t addr,
	    nvrm_managed_range_info *out);
int	nvrm_managed_info_get(nvrm_managed *m, nvrm_managed_info *info);
__END_DECLS

#endif /* _NVRM_MANAGED_H_ */
