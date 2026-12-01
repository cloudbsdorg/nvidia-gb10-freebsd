/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_test.c - the semaphore pool of a device: the slots, the CPU wait on
 * the OS event, the wait-any, the CPU signal with its wake, the device loss
 * and the external semaphore descriptor.
 */
#include <sys/types.h>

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
	/* the allocation of a slot can fail */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_sem_pool_alloc(other, &c), NVRM_E_NOMEM);
	fail_calloc_at(0);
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
	/* the client close takes the pool with it */
	nvrm_client_close(cl);
	nvrm_fake_mem_stats_get(&after);
	CHECK_EQ(after.objects, before.objects);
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
	/* the drain of a descriptor that cannot be read fails */
	close(fd);
	CHECK_EQ(nvrm_event_drain(ev), -1);
	CHECK_EQ(nvrm_event_poll(ev, 0), -1);
	CHECK_EQ(errno, EBADF);
	nvrm_event_close(ev);
	nvrm_event_close(NULL);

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
	pool = make_pool(cl, 4);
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
	X("signal", test_signal)				\
	X("export", test_export_import)			\
	X("event", test_event_object)			\
	X("event", test_event_no_descriptor)		\
	X("event", test_event_other_client)		\
	N("noevent", test_backend_without_event,	\
	  "the registry is shared with the other tests")

T_TABLE(sem_tests, LIST);

int
main(void)
{
	t_run(sem_tests, sizeof(sem_tests) / sizeof(sem_tests[0]));
	return (t_done("sem_test"));
}
