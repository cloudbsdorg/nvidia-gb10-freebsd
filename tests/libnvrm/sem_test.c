/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_test.c - the semaphore pool of a device: the slots, the CPU wait on
 * the OS event, the wait-any, the CPU signal with its wake, the device loss
 * and the external semaphore descriptor.
 */
#include <sys/types.h>

#include <sys/event.h>
#include <sys/resource.h>

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvrm/nvrm_event.h>
#include <nvrm/nvrm_sem.h>

#include "nvrm_internal.h"
#include "nvrm_methods.h"
#include "nvrm_fake.h"
#include "t.h"
#include "fault_calloc.h"

#define NSEC_PER_MSEC	1000000ULL
/* The memory of a pool is made in whole pages. */
#define TEST_PAGE_BYTES	4096ULL
/* A memory that holds more slots than a pool may have. */
#define TEST_BIG_BYTES	(1024ULL * 1024)

static nvrm_ctx *ctx;

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

/* The monotonic clock in milliseconds. */
static uint64_t
now_ms(void)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / NSEC_PER_MSEC);
}

static void
setup(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	char err[200];

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	nvrm_fake_chan_manual(0);
	nvrm_fake_chan_lag(0);
	nvrm_fake_event_fail(0);
	nvrm_fake_event_drain_hook = NULL;
	nvrm_sem_spin_iters = NVRM_SEM_SPIN_ITERS;
	nvrm_chan_slice_ns = NVRM_CHAN_SLICE_DEFAULT_NS;
	nvrm_poll_hook = NULL;
	nvrm_kqueue_hook = NULL;
	nvrm_kevent_hook = NULL;
	nvrm_getpid_hook = NULL;
	fail_calloc_at(0);
}

static void
teardown(nvrm_client *cl)
{
	if (cl != NULL)
		nvrm_client_close(cl);
	if (ctx != NULL)
		nvrm_close(ctx);
	ctx = NULL;
	nvrm_fake_event_fail(0);
	nvrm_fake_event_drain_hook = NULL;
	nvrm_sem_spin_iters = NVRM_SEM_SPIN_ITERS;
	nvrm_chan_slice_ns = NVRM_CHAN_SLICE_DEFAULT_NS;
	nvrm_poll_hook = NULL;
	nvrm_kqueue_hook = NULL;
	nvrm_kevent_hook = NULL;
	nvrm_getpid_hook = NULL;
	nvrm_fake_chan_manual(0);
	fail_calloc_at(0);
}

/* The pid of another process: the client then belongs to a fork() child. */
static pid_t
other_pid(void)
{
	return (getpid() + 1);
}

static nvrm_client *
open_client(void)
{
	nvrm_open_opts o = { .flags = NVRM_OPEN_ALLOW_MAP };
	nvrm_client *cl = NULL;
	char err[200];

	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err)), NVRM_OK);
	return (cl);
}

static nvrm_sem_pool *
make_pool(nvrm_client *cl, unsigned slots)
{
	nvrm_sem_pool_params p = { .slots = slots };
	nvrm_sem_pool *pool = NULL;

	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_OK);
	CHECK(pool != NULL);
	return (pool);
}

/* A pushbuffer in system memory, mapped for the GPU and for the CPU. */
typedef struct pb {
	nvrm_mem	*mem;
	uint64_t	va;
	uint32_t	*cpu;
} pb;

static int
pb_make(nvrm_client *cl, pb *p, size_t dwords)
{
	size_t bytes = (dwords * sizeof(uint32_t) + 4095) & ~(size_t)4095;
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = bytes };
	nvrm_va_params vp = { .bytes = bytes };
	nvrm_gpu_map_params gp = { .length = bytes };
	int rc;

	memset(p, 0, sizeof(*p));
	rc = nvrm_mem_alloc(cl, &mp, &p->mem);
	if (rc != NVRM_OK)
		return (rc);
	rc = nvrm_va_reserve(cl, &vp, &p->va);
	if (rc != NVRM_OK)
		return (rc);
	gp.va = p->va;
	rc = nvrm_mem_map_gpu(p->mem, &gp);
	if (rc != NVRM_OK)
		return (rc);
	rc = nvrm_mem_map_cpu(p->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
	    (void **)&p->cpu);
	if (rc != NVRM_OK)
		return (rc);
	memset(p->cpu, 0, bytes);
	return (NVRM_OK);
}

static void
pb_drop(nvrm_client *cl, pb *p)
{
	if (p->cpu != NULL)
		(void)nvrm_mem_unmap_cpu(p->mem);
	if (p->mem != NULL)
		nvrm_mem_free(p->mem);
	if (p->va != 0)
		(void)nvrm_va_release(cl, p->va);
	memset(p, 0, sizeof(*p));
}

/* The channel that releases a pool slot, and the thread that steps it. */
static nvrm_chan *step_chan;

static void *
stepper(void *arg)
{
	(void)arg;
	usleep(30000);
	(void)nvrm_fake_chan_step(step_chan, 8);
	return (NULL);
}

/* The thread that raises the wake of a client without touching a value. */
static nvrm_client *raise_client;

static void *
raiser(void *arg)
{
	(void)arg;
	usleep(30000);
	nvrm_fake_event_raise(raise_client->bc);
	return (NULL);
}

/* The poll that fails once with EINTR, then behaves. */
static int poll_calls;

static int
eintr_poll(struct pollfd *pfd, nfds_t n, int timeout)
{
	if (poll_calls++ == 0) {
		errno = EINTR;
		return (-1);
	}
	return (poll(pfd, n, timeout));
}

/* The poll that always fails. */
static int
failing_poll(struct pollfd *pfd, nfds_t n, int timeout)
{
	(void)pfd;
	(void)n;
	(void)timeout;
	errno = EBADF;
	return (-1);
}

/* The kqueue that is refused. */
static int
refusing_kqueue(void)
{
	errno = EMFILE;
	return (-1);
}

/* The kevent that is refused: a registration, and a wait. */
static int kevent_errno = EBADF;
static int kevent_calls_left;

static int
refusing_kevent(int kq, const struct kevent *chg, int nchg, struct kevent *out,
    int nout, const struct timespec *to)
{
	(void)kq;
	(void)chg;
	(void)nchg;
	(void)out;
	(void)nout;
	(void)to;
	errno = kevent_errno;
	return (-1);
}

/* The kevent that works for a number of calls and is refused after them. */
static int
kevent_then_refuse(int kq, const struct kevent *chg, int nchg,
    struct kevent *out, int nout, const struct timespec *to)
{
	if (kevent_calls_left-- > 0)
		return (kevent(kq, chg, nchg, out, nout, to));
	return (refusing_kevent(kq, chg, nchg, out, nout, to));
}

/* The kevent that reports an error in the event it returns. */
static int
error_kevent(int kq, const struct kevent *chg, int nchg, struct kevent *out,
    int nout, const struct timespec *to)
{
	if (nchg != 0)
		return (kevent(kq, chg, nchg, out, nout, to));
	memset(out, 0, sizeof(*out));
	out->flags = EV_ERROR;
	out->data = ENOMEM;
	return (1);
}

/* The kevent that is cut short by a signal once, then behaves. */
static int kevent_interrupts;

static int
eintr_kevent(int kq, const struct kevent *chg, int nchg, struct kevent *out,
    int nout, const struct timespec *to)
{
	if (nchg == 0 && kevent_interrupts++ == 0) {
		errno = EINTR;
		return (-1);
	}
	return (kevent(kq, chg, nchg, out, nout, to));
}

/* ---- the pool ---------------------------------------------------------- */

static void
test_pool_arguments(void)
{
	nvrm_sem_pool_params p = { .slots = 4 };
	nvrm_sem_pool *pool = (nvrm_sem_pool *)(uintptr_t)1;
	nvrm_client *cl, *plain;
	unsigned n;
	int rc;
	char err[200];

	setup();
	cl = open_client();
	p.size = 1;
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_E_INVAL);
	CHECK(pool == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "params.size") != NULL);
	p.size = 0;
	p.flags = 1;
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "flags") != NULL);
	p.flags = 0;
	p.reserved = 1;
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_E_INVAL);
	p.reserved = 0;
	p.slots = NVRM_SEM_SLOTS_MAX + 1;
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "slots") != NULL);
	p.slots = 4;

	/* no number of slots: the default one */
	{
		nvrm_sem_pool_params d = { .slots = 0 };
		nvrm_sem_pool *dp = NULL;

		CHECK_EQ(nvrm_sem_pool_create(cl, &d, &dp), NVRM_OK);
		CHECK(dp != NULL);
		nvrm_sem_pool_destroy(dp);
	}
	/* a client without the mapping right cannot make a pool */
	plain = NULL;
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &plain, err,
	    sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_create(plain, &p, &pool), NVRM_E_DENIED);
	CHECK(strstr(nvrm_client_errmsg(plain), "NVRM_OPEN_ALLOW_MAP") != NULL);
	nvrm_client_close(plain);

	/* the two allocations of the create */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_E_NOMEM);
	fail_calloc_at(2);
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_E_NOMEM);
	fail_calloc_at(0);

	/* the backend refuses to open the event */
	nvrm_fake_event_fail(0x1);
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_E_OPEN);
	nvrm_fake_event_fail(0);

	/* the memory cannot be made */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_ALLOC, 1);
	CHECK(nvrm_sem_pool_create(cl, &p, &pool) != NVRM_OK);
	nvrm_fake_mem_fail_clear();

	/* the reservation cannot be made */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_VA_RESERVE, 1);
	CHECK(nvrm_sem_pool_create(cl, &p, &pool) != NVRM_OK);
	nvrm_fake_mem_fail_clear();

	/* the GPU mapping cannot be made */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_MAP_GPU, 1);
	CHECK(nvrm_sem_pool_create(cl, &p, &pool) != NVRM_OK);
	nvrm_fake_mem_fail_clear();

	/* the CPU mapping cannot be made */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_MAP_CPU, 1);
	CHECK(nvrm_sem_pool_create(cl, &p, &pool) != NVRM_OK);
	nvrm_fake_mem_fail_clear();

	/* every allocation of the create, one at a time */
	for (n = 1; n < 20; n++) {
		fail_calloc_at(n);
		rc = nvrm_sem_pool_create(cl, &p, &pool);
		fail_calloc_at(0);
		if (rc == NVRM_OK) {
			nvrm_sem_pool_destroy(pool);
			break;
		}
		CHECK_EQ(rc, NVRM_E_NOMEM);
		CHECK(pool == NULL);
	}
	CHECK(n > 2 && n < 20);

	/* a fork() child may only release what it holds */
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_E_DENIED);
	CHECK(strstr(nvrm_client_errmsg(cl), "did not open the client") != NULL);
	nvrm_getpid_hook = NULL;

	teardown(cl);
}

static void
test_pool_slots(void)
{
	nvrm_sem_pool *pool, *other;
	nvrm_sem_slot *a, *b, *c, *d;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 2);
	other = make_pool(cl, 2);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &a), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &b), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &c), NVRM_E_NOSLOT);
	CHECK(c == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "no free slot") != NULL);
	/* a slot is a place in the table of the pool: handing one out
	 * allocates nothing, so it cannot fail for memory */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_sem_pool_alloc(other, &c), NVRM_OK);
	CHECK_EQ(calloc_calls, 0);
	fail_calloc_at(0);
	CHECK_EQ(nvrm_sem_pool_free(other, c), NVRM_OK);
	/* a slot of another pool is not a slot of this one */
	CHECK_EQ(nvrm_sem_pool_alloc(other, &d), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_free(pool, d), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "does not belong") != NULL);
	CHECK_EQ(nvrm_sem_pool_free(pool, a), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &c), NVRM_OK);
	nvrm_sem_pool_destroy(pool);
	nvrm_sem_pool_destroy(other);
	nvrm_sem_pool_destroy(NULL);
	teardown(cl);
}

static void
test_pool_values(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot, *second;
	nvrm_client *cl;
	uint64_t va, va2, value;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_OK);
	CHECK(va != 0);
	CHECK((va & 7) == 0);
	/* the next slot is the next eight bytes */
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &second), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, second, &va2), NVRM_OK);
	CHECK_EQ(va2, va + NVRM_SEM_SLOT_BYTES);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_OK);
	CHECK_EQ(value, 0);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 42), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_OK);
	CHECK_EQ(value, 42);
	/* the pool is system memory: the device's own memory is untouched */
	{
		nvrm_fake_mem_stats before, after;
		nvrm_sem_pool *syspool;

		nvrm_fake_mem_stats_get(&before);
		syspool = make_pool(cl, 4);
		nvrm_fake_mem_stats_get(&after);
		CHECK(after.sys_free < before.sys_free);
		CHECK_EQ(after.vram_free, before.vram_free);
		nvrm_sem_pool_destroy(syspool);
	}
	/* a slot of another pool is refused */
	CHECK_EQ(nvrm_sem_pool_read(pool, NULL, &value), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, NULL, &va), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_wait(pool, NULL, 1, 0), NVRM_E_INVAL);
	{
		nvrm_sem_ext ext;
		int fd = -1;

		CHECK_EQ(nvrm_sem_export(pool, NULL, &fd, &ext), NVRM_E_INVAL);
		CHECK(fd == -1);
		/* the export descriptor cannot be made */
		nvrm_fake_mem_fail(NVRM_FAKE_OP_EXPORT, 1);
		CHECK(nvrm_sem_export(pool, slot, &fd, &ext) != NVRM_OK);
		nvrm_fake_mem_fail_clear();
	}
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* The client close destroys the pools that are still live. */
static void
test_pool_client_close(void)
{
	nvrm_fake_mem_stats before, after;
	nvrm_sem_pool *pool;
	nvrm_client *cl;

	setup();
	nvrm_fake_mem_stats_get(&before);
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK(pool != NULL);
	nvrm_fake_mem_stats_get(&after);
	CHECK(after.objects > before.objects);
	CHECK(after.reservations > before.reservations);
	/* destroying a pool gives the memory and the reservation back at
	 * once, not at the close of the client */
	{
		nvrm_fake_mem_stats mid = after;
		nvrm_event *first_event = cl->events;
		nvrm_sem_pool *second = make_pool(cl, 4);

		/* the pool's event is closed with it */
		CHECK(cl->events != first_event);
		nvrm_fake_mem_stats_get(&after);
		CHECK(after.objects > mid.objects);
		nvrm_sem_pool_destroy(second);
		nvrm_fake_mem_stats_get(&after);
		CHECK_EQ(after.objects, mid.objects);
		CHECK_EQ(after.reservations, mid.reservations);
		CHECK(cl->events == first_event);
	}
	/* the client close takes the pool with it */
	nvrm_client_close(cl);
	nvrm_fake_mem_stats_get(&after);
	CHECK_EQ(after.objects, before.objects);
	CHECK_EQ(after.reservations, before.reservations);
	teardown(NULL);
}

/* ---- the wait ---------------------------------------------------------- */

static void
test_wait_already_there(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 5), NVRM_OK);
	/* the value is there: the wait ends at once */
	CHECK_EQ(nvrm_sem_wait(pool, slot, 5, 0), NVRM_OK);
	/* the compare is circular: a value below the current one is reached */
	CHECK_EQ(nvrm_sem_wait(pool, slot, 3, 0), NVRM_OK);
	/* a value above the current one is not */
	CHECK_EQ(nvrm_sem_wait(pool, slot, 7, NSEC_PER_MSEC), NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_client_errmsg(cl), "timed out") != NULL);
	/* the compare is circular: a value that wrapped around is not
	 * reached by a waiter that wants a small one */
	CHECK_EQ(nvrm_sem_signal(pool, slot, UINT64_MAX), NVRM_OK);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, NSEC_PER_MSEC), NVRM_E_TIMEOUT);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

static void
test_wait_timeout(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;
	uint64_t start, elapsed;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	start = now_ms();
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	elapsed = now_ms() - start;
	CHECK(elapsed >= 50);
	CHECK(elapsed < 5000);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* The submit and the wait: the GPU releases the slot and the waiter wakes
 * on the event, not on the slice. */
static void
test_wait_woken(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_gp_entry e;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_chan *ch;
	pthread_t tid;
	nvrm_client *cl;
	pb push;
	uint64_t va, start, elapsed;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_OK);
	CHECK_EQ(pb_make(cl, &push, NVRM_RELEASE_SEG_DWORDS), NVRM_OK);
	(void)nvrm_release_segment(push.cpu, va, 1);
	e = (nvrm_gp_entry){ .va = push.va, .dwords = NVRM_RELEASE_DWORDS };
	CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
	/* the work runs only when the test says so */
	nvrm_fake_chan_manual(1);
	step_chan = ch;
	CHECK_EQ(pthread_create(&tid, NULL, stepper, NULL), 0);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	/* the slice is long: a wake that comes from the slice would take
	 * ten seconds, and the test would not finish */
	nvrm_chan_slice_ns = 10ULL * 1000 * NSEC_PER_MSEC;
	start = now_ms();
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 5ULL * 1000 * NSEC_PER_MSEC),
	    NVRM_OK);
	elapsed = now_ms() - start;
	CHECK(elapsed < 1000);
	CHECK(pthread_join(tid, NULL) == 0);
	nvrm_chan_destroy(ch);
	pb_drop(cl, &push);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* A wake without a value releases nobody: the wait still ends at its
 * deadline. */
static void
test_wait_stale_wake(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	pthread_t tid;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	raise_client = cl;
	CHECK_EQ(pthread_create(&tid, NULL, raiser, NULL), 0);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 500 * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	CHECK(pthread_join(tid, NULL) == 0);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* A wait on a dead device is lost, not a timeout. */
static void
test_wait_device_lost(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_chan *ch;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
	/* the channel faults and nobody flushes it again */
	nvrm_fake_chan_fault(ch, 31);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 5ULL * 1000 * NSEC_PER_MSEC),
	    NVRM_E_LOST);
	CHECK(strstr(nvrm_client_errmsg(cl), "device is lost") != NULL);
	nvrm_chan_destroy(ch);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

static void
test_wait_any(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *a, *b;
	nvrm_sem_wait_req reqs[2];
	unsigned which = 99;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &a), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &b), NVRM_OK);
	reqs[0].slot = a;
	reqs[0].value = 1;
	reqs[1].slot = b;
	reqs[1].value = 2;
	/* no slot at all */
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 0, &which, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_wait_any(pool, NULL, 2, &which, 0), NVRM_E_INVAL);
	/* a slot of another pool */
	reqs[1].slot = NULL;
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 2, &which, 0), NVRM_E_INVAL);
	reqs[1].slot = b;
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 2, &which, 0), NVRM_E_TIMEOUT);
	CHECK_EQ(nvrm_sem_signal(pool, b, 2), NVRM_OK);
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 2, &which, 0), NVRM_OK);
	CHECK_EQ(which, 1);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* A wait with no spin at all: the value is read once and the wait is over. */
static void
test_wait_without_spin(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 4), NVRM_OK);
	/* the spin is empty: the first read finds the value */
	nvrm_sem_spin_iters = 0;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 4, 0), NVRM_OK);
	nvrm_sem_spin_iters = NVRM_SEM_SPIN_ITERS;
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* The value appears while the waiter is between its two reads: the waiter
 * must find it there and not sleep on. */
static nvrm_sem_pool *drain_pool;
static nvrm_sem_slot *drain_slot;

static void
signal_in_drain(nvrm_bclient *bc)
{
	(void)bc;
	CHECK_EQ(nvrm_sem_signal(drain_pool, drain_slot, 1), NVRM_OK);
}

static void
test_wait_value_in_drain(void)
{
	nvrm_client *cl;

	setup();
	cl = open_client();
	drain_pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(drain_pool, &drain_slot), NVRM_OK);
	nvrm_fake_event_drain_hook = signal_in_drain;
	CHECK_EQ(nvrm_sem_wait(drain_pool, drain_slot, 1,
	    5ULL * 1000 * NSEC_PER_MSEC), NVRM_OK);
	nvrm_fake_event_drain_hook = NULL;
	nvrm_sem_pool_destroy(drain_pool);
	teardown(cl);
}

/* A wait with no limit at all: it ends when the value arrives. */
static nvrm_sem_pool *limit_pool;
static nvrm_sem_slot *limit_slot;
static int signaller_rc;

static void *
signaller(void *arg)
{
	(void)arg;
	usleep(30000);
	/* The result is checked by the main thread: the check counter of the
	 * harness belongs to one thread. */
	signaller_rc = nvrm_sem_signal(limit_pool, limit_slot, 1);
	return (NULL);
}

static void
test_wait_no_limit(void)
{
	pthread_t tid;
	nvrm_client *cl;
	uint64_t start, elapsed;

	setup();
	cl = open_client();
	limit_pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(limit_pool, &limit_slot), NVRM_OK);
	signaller_rc = -1;
	CHECK_EQ(pthread_create(&tid, NULL, signaller, NULL), 0);
	start = now_ms();
	CHECK_EQ(nvrm_sem_wait(limit_pool, limit_slot, 1, UINT64_MAX), NVRM_OK);
	elapsed = now_ms() - start;
	CHECK(elapsed < 1000);
	CHECK(pthread_join(tid, NULL) == 0);
	CHECK_EQ(signaller_rc, NVRM_OK);
	nvrm_sem_pool_destroy(limit_pool);
	teardown(cl);
}

/* ---- the signal -------------------------------------------------------- */

static void
test_signal(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	/* a slot of another pool is refused */
	CHECK_EQ(nvrm_sem_signal(pool, NULL, 1), NVRM_E_INVAL);
	/* the backend cannot raise the wake */
	nvrm_fake_event_fail(0x2);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 1), NVRM_E_IO);
	nvrm_fake_event_fail(0);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- the external semaphore descriptor --------------------------------- */

static void
test_export_import(void)
{
	nvrm_sem_pool *pool, *imported;
	nvrm_sem_slot *slot, *islot;
	nvrm_sem_ext ext, bad;
	nvrm_client *cl, *cl2;
	unsigned n;
	int fd = -1, rc;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 9), NVRM_OK);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
	CHECK(fd >= 0);
	CHECK_EQ(ext.magic, NVRM_SEM_EXT_MAGIC);
	CHECK_EQ(ext.version, NVRM_SEM_EXT_VERSION);
	CHECK_EQ(ext.slot_bytes, NVRM_SEM_SLOT_BYTES);
	CHECK_EQ(ext.reserved, 0);
	CHECK_EQ(ext.pool_bytes, 4 * NVRM_SEM_SLOT_BYTES);
	CHECK(ext.slot < 4);

	/* a peer imports the pool and the slot */
	cl2 = open_client();
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot), NVRM_OK);
	CHECK(imported != NULL);
	CHECK(islot != NULL);
	{
		uint64_t value = 0;

		CHECK_EQ(nvrm_sem_pool_read(imported, islot, &value), NVRM_OK);
		CHECK_EQ(value, 9);
	}
	/* an imported pool has no GPU mapping and cannot be exported again */
	{
		uint64_t va = 0;

		CHECK_EQ(nvrm_sem_pool_slot_va(imported, islot, &va),
		    NVRM_E_NOTSUP);
	}
	CHECK_EQ(nvrm_sem_export(imported, islot, &fd, &bad), NVRM_E_NOTSUP);

	/* a descriptor that is not ours is refused */
	bad = ext;
	bad.magic = 1;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.version = 99;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.slot_bytes = 4;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.reserved = 1;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.pool_bytes = 0;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.pool_bytes = 3;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.slot = 99;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);

	/* the allocations of the import */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot), NVRM_E_NOMEM);
	fail_calloc_at(2);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot), NVRM_E_NOMEM);
	fail_calloc_at(3);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot), NVRM_E_NOMEM);
	fail_calloc_at(0);

	/* every allocation of the import, one at a time */
	for (n = 1; n < 20; n++) {
		fail_calloc_at(n);
		rc = nvrm_sem_import(cl2, fd, &ext, &imported, &islot);
		fail_calloc_at(0);
		if (rc == NVRM_OK) {
			nvrm_sem_pool_destroy(imported);
			imported = NULL;
			break;
		}
		CHECK_EQ(rc, NVRM_E_NOMEM);
		CHECK(imported == NULL);
	}
	CHECK(n > 3 && n < 20);

	/* the CPU mapping of the imported memory cannot be made */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_MAP_CPU, 1);
	CHECK(nvrm_sem_import(cl2, fd, &ext, &imported, &islot) != NVRM_OK);
	nvrm_fake_mem_fail_clear();

	/* the event of the importing client cannot be opened */
	nvrm_fake_event_fail(0x1);
	CHECK(nvrm_sem_import(cl2, fd, &ext, &imported, &islot) != NVRM_OK);
	nvrm_fake_event_fail(0);

	/* a descriptor that is not one */
	close(fd);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot) != NVRM_OK, 1);
	nvrm_client_close(cl2);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- the event --------------------------------------------------------- */

static void
test_event_object(void)
{
	nvrm_event *ev = NULL;
	nvrm_client *cl;
	int fd;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK(ev != NULL);
	fd = nvrm_event_fd(ev);
	CHECK(fd >= 0);
	CHECK(fcntl(fd, F_GETFD) != -1);
	/* nothing has happened: the poll waits and times out */
	CHECK_EQ(nvrm_event_poll(ev, 0), 0);
	/* the trigger makes the descriptor readable */
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, 100), 1);
	CHECK(nvrm_event_drain(ev) > 0);
	CHECK_EQ(nvrm_event_drain(ev), 0);
	/* the pipe takes the kqueue: the event waits with it */
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_close(NULL), NVRM_OK);
	/* a descriptor that cannot be read: the drain and the poll(2) wait
	 * fail (a kqueue forgets a descriptor that is closed, so this event
	 * waits with poll(2)) */
	nvrm_kqueue_hook = refusing_kqueue;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	nvrm_kqueue_hook = NULL;
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK_EQ(nvrm_event_poll(ev, 0), 0);
	fd = nvrm_event_fd(ev);
	close(fd);
	CHECK_EQ(nvrm_event_drain(ev), -1);
	CHECK_EQ(nvrm_event_poll(ev, 0), -1);
	CHECK_EQ(errno, EBADF);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);

	/* the backend refuses to open the event */
	nvrm_fake_event_fail(0x1);
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_OPEN);
	CHECK(ev == NULL);
	nvrm_fake_event_fail(0);

	/* the allocation of the event */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* the allocation of the backend's own event */
	fail_calloc_at(2);
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* an event still open when the client closes is closed with it */
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	teardown(cl);
}

/* The pipe of the fake event cannot be made: the descriptor limit of the
 * process is reached. */
static void
test_event_no_descriptor(void)
{
	struct rlimit rl, save;
	nvrm_event *ev = NULL;
	nvrm_client *cl;

	setup();
	cl = open_client();
	if (getrlimit(RLIMIT_NOFILE, &save) == 0) {
		rl = save;
		rl.rlim_cur = 3;	/* only the standard descriptors are left */
		if (setrlimit(RLIMIT_NOFILE, &rl) == 0) {
			CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_OPEN);
			CHECK(ev == NULL);
			(void)setrlimit(RLIMIT_NOFILE, &save);
		}
	}
	nvrm_client_close(cl);
	teardown(NULL);
}

/* The raise of one client leaves the descriptor of another one alone. */
static void
test_event_other_client(void)
{
	nvrm_event *ev1 = NULL, *ev2 = NULL;
	nvrm_client *cl1, *cl2;

	setup();
	cl1 = open_client();
	cl2 = open_client();
	CHECK_EQ(nvrm_event_open(cl1, &ev1), NVRM_OK);
	CHECK_EQ(nvrm_event_open(cl2, &ev2), NVRM_OK);
	nvrm_fake_event_raise(cl1->bc);
	CHECK_EQ(nvrm_event_poll(ev1, 0), 1);
	CHECK_EQ(nvrm_event_poll(ev2, 0), 0);
	CHECK(nvrm_event_drain(ev1) > 0);
	nvrm_event_close(ev1);
	nvrm_event_close(ev2);
	nvrm_client_close(cl2);
	teardown(cl1);
}

/* The wait that meets a signal that interrupts it, and the wait that
 * cannot poll at all. */
static void
test_wait_failures(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	/* The poll hook stands in for poll(2): the kqueue is refused, so the
	 * event of the pool waits with poll(2). */
	nvrm_kqueue_hook = refusing_kqueue;
	pool = make_pool(cl, 4);
	nvrm_kqueue_hook = NULL;
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	/* a signal interrupts the wait: the wait goes on */
	poll_calls = 0;
	nvrm_poll_hook = eintr_poll;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	nvrm_poll_hook = NULL;
	/* the poll cannot work at all */
	nvrm_poll_hook = failing_poll;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC), NVRM_E_IO);
	nvrm_poll_hook = NULL;
	/* the event cannot be drained */
	nvrm_fake_event_fail(0x4);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC), NVRM_E_IO);
	nvrm_fake_event_fail(0);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* A backend without an OS event: the pool is there, the wait is not. */
static void
test_backend_without_event(void)
{
	nvrm_backend_ops be = nvrm_backend_fake_ops;
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_event *ev = NULL;
	nvrm_client *cl;
	uint64_t value;

	setup();
	be.name = "fake-noevent";
	be.event = NULL;
	nvrm_registry_reset();
	CHECK_EQ(nvrm_backend_register(&be), NVRM_OK);
	{
		nvrm_enum_opts o = { .backend = "fake-noevent" };
		char err[200];

		CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	}
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_NOTSUP);
	CHECK(ev == NULL);
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC),
	    NVRM_E_NOTSUP);
	CHECK(strstr(nvrm_client_errmsg(cl), "no OS event") != NULL);
	/* the signal stores the value and says the wake did not happen */
	CHECK_EQ(nvrm_sem_signal(pool, slot, 3), NVRM_E_NOTSUP);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_OK);
	CHECK_EQ(value, 3);
	/* an imported pool of that backend has no event either */
	{
		nvrm_sem_pool *ip = NULL;
		nvrm_sem_slot *islot = NULL;
		nvrm_sem_ext ext;
		int fd = -1;

		CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
		CHECK_EQ(nvrm_sem_import(cl, fd, &ext, &ip, &islot), NVRM_OK);
		CHECK_EQ(nvrm_sem_wait(ip, islot, 1, 50 * NSEC_PER_MSEC),
		    NVRM_E_NOTSUP);
		nvrm_sem_pool_destroy(ip);
		close(fd);
	}
	nvrm_sem_pool_destroy(pool);
	nvrm_client_close(cl);
	nvrm_registry_reset();
	nvrm_registry_builtin();
	ctx = NULL;
}

/* ---- the message of a timeout ------------------------------------------ */

/* The timeout names the point (the slot and the value wanted), the value the
 * slot holds and the deadline. */
static void
test_wait_timeout_message(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *a, *b;
	nvrm_sem_wait_req reqs[2];
	nvrm_client *cl;
	unsigned which;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &a), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &b), NVRM_OK);
	CHECK_EQ(nvrm_sem_signal(pool, b, 2), NVRM_OK);
	CHECK_EQ(nvrm_sem_wait(pool, b, 7, 20 * NSEC_PER_MSEC), NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_client_errmsg(cl), "timed out after 20000000 ns") !=
	    NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "point 7 of slot 1") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "the slot holds 2") != NULL);
	/* a wait for several slots names the first and how many there are */
	reqs[0].slot = a;
	reqs[0].value = 3;
	reqs[1].slot = b;
	reqs[1].value = 9;
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 2, &which, 10 * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_client_errmsg(cl), "timed out after 10000000 ns") !=
	    NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "point 3 of slot 0 (the first of "
	    "2)") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "the slot holds 0") != NULL);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- handles that are not alive ------------------------------------------ */

/* A pool that was destroyed, and the pool of a client that was closed, are
 * refused by every call: nothing is read, nothing is written. */
static void
check_dead_pool(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	nvrm_sem_slot *out = (nvrm_sem_slot *)(uintptr_t)8;
	nvrm_sem_wait_req req = { .slot = slot, .value = 1 };
	nvrm_sem_ext ext;
	unsigned which = 77;
	uint64_t value = 1234, va = 4321;
	int fd = -5;

	memset(&ext, 0xa5, sizeof(ext));
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &out), NVRM_E_INVAL);
	CHECK(out == (nvrm_sem_slot *)(uintptr_t)8);
	CHECK_EQ(nvrm_sem_pool_free(pool, slot), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_E_INVAL);
	CHECK_EQ(va, 4321);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_E_INVAL);
	CHECK_EQ(value, 1234);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_wait_any(pool, &req, 1, &which, 0), NVRM_E_INVAL);
	CHECK_EQ(which, 77);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 1), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_E_INVAL);
	CHECK_EQ(fd, -5);
	CHECK_EQ(ext.magic, 0xa5a5a5a5a5a5a5a5ULL);
	/* destroying it again is not a second free */
	nvrm_sem_pool_destroy(pool);
}

static void
test_dead_handles(void)
{
	nvrm_sem_pool *pool, *other;
	nvrm_sem_slot *slot;
	nvrm_event *ev = NULL, *ev2;
	nvrm_client *cl, *gone;
	nvrm_sem_pool_params p = { .slots = 4 };
	nvrm_sem_ext ext;
	nvrm_sem_slot *islot;
	int fd = -1;

	setup();
	cl = open_client();
	/* a pool that was destroyed */
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
	nvrm_sem_pool_destroy(pool);
	check_dead_pool(pool, slot);
	/* a slot that was never alive */
	check_dead_pool(NULL, NULL);
	/* the pool of a client that was closed: the close destroyed it */
	gone = open_client();
	pool = make_pool(gone, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	nvrm_client_close(gone);
	check_dead_pool(pool, slot);
	/* nothing can be made on a client that was closed, or on none */
	other = (nvrm_sem_pool *)(uintptr_t)8;
	CHECK_EQ(nvrm_sem_pool_create(gone, &p, &other), NVRM_E_INVAL);
	CHECK(other == (nvrm_sem_pool *)(uintptr_t)8);
	CHECK_EQ(nvrm_sem_pool_create(NULL, &p, &other), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_import(gone, fd, &ext, &other, &islot), NVRM_E_INVAL);
	CHECK(other == (nvrm_sem_pool *)(uintptr_t)8);
	CHECK_EQ(nvrm_sem_import(NULL, fd, &ext, &other, &islot), NVRM_E_INVAL);
	ev = (nvrm_event *)(uintptr_t)8;
	CHECK_EQ(nvrm_event_open(gone, &ev), NVRM_E_INVAL);
	CHECK(ev == NULL);
	/* an event is closed once: the second close is an error */
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	ev2 = ev;
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_close(ev2), NVRM_E_INVAL);
	/* an event of a client that was closed went with the client */
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	teardown(cl);
	CHECK_EQ(nvrm_event_close(ev), NVRM_E_INVAL);
	close(fd);
}

/* A NULL where the call returns something is its own error and writes
 * nothing. */
static void
test_null_arguments(void)
{
	nvrm_sem_pool *pool, *out = (nvrm_sem_pool *)(uintptr_t)8;
	nvrm_sem_slot *slot, *islot = (nvrm_sem_slot *)(uintptr_t)8;
	nvrm_sem_pool_params p = { .slots = 4 };
	nvrm_sem_ext ext;
	nvrm_client *cl;
	uint64_t v = 5;
	int fd = -1;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_create(cl, NULL, &out), NVRM_E_INVAL);
	CHECK(out == (nvrm_sem_pool *)(uintptr_t)8);
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "somewhere to be returned") != NULL);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_export(pool, slot, NULL, &ext), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, NULL), NVRM_E_INVAL);
	CHECK_EQ(fd, -1);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
	CHECK_EQ(nvrm_sem_import(cl, fd, NULL, &out, &islot), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_import(cl, fd, &ext, NULL, &islot), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_import(cl, fd, &ext, &out, NULL), NVRM_E_INVAL);
	CHECK(out == (nvrm_sem_pool *)(uintptr_t)8);
	CHECK(islot == (nvrm_sem_slot *)(uintptr_t)8);
	/* a wait list of no slot at all is refused, and a wait on a slot of
	 * another pool names neither pool */
	CHECK_EQ(nvrm_sem_wait_any(pool, NULL, 0, NULL, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &v), NVRM_OK);
	CHECK_EQ(v, 0);
	close(fd);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- the kqueue and the fallback to poll(2) ------------------------------ */

/* The event waits on the kqueue when the descriptor takes it. */
static void
test_event_kevent(void)
{
	nvrm_event *ev = NULL;
	nvrm_client *cl;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(strlen(nvrm_event_note(ev)), 0);
	CHECK_EQ(nvrm_event_poll(ev, 0), 0);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	/* a timeout in whole seconds, and no timeout at all: the descriptor
	 * is readable, so neither waits */
	CHECK_EQ(nvrm_event_poll(ev, 2500), 1);
	CHECK_EQ(nvrm_event_poll(ev, -1), 1);
	CHECK(nvrm_event_drain(ev) > 0);
	CHECK_EQ(nvrm_event_poll(ev, 5), 0);
	/* a signal that cuts the wait short is reported, not retried */
	nvrm_kevent_hook = eintr_kevent;
	kevent_interrupts = 0;
	CHECK_EQ(nvrm_event_poll(ev, 5), -1);
	CHECK_EQ(errno, EINTR);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(nvrm_event_poll(ev, 5), 0);
	nvrm_kevent_hook = NULL;
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	teardown(cl);
}

/* A kqueue that cannot be made, and a registration that is refused, are not
 * failures: the event waits with poll(2) and keeps the reason. */
static void
test_event_fallback(void)
{
	nvrm_event *ev = NULL;
	nvrm_client *cl;

	setup();
	cl = open_client();
	nvrm_kqueue_hook = refusing_kqueue;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK(strstr(nvrm_event_note(ev), "kqueue() was refused") != NULL);
	CHECK(strstr(nvrm_event_note(ev), "Too many open files") != NULL);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, 100), 1);
	CHECK(nvrm_event_drain(ev) > 0);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	nvrm_kqueue_hook = NULL;

	/* the registration is refused, twice with different reasons */
	nvrm_kevent_hook = refusing_kevent;
	kevent_errno = EBADF;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK(strstr(nvrm_event_note(ev), "the kevent registration was refused: "
	    "Bad file descriptor") != NULL);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	kevent_errno = ENOMEM;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK(strstr(nvrm_event_note(ev), "Cannot allocate memory") != NULL);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);

	/* the registration works and the wait is refused: the event goes on
	 * with poll(2) at once, in the same call */
	nvrm_kevent_hook = kevent_then_refuse;
	kevent_calls_left = 1;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, 100), 1);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK(strstr(nvrm_event_note(ev), "the kevent wait was refused") != NULL);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);

	/* the event the kqueue reports an error for */
	nvrm_kevent_hook = error_kevent;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, 100), 1);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK(strstr(nvrm_event_note(ev), "Cannot allocate memory") != NULL);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	nvrm_kevent_hook = NULL;
	teardown(cl);
}

/* The wait that went on with poll(2) says so in the client's message, and a
 * wait that both the kqueue and poll(2) refuse fails with both reasons. */
static void
test_wait_fallback_message(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	nvrm_kevent_hook = refusing_kevent;
	kevent_errno = EBADF;
	pool = make_pool(cl, 4);
	nvrm_kevent_hook = NULL;
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	/* the value is there only after a drain: the waiter goes through the
	 * event, and the wake works on poll(2) */
	nvrm_fake_event_drain_hook = signal_in_drain;
	drain_pool = pool;
	drain_slot = slot;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 5ULL * 1000 * NSEC_PER_MSEC),
	    NVRM_OK);
	nvrm_fake_event_drain_hook = NULL;
	CHECK(strstr(nvrm_client_errmsg(cl), "the wait used poll(2): the kevent "
	    "registration was refused") != NULL);
	/* refused twice: the kqueue was given up, and poll(2) fails too */
	nvrm_poll_hook = failing_poll;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 2, 50 * NSEC_PER_MSEC), NVRM_E_IO);
	CHECK(strstr(nvrm_client_errmsg(cl), "the kevent registration was "
	    "refused: Bad file descriptor, and then poll(2) failed too: Bad "
	    "file descriptor") != NULL);
	nvrm_poll_hook = NULL;
	/* the kqueue works, and the wait is refused: the same message, at the
	 * wait */
	nvrm_sem_pool_destroy(pool);
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	nvrm_kevent_hook = kevent_then_refuse;
	kevent_calls_left = 0;
	nvrm_poll_hook = failing_poll;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC), NVRM_E_IO);
	CHECK(strstr(nvrm_client_errmsg(cl), "the kevent wait was refused") !=
	    NULL);
	nvrm_poll_hook = NULL;
	nvrm_kevent_hook = NULL;
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- fork -------------------------------------------------------------- */

/* The calls the backend gets from a fork child that act on the device: the
 * child owns no device state, so there must be none. */
static unsigned device_calls, quiesce_calls, forget_calls;
static int destroy_refused;

static int
fork_mem_free(nvrm_bmem *m, int owner, char *err, size_t errlen)
{
	device_calls += owner != 0;
	return (nvrm_fake_mem_ops.mem_free(m, owner, err, errlen));
}

static int
fork_unmap_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t length,
    int owner, char *err, size_t errlen)
{
	device_calls += owner != 0;
	return (nvrm_fake_mem_ops.unmap_gpu(m, r, va, length, owner, err,
	    errlen));
}

static int
fork_unmap_cpu(nvrm_bmem *m, void *addr, uint64_t cookie, int owner, char *err,
    size_t errlen)
{
	device_calls += owner != 0;
	return (nvrm_fake_mem_ops.unmap_cpu(m, addr, cookie, owner, err, errlen));
}

static int
fork_va_release(nvrm_bres *r, int owner, char *err, size_t errlen)
{
	device_calls += owner != 0;
	return (nvrm_fake_mem_ops.va_release(r, owner, err, errlen));
}

static int
fork_chan_destroy(nvrm_bchan *b, char *err, size_t errlen)
{
	if (destroy_refused) {
		snprintf(err, errlen, "refused");
		return (NVRM_E_RM);
	}
	return (nvrm_fake_chan_ops.destroy(b, err, errlen));
}

static int
fork_chan_quiesce(nvrm_bchan *b, char *err, size_t errlen)
{
	quiesce_calls++;
	return (nvrm_fake_chan_ops.quiesce(b, err, errlen));
}

static void
fork_chan_forget(nvrm_bchan *b)
{
	forget_calls++;
	nvrm_fake_chan_ops.forget(b);
}

/* A fork child holds a semaphore pool and a channel whose destroy was
 * refused: closing the client forgets both locally and calls the device for
 * nothing. */
static void
test_fork_child_release(void)
{
	nvrm_backend_ops be = nvrm_backend_fake_ops;
	nvrm_chan_ops co = nvrm_fake_chan_ops;
	nvrm_mem_ops mo = nvrm_fake_mem_ops;
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_chan *ch;
	nvrm_client *cl;

	setup();
	cl = open_client();
	co.destroy = fork_chan_destroy;
	co.quiesce = fork_chan_quiesce;
	co.forget = fork_chan_forget;
	be.chan = &co;
	mo.mem_free = fork_mem_free;
	mo.unmap_gpu = fork_unmap_gpu;
	mo.unmap_cpu = fork_unmap_cpu;
	mo.va_release = fork_va_release;
	cl->ops = &be;
	cl->mops = &mo;
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
	destroy_refused = 1;
	nvrm_chan_destroy(ch);
	destroy_refused = 0;
	device_calls = 0;
	quiesce_calls = 0;
	forget_calls = 0;
	nvrm_getpid_hook = other_pid;
	nvrm_client_close(cl);
	nvrm_getpid_hook = NULL;
	CHECK_EQ(device_calls, 0);
	CHECK_EQ(quiesce_calls, 0);
	CHECK_EQ(forget_calls, 1);
	CHECK_EQ(nvrm_fake_chan_count(), 0);
	/* the pool went with the client: its handle is not alive any more */
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, (uint64_t[1]){ 0 }), NVRM_E_INVAL);
	teardown(NULL);
}

/* ---- what the merge review found: peer input, NULL, dead handles ------- */

/* A peer's descriptor is untrusted: its pool size is checked against the
 * memory that was imported, and the slot count is capped like the creator's
 * own.  The honest descriptor at the edge of the memory still imports. */
static void
test_import_peer_lengths(void)
{
	nvrm_sem_pool *pool, *imported = NULL;
	nvrm_sem_slot *slot, *islot = NULL;
	nvrm_sem_ext ext, bad;
	nvrm_client *cl, *cl2;
	uint64_t value = 1;
	int fd = -1;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
	cl2 = open_client();
	/* more than the memory holds: 16 MiB of slots over one page */
	bad = ext;
	bad.pool_bytes = 16ULL * 1024 * 1024;
	bad.slot = 1000000;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	CHECK(imported == NULL && islot == NULL);
	/* one slot more than the page holds */
	bad = ext;
	bad.pool_bytes = TEST_PAGE_BYTES + NVRM_SEM_SLOT_BYTES;
	bad.slot = (unsigned)(TEST_PAGE_BYTES / NVRM_SEM_SLOT_BYTES);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	/* a size that does not fit the slot count of a 32-bit word */
	bad = ext;
	bad.pool_bytes = 0xfffffffffffffff8ULL;
	bad.slot = 0;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad.pool_bytes = (1ULL << 32) * NVRM_SEM_SLOT_BYTES;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	/* more slots than a pool may have, even when the memory is there */
	bad = ext;
	bad.pool_bytes = ((uint64_t)NVRM_SEM_SLOTS_MAX + 1) * NVRM_SEM_SLOT_BYTES;
	bad.slot = 0;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl2), "pool size") != NULL);
	/* more than the memory holds, with the memory named in the message */
	bad = ext;
	bad.pool_bytes = 2 * TEST_PAGE_BYTES;
	bad.slot = 0;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl2), "the imported memory holds") != NULL);
	/* the last slot of the memory is fine, and it reads */
	bad = ext;
	bad.pool_bytes = TEST_PAGE_BYTES;
	bad.slot = (unsigned)(TEST_PAGE_BYTES / NVRM_SEM_SLOT_BYTES) - 1;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(imported, islot, &value), NVRM_OK);
	CHECK_EQ(value, 0);
	CHECK_EQ(nvrm_sem_signal(imported, islot, 3), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(imported, islot, &value), NVRM_OK);
	CHECK_EQ(value, 3);
	close(fd);
	/* a memory that is big enough for more slots than a pool may have:
	 * the descriptor is held to the cap of a pool of our own, and the
	 * cap itself is the edge that still imports */
	{
		nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM,
		    .bytes = TEST_BIG_BYTES };
		nvrm_mem *big = NULL;
		int bigfd = -1;

		CHECK_EQ(nvrm_mem_alloc(cl, &mp, &big), NVRM_OK);
		CHECK_EQ(nvrm_mem_export_fd(big, &bigfd), NVRM_OK);
		bad = ext;
		bad.pool_bytes = ((uint64_t)NVRM_SEM_SLOTS_MAX + 1) *
		    NVRM_SEM_SLOT_BYTES;
		bad.slot = 0;
		CHECK_EQ(nvrm_sem_import(cl2, bigfd, &bad, &imported, &islot),
		    NVRM_E_INVAL);
		CHECK(strstr(nvrm_client_errmsg(cl2), "pool size") != NULL);
		bad.pool_bytes = (uint64_t)NVRM_SEM_SLOTS_MAX *
		    NVRM_SEM_SLOT_BYTES;
		bad.slot = NVRM_SEM_SLOTS_MAX - 1;
		CHECK_EQ(nvrm_sem_import(cl2, bigfd, &bad, &imported, &islot),
		    NVRM_OK);
		CHECK_EQ(nvrm_sem_pool_read(imported, islot, &value), NVRM_OK);
		close(bigfd);
		nvrm_mem_free(big);
	}
	nvrm_client_close(cl2);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* NULL where a call returns something is an error, never a crash; a closed
 * event is refused by every call that names it. */
static void
test_event_null_and_dead(void)
{
	nvrm_event *ev = NULL;
	nvrm_client *cl;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "somewhere to be returned") != NULL);
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK(nvrm_event_fd(ev) >= 0);
	CHECK_EQ(nvrm_event_wait_kind(ev) != NVRM_EVENT_WAIT_NONE, 1);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	/* the event is gone: nothing below may read it */
	errno = 0;
	CHECK_EQ(nvrm_event_poll(ev, 0), -1);
	CHECK_EQ(errno, EINVAL);
	errno = 0;
	CHECK_EQ(nvrm_event_drain(ev), -1);
	CHECK_EQ(errno, EINVAL);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_E_INVAL);
	CHECK_EQ(nvrm_event_fd(ev), -1);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_NONE);
	CHECK_EQ(strcmp(nvrm_event_note(ev), ""), 0);
	CHECK_EQ(nvrm_event_close(ev), NVRM_E_INVAL);
	/* and the same for a NULL event */
	errno = 0;
	CHECK_EQ(nvrm_event_poll(NULL, 0), -1);
	CHECK_EQ(errno, EINVAL);
	errno = 0;
	CHECK_EQ(nvrm_event_drain(NULL), -1);
	CHECK_EQ(errno, EINVAL);
	CHECK_EQ(nvrm_event_trigger(NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_event_fd(NULL), -1);
	CHECK_EQ(nvrm_event_wait_kind(NULL), NVRM_EVENT_WAIT_NONE);
	teardown(cl);
}

/* A slot that was given back is refused by every call, without anybody
 * reading it: the slot is a place in the pool's own table. */
static void
test_slot_after_free(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot, *again, *other;
	nvrm_sem_wait_req req;
	nvrm_client *cl;
	uint64_t value = 0, va = 0;
	unsigned which;
	int fd = -1;
	nvrm_sem_ext ext;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &other), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_free(pool, slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 1), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 0, 0), NVRM_E_INVAL);
	req.slot = slot;
	req.value = 0;
	CHECK_EQ(nvrm_sem_wait_any(pool, &req, 1, &which, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_free(pool, slot), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "not in use") != NULL);
	/* a pointer that is none of the pool's slots */
	CHECK_EQ(nvrm_sem_pool_read(pool, (nvrm_sem_slot *)(uintptr_t)8,
	    &value), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_read(pool, (nvrm_sem_slot *)((char *)other + 1),
	    &value), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_read(pool, (nvrm_sem_slot *)((char *)other +
	    TEST_PAGE_BYTES), &value), NVRM_E_INVAL);
	/* the other slot lives on, and the freed place is handed out again */
	CHECK_EQ(nvrm_sem_signal(pool, other, 5), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(pool, other, &value), NVRM_OK);
	CHECK_EQ(value, 5);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &again), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(pool, again, &value), NVRM_OK);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* Several threads of one client make and destroy pools and open and close
 * events: the client's lists are used under the client's lock. */
#define LIST_THREADS	4
#define LIST_ROUNDS	200

static void *
list_thread(void *arg)
{
	nvrm_client *cl = arg;
	nvrm_sem_pool_params p = { .slots = 2 };
	nvrm_sem_pool *pool;
	nvrm_event *ev;
	int i;

	for (i = 0; i < LIST_ROUNDS; i++) {
		if (nvrm_sem_pool_create(cl, &p, &pool) == NVRM_OK)
			nvrm_sem_pool_destroy(pool);
		if (nvrm_event_open(cl, &ev) == NVRM_OK)
			(void)nvrm_event_close(ev);
	}
	return (NULL);
}

static void
test_client_lists_threads(void)
{
	pthread_t t[LIST_THREADS];
	nvrm_client *cl;
	int i;

	setup();
	cl = open_client();
	for (i = 0; i < LIST_THREADS; i++)
		CHECK_EQ(pthread_create(&t[i], NULL, list_thread, cl), 0);
	for (i = 0; i < LIST_THREADS; i++)
		CHECK_EQ(pthread_join(t[i], NULL), 0);
	CHECK(cl->pools == NULL);
	CHECK(cl->events == NULL);
	teardown(cl);
}

#define LIST(X, N)						\
	X("pool", test_pool_arguments)			\
	X("pool", test_pool_slots)			\
	X("pool", test_pool_values)			\
	X("pool", test_pool_client_close)		\
	X("wait", test_wait_already_there)		\
	X("wait", test_wait_timeout)			\
	X("wait", test_wait_woken)			\
	X("wait", test_wait_stale_wake)			\
	X("wait", test_wait_device_lost)		\
	X("wait", test_wait_any)			\
	X("wait", test_wait_failures)			\
	X("wait", test_wait_without_spin)		\
	X("wait", test_wait_value_in_drain)		\
	X("wait", test_wait_no_limit)			\
	X("wait", test_wait_timeout_message)		\
	X("wait", test_wait_fallback_message)		\
	X("handle", test_dead_handles)			\
	X("handle", test_null_arguments)		\
	X("peerlen", test_import_peer_lengths)		\
	X("evdead", test_event_null_and_dead)		\
	X("slotfree", test_slot_after_free)		\
	X("threads", test_client_lists_threads)		\
	X("fork", test_fork_child_release)		\
	X("signal", test_signal)				\
	X("export", test_export_import)			\
	X("event", test_event_object)			\
	X("event", test_event_no_descriptor)		\
	X("event", test_event_other_client)		\
	X("event", test_event_kevent)			\
	X("event", test_event_fallback)			\
	N("noevent", test_backend_without_event,	\
	  "the registry is shared with the other tests")

T_TABLE(sem_tests, LIST);

int
main(void)
{
	t_run(sem_tests, sizeof(sem_tests) / sizeof(sem_tests[0]));
	return (t_done("sem_test"));
}
