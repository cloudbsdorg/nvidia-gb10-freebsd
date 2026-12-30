/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_support.h - the helpers, the test seams and the fake backend's controls
 *   the files of the library share.  Included only through nvrm_internal.h.
 */
#ifndef _NVRM_SUPPORT_H_
#define _NVRM_SUPPORT_H_

/* A message of an object copied, under the object's lock, into a buffer of
 * the calling thread that belongs to the object (nvrm_mem.c). */
#define NVRM_THREAD_MSG_BYTES	160
char	*nvrm_thread_buffer(const void *key);
const char *nvrm_thread_msg(const void *key, pthread_mutex_t *mu,
	    const char *text);

/* Whether a client handle is alive (nvrm_client_open() made it and
 * nvrm_client_close() has not been called on it). */
int	nvrm_client_is_live(const nvrm_client *cl);
/* The managed session's hooks of the client and the channel. */
void	nvrm_managed_client_release(nvrm_client *cl);
int	nvrm_managed_chan_release(nvrm_chan *ch);
/* Close every event of a client (the client is closing). */
void	nvrm_event_release(nvrm_client *cl);
/* Destroy every semaphore pool of a client that is still live (the client
 * is closing). */
void	nvrm_sem_pool_release(nvrm_client *cl);
/* Test seams: stand in for poll(2), kqueue(2) and kevent(2); NULL is the
 * real one. */
extern int (*nvrm_poll_hook)(struct pollfd *, nfds_t, int);
extern int (*nvrm_kqueue_hook)(void);
struct kevent;
struct timespec;
extern int (*nvrm_kevent_hook)(int, const struct kevent *, int,
    struct kevent *, int, const struct timespec *);
/* The room of the reason an event gave the kqueue up. */
#define NVRM_EVENT_NOTE_BYTES	160
/* The reason an event waits with poll(2) and not with the kqueue; empty
 * when it waits with the kqueue. */
const char *nvrm_event_note(const nvrm_event *ev);

/* The monotonic clock and the deadlines the waits use. */
static inline uint64_t
nvrm_now_ns(void)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((uint64_t)ts.tv_sec * NVRM_NSEC_PER_SEC + (uint64_t)ts.tv_nsec);
}

/* The deadline of a wait: UINT64_MAX means no limit. */
static inline uint64_t
nvrm_make_deadline(uint64_t timeout_ns)
{
	uint64_t now;

	if (timeout_ns == UINT64_MAX)
		return (UINT64_MAX);
	now = nvrm_now_ns();
	return (timeout_ns > UINT64_MAX - now ? UINT64_MAX : now + timeout_ns);
}

static inline int
nvrm_deadline_reached(uint64_t deadline)
{
	return (deadline != UINT64_MAX && nvrm_now_ns() >= deadline);
}

/* A structure's size member: zero or the current size, else invalid. */
static inline int
nvrm_size_ok(uint32_t size, size_t want)
{
	return (size == 0 || size == want);
}

/* The capability of an index below NVRM_NCAPS_ALL: the ones the backend
 * reports, then the ones the library derives. */
static inline const nvrm_u64 *
nvrm_info_cap(const nvrm_device_info *info, unsigned index)
{
	return (index < NVRM_NCAPS ? &info->caps[index] :
	    &info->lib_caps[index - NVRM_NCAPS]);
}

/* The index of the semaphores and events capabilities. */
enum nvrm_libcap {
	NVRM_LIBCAP_SEMAPHORES = 0,
	NVRM_LIBCAP_EVENTS
};

/* Index of the os_device_wc_active flag in nvrm_device_info.caps[]. */
#define NVRM_CAPIDX_OS_DEVICE_WC (NVRM_P_CAP_OS_DEVICE_WC - NVRM_P_CAP_DMABUF)

/* Test seam: nonzero stands for "this process is in capability mode". */
extern int (*nvrm_capmode_hook)(void);
/* Test seam: runs at the start of the adoption of a new object, before the
 * client's list of objects is changed.  The client lock is held there: the
 * test uses the seam to hold the threads at the same point, and to see that
 * the lock keeps them apart. */
extern void (*nvrm_mem_adopt_hook)(void);

/* The fake backend's software GPU: read or write through a GPU address, as
 * the GPU would (tests).  Returns 0, or NVRM_FAKE_FAULT_*. */
#define NVRM_FAKE_FAULT_UNMAPPED	1
#define NVRM_FAKE_FAULT_READONLY	2
int	nvrm_fake_gpu_access(nvrm_client *cl, uint64_t va, void *buf,
	    size_t len, int write);

/* Fake channel faults and its test controls. */
#define NVRM_FAKE_CHAN_ERR_UNSUPPORTED	13
#define NVRM_FAKE_CHAN_ERR_MMU		31
/* The option NVRM_FAKE_FOREIGN_KERNELS=count: off by default.  A kernel that
 * is not the fake's own faults the channel; with the option it is counted as
 * launched and nothing is computed.  The first use is said on stderr. */
int	nvrm_fake_foreign_kernels(void);
void	nvrm_fake_foreign_read(void);
/* How many frees, unmaps and releases of address space the fake saw while a
 * live channel of the client had an unfinished point. */
uint64_t nvrm_fake_busy_releases(void);
void	nvrm_fake_chan_manual(int on);
/* Test seam: the copy class is bound on its subchannel, as a backend that
 * pushes SET_OBJECT at the start of its channel has done (nothing is counted).
 * A copy method on a channel whose copy class is not bound is refused. */
void	nvrm_fake_chan_bind_copy(nvrm_chan *ch);
/* Test seam: GP_GET moves when an entry is fetched, up to two entries ahead
 * of the pushbuffer that runs (a step is one fetch or one pushbuffer). */
void	nvrm_fake_chan_lag(int on);
int	nvrm_fake_chan_step(nvrm_chan *ch, unsigned max_entries);
void	nvrm_fake_chan_fault(nvrm_chan *ch, uint32_t code);
typedef struct nvrm_fake_chan_counts {
	uint64_t	entries, methods, nops, releases, acquires;
	uint64_t	copies, bytes_copied, ignored, doorbells;
	uint64_t	launches;
	/* launches of a kernel that is not the fake's own, counted and not
	 * computed (NVRM_FAKE_FOREIGN_KERNELS=count); a run that has any is
	 * not a result of computing */
	uint64_t	foreign_launches;
	uint64_t	icache_invals;	/* instruction cache invalidates */
} nvrm_fake_chan_counts_t;
nvrm_fake_chan_counts_t nvrm_fake_chan_counts(nvrm_chan *ch);
/* How many channels the fake backend holds (tests). */
extern unsigned nvrm_fake_chan_count(void);
/* Test seam: the class the fake grants on the compute subchannel (0: its own). */
void	nvrm_fake_chan_compute_class(uint32_t cls);
/* Test trace: gp_put and doorbell report their enum nvrm_chan_event codes. */
extern void (*nvrm_fake_chan_event_hook)(int);

/* The fake memory test seam: the public counters plus the objects the
 * last-close sweep found leaked (more references held than the wrappers a
 * fork child released). */
typedef struct nvrm_fake_mem_test_stats {
	nvrm_fake_mem_stats	base;
	unsigned		leaked_objects;
} nvrm_fake_mem_test_stats;
void	nvrm_fake_mem_test_stats_get(nvrm_fake_mem_test_stats *st);
/* Plant a leak: hold a reference on the object of a wrapper that nothing
 * releases (tests). */
void	nvrm_fake_mem_test_leak_ref(nvrm_bmem *m);

/* Capsicum helper shared by the backends (nvrm_cap.c). */
int	nvrm_cap_limit_fd(int fd, const unsigned long *cmds, unsigned ncmds);
/* Limit a spare descriptor (mapping or export) to what it is for. */
int	nvrm_cap_limit_desc(int fd, int kind);

/* Field and capability descriptors (nvrm_fields.c); one definition. */
#define NVRM_STRINGIFY_(x)	#x
#define NVRM_STRINGIFY(x)	NVRM_STRINGIFY_(x)
/* Most GPCs an enabled-unit mask can describe (the masks are 32 bits). */
#define NVRM_MAX_GPCS	32

/* The reason member of a field, by kind; aborts on a kind it does not know. */
int	*nvrm_field_reason(nvrm_device_info *info, const nvrm_field *f);

extern const nvrm_field nvrm_fields[];
extern const unsigned nvrm_nfields;
/* The JSON schema of a field (nvrm_json.c): the shape of its value.  It
 * comes from the kind of the field and its chip family flag, never from its
 * name: a string field named "family" in another group is a string like any
 * other. */
const char *nvrm_field_schema(const nvrm_field *f);
/* The rows nvrm_info_field() returned at NVRM_1.0 (the table's first rows, in
 * their 1.0 order; every later row is after them).  nvrm_compat.c serves
 * exactly these to a caller bound to the NVRM_1.0 symbols. */
#define NVRM_NFIELDS_1_0	30
/* The one definition of "added after NVRM_1.0": a row whose member sits at or
 * after rm_sm_version in nvrm_device_info.  nvrm_compat.c and core_test both
 * use it; core_test ties NVRM_NFIELDS_1_0 to it (the first NVRM_NFIELDS_1_0
 * rows are not added after 1.0, every later row is). */
#define NVRM_ADDED_AFTER_1_0(off)					\
	((off) >= offsetof(nvrm_device_info, rm_sm_version))
/* The NVRM_1.0 versions of the field-table calls (nvrm_compat.c, shared
 * library only). */
unsigned nvrm_info_nfields_1_0(void);
const nvrm_field *nvrm_info_field_1_0(unsigned index);
extern const char *const nvrm_group_names[];
extern const unsigned nvrm_ngroups;

/* The device emitter over a given field table (tests pass their own). */
int	nvrm_json_device_fields(const nvrm_device *dev, FILE *fp,
	    const nvrm_field *tab, unsigned n);

/* Allocation seam: the tests make the Nth allocation fail. */
#ifdef NVRM_FAULT_INJECT
void	*nvrm_test_calloc(size_t n, size_t sz);
#define NVRM_CALLOC(n, sz)	nvrm_test_calloc((n), (sz))
#else
#define NVRM_CALLOC(n, sz)	calloc((n), (sz))
#endif

#endif /* _NVRM_SUPPORT_H_ */
