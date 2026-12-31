/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_test_pool_cases.h - 1 test cases: pool_arguments of sem_test.  Included by sem_test.c, in order; not a file of its own.
 */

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
setup_profile(const char *profile)
{
	nvrm_enum_opts o = { .backend = "fake" };
	char err[200];

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", profile, 1);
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
setup(void)
{
	setup_profile("discrete");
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

/* A device whose classes have no row of limits, so that the host and the report
 * semaphore fields have the same limit (the "unknown" profile): the pool is
 * made all the same. */
static void
test_pool_equal_fields(void)
{
	nvrm_client *cl;

	setup_profile("unknown");
	cl = open_client();
	nvrm_sem_pool_destroy(make_pool(cl, 4));
	teardown(cl);
}

/* NVRM_FAKE_FAIL=noevent: the raise of an event wakes nothing. */
static void
test_event_lost(void)
{
	setenv("NVRM_FAKE_FAIL", "noevent", 1);
	setup();
	nvrm_fake_event_raise(NULL);
	teardown(NULL);
	unsetenv("NVRM_FAKE_FAIL");
}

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
