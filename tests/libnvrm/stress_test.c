#include <sys/types.h>
#include <sys/wait.h>

#include <inttypes.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_sem.h>

#include "nvtypes.h"
#include "class/cl906f.h"
#include "class/clc86f.h"
#include "nvmisc.h"

#include "nvrm_internal.h"
#include "nvrm_barrier.h"
#include "nvrm_methods.h"
#include "nvrm_fake.h"
#include "t.h"
#include "fault_calloc.h"

#include "chan_test/chan_test_support.h"
#include "chan_test/chan_test_support_release.h"
#include "nvrm_chan_priv.h"

enum {
	THREADS = 4, ROUNDS = 150,
	SEM_SLOTS = 4,
	WAIT_NS = 1000000,		/* a semaphore wait that times out */
	FORK_PAUSE_NS = 2000000,
	CHILD_SECONDS = 20,		/* a hang in a forked child is a failure */
	NSEC_PER_SECOND = 1000000000
};

static nvrm_client *shared;
static int stop;			/* atomic: the helper threads end */
static uint64_t deadline_ns;		/* NVRM_STRESS_SECONDS: run until then */

static uint64_t
stress_now(void)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((uint64_t)ts.tv_sec * NSEC_PER_SECOND + (uint64_t)ts.tv_nsec);
}

/* The rounds of a worker: a fixed number, or until the deadline the
 * environment gives. */
static int
keep_going(unsigned i)
{
	return (deadline_ns != 0 ? stress_now() < deadline_ns : i < ROUNDS);
}

/* The harness counters (t_checks) are plain integers: a worker thread counts
 * its own failures with an atomic and main reports them. */
static int worker_failures;
#define WORK_EQ(a, b) do { \
	if ((a) != (b)) \
		__atomic_add_fetch(&worker_failures, 1, __ATOMIC_SEQ_CST); \
} while (0)

static void *
worker(void *arg)
{
	nvrm_client *cl = shared;
	test_buf pb, src, dst;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e;
	nvrm_chan_params p = { .engines = NVRM_ENG_COPY, .entries = 8 };
	nvrm_chan *ch;
	unsigned i;

	(void)arg;
	WORK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	WORK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	WORK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	memset(src.cpu, 0x3c, 64);
	for (i = 0; keep_going(i); i++) {
		WORK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
		e = put_bound_copy(&pb, NVRM_FAKE_CLASS_COPY, &src, &dst);
		WORK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
		if (i % 3 != 0)
			WORK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
		/* every third channel is destroyed with work possibly in flight */
		nvrm_chan_destroy(ch);
	}
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	return (NULL);
}


/* Waits for a semaphore that is never released: every pass asks the client's
 * channels whether the device is lost (client_lost, with the channels held). */
static void *
sem_waiter(void *arg)
{
	nvrm_sem_pool_params pp = { .slots = SEM_SLOTS };
	nvrm_sem_pool *pool = NULL;
	nvrm_sem_slot *slot = NULL;

	(void)arg;
	WORK_EQ(nvrm_sem_pool_create(shared, &pp, &pool), NVRM_OK);
	WORK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	while (!__atomic_load_n(&stop, __ATOMIC_SEQ_CST))
		WORK_EQ(nvrm_sem_wait(pool, slot, 1, WAIT_NS), NVRM_E_TIMEOUT);
	nvrm_sem_pool_destroy(pool);
	return (NULL);
}

/* The channel half of the snapshot the managed layer takes: the channels held
 * and their status read, with no lock of the client held.  (The memory half
 * reads the bytes of the objects the CPU maps, which the other threads write
 * on purpose: ThreadSanitizer would report those, and they are no part of
 * this test.) */
static void *
snapper(void *arg)
{
	nvrm_chan_status st;
	nvrm_chan **v;
	unsigned n, i;

	(void)arg;
	while (!__atomic_load_n(&stop, __ATOMIC_SEQ_CST)) {
		WORK_EQ(nvrm_chan_pin_all(shared, &v, &n), NVRM_OK);
		for (i = 0; i < n; i++) {
			st = (nvrm_chan_status){ .size = sizeof(st) };
			WORK_EQ(nvrm_chan_status_get(v[i], &st), NVRM_OK);
		}
		nvrm_chan_unpin_all(v, n);
	}
	return (NULL);
}

/* Forks while the others work: the child destroys a channel of the client
 * (it takes no lock of the client) and leaves; a hang is a failure.  Only
 * with NVRM_STRESS_FORK set: a fork in a process of several threads under
 * ThreadSanitizer hangs the parent now and then even when the child does
 * nothing (a limit of the sanitizer: the same run hangs with the library's
 * fork handlers left out), so the sanitizer run does not fork. */
static void *
forker(void *arg)
{
	struct timespec nap = { 0, FORK_PAUSE_NS };
	nvrm_chan_params p = { .engines = NVRM_ENG_COPY, .entries = 8 };
	nvrm_chan *ch;
	int status;
	pid_t pid;

	(void)arg;
	while (!__atomic_load_n(&stop, __ATOMIC_SEQ_CST)) {
		WORK_EQ(nvrm_chan_create(shared, &p, &ch), NVRM_OK);
		pid = fork();
		if (pid == 0) {
			(void)alarm(CHILD_SECONDS);
			nvrm_chan_destroy(ch);
			_exit(0);
		}
		WORK_EQ(pid > 0, 1);
		status = -1;
		WORK_EQ(waitpid(pid, &status, 0), pid);
		WORK_EQ(WIFEXITED(status) && WEXITSTATUS(status) == 0, 1);
		nvrm_chan_destroy(ch);
		nanosleep(&nap, NULL);
	}
	return (NULL);
}

enum { HELPERS = 3, HELPERS_NO_FORK = 2 };

int
main(void)
{
	void *(*const helper[HELPERS])(void *) = { sem_waiter, snapper, forker };
	pthread_t t[THREADS], h[HELPERS];
	const char *secs = getenv("NVRM_STRESS_SECONDS");
	nvrm_client *cl;
	const int nh = getenv("NVRM_STRESS_FORK") != NULL ? HELPERS :
	    HELPERS_NO_FORK;

	setenv("NVRM_FAKE_PROGRESS", "thread:100", 1);
	setup();
	cl = open_client();
	shared = cl;
	if (secs != NULL)
		deadline_ns = stress_now() +
		    (uint64_t)strtoul(secs, NULL, 10) * NSEC_PER_SECOND;
	for (int i = 0; i < nh; i++)
		CHECK_EQ(pthread_create(&h[i], NULL, helper[i], NULL), 0);
	for (int i = 0; i < THREADS; i++)
		CHECK_EQ(pthread_create(&t[i], NULL, worker, NULL), 0);
	for (int i = 0; i < THREADS; i++)
		CHECK_EQ(pthread_join(t[i], NULL), 0);
	__atomic_store_n(&stop, 1, __ATOMIC_SEQ_CST);
	for (int i = 0; i < nh; i++)
		CHECK_EQ(pthread_join(h[i], NULL), 0);
	CHECK_EQ(worker_failures, 0);
	unsetenv("NVRM_FAKE_PROGRESS");
	teardown(cl);
	return (t_done("progress thread stress"));
}
