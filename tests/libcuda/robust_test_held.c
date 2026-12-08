/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_held.c - a call held in flight: the deterministic side of the
 * races, where a copy or a free waits until the test lets it go.
 */
#include <sys/types.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#include <pthread.h>
#include <pthread_np.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>
#include "cuda_internal.h"

#include "t_shared.h"
#include "robust_test_internal.h"

/* ---- a call held in flight: the deterministic side of the races --------- */

/* The fake memory calls this hook when a read, a write or a free starts.  The
 * first call of the armed kind waits until the test lets it go, so a copy or
 * a free is in flight for as long as the test wants. */
static struct {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	int op;			/* the kind that waits */
	int armed;		/* the next call of that kind waits */
	int entered;		/* a call waits now */
	int open;		/* let it go */
} gate = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0, 0 };

static void
gate_hook(int op, void *user)
{
	ROBUST_TEST_T_DONE_IS_USED();
	(void)user;
	pthread_mutex_lock(&gate.lock);
	if (gate.armed && op == gate.op) {
		gate.armed = 0;
		gate.entered = 1;
		pthread_cond_broadcast(&gate.cond);
		while (!gate.open)
			pthread_cond_wait(&gate.cond, &gate.lock);
	}
	pthread_mutex_unlock(&gate.lock);
}

static void
gate_arm(int op)
{
	pthread_mutex_lock(&gate.lock);
	gate.op = op;
	gate.armed = 1;
	gate.entered = 0;
	gate.open = 0;
	pthread_mutex_unlock(&gate.lock);
	cuda_fake_set_hook(gate_hook, NULL);
}

static void
gate_wait_entered(void)
{
	pthread_mutex_lock(&gate.lock);
	while (!gate.entered)
		pthread_cond_wait(&gate.cond, &gate.lock);
	pthread_mutex_unlock(&gate.lock);
}

static void
gate_open(void)
{
	pthread_mutex_lock(&gate.lock);
	gate.open = 1;
	pthread_cond_broadcast(&gate.cond);
	pthread_mutex_unlock(&gate.lock);
	cuda_fake_set_hook(NULL, NULL);
}

/* One call on a thread of its own: the context is the one of the test. */
struct held {
	pthread_t thread;
	CUcontext ctx;
	int what;
	CUdeviceptr dptr;
	void *host;
	atomic_int done;
	atomic_int tid;		/* the kernel thread id, once the thread runs */
	CUresult result;
};


static void *
held_run(void *arg)
{
	struct held *h = arg;
	char buf[64] = { 0 };

	if (h->what != HELD_RELEASE && h->what != HELD_RETAIN)
		(void)cuCtxSetCurrent(h->ctx);
	switch (h->what) {
	case HELD_DTOH:
		h->result = cuMemcpyDtoH(buf, h->dptr, sizeof(buf));
		break;
	case HELD_HTOD:
		h->result = cuMemcpyHtoD(h->dptr, h->host, sizeof(buf));
		break;
	case HELD_FREE:
		h->result = cuMemFree(h->dptr);
		break;
	case HELD_FREEHOST:
		h->result = cuMemFreeHost(h->host);
		break;
	case HELD_RETAIN:
		/* the cancellation may land at any point once it is enabled */
		(void)pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, NULL);
		atomic_store(&h->tid, (int)pthread_getthreadid_np());
		h->result = cuDevicePrimaryCtxRetain(&h->ctx, 0);
		break;
	case HELD_RELEASE:
		h->result = cuDevicePrimaryCtxRelease(0);
		break;
	}
	atomic_store(&h->done, 1);
	return (NULL);
}

static void
held_start(struct held *h, CUcontext ctx, int what, CUdeviceptr dptr,
    void *host)
{
	memset(h, 0, sizeof(*h));
	h->ctx = ctx;
	h->what = what;
	h->dptr = dptr;
	h->host = host;
	CHECK_EQ(pthread_create(&h->thread, NULL, held_run, h), 0);
}

/* Not done within the time a free needs when nothing holds it back (it takes
 * microseconds: a call that waits for nobody is done long before this). */
static void
held_still_waiting(struct held *h)
{
	usleep(150 * 1000);
	CHECK_EQ(atomic_load(&h->done), 0);
}

/* The thread of a held call is asleep in the kernel on a user mutex or
 * condition: it is inside the call and blocked, not on its way to it.  The
 * kernel says so (the state and the wait message of the thread), so there is
 * no window in which a cancel can land before the call.  Bounded: a thread
 * that never blocks fails the check. */
static void
held_wait_blocked(struct held *h)
{
	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID | KERN_PROC_INC_THREAD,
	    getpid() };
	int blocked = 0, i;

	for (i = 0; i < 10000 && !blocked; i++) {
		size_t len = 0, n, k;
		struct kinfo_proc *kp;
		int tid = atomic_load(&h->tid);

		if (tid != 0 && sysctl(mib, 4, NULL, &len, NULL, 0) == 0 &&
		    (kp = malloc(len * 2)) != NULL) {
			len *= 2;
			if (sysctl(mib, 4, kp, &len, NULL, 0) == 0) {
				n = len / sizeof(*kp);
				for (k = 0; k < n; k++)
					if (kp[k].ki_tid == tid &&
					    kp[k].ki_stat == SSLEEP &&
					    (strncmp(kp[k].ki_wmesg, "umtx", 4) == 0 ||
					    strncmp(kp[k].ki_wmesg, "uwait", 5) == 0))
						blocked = 1;
			}
			free(kp);
		}
		if (!blocked)
			usleep(1000);
	}
	CHECK(blocked);
	CHECK_EQ(atomic_load(&h->done), 0);
}

/* A copy in flight keeps the memory it uses alive: the free of that memory
 * waits for the copy.  The copy is held in the fake memory (a read, or a
 * write), and the free is of the device memory or of the host buffer. */
void
fake_free_waits(int op, int copy_what, int free_what)
{
	CUcontext ctx = make_context();
	CUdeviceptr p = 0;
	void *h = NULL;
	struct held copy, fr;

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	gate_arm(op);
	held_start(&copy, ctx, copy_what, p, h);
	gate_wait_entered();
	held_start(&fr, ctx, free_what, p, h);
	held_still_waiting(&fr);
	gate_open();
	CHECK_EQ(pthread_join(copy.thread, NULL), 0);
	CHECK_EQ(pthread_join(fr.thread, NULL), 0);
	CHECK_EQ(copy.result, CUDA_SUCCESS);
	CHECK_EQ(fr.result, CUDA_SUCCESS);
	/* what the free left is the other allocation; a copy that starts
	 * after the free of the device memory is refused */
	if (free_what == HELD_FREE) {
		CHECK_EQ(cuMemcpyDtoH(h, p, 1), CUDA_ERROR_INVALID_VALUE);
		CHECK_EQ(cuMemFreeHost(h), CUDA_SUCCESS);
	} else {
		CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	}
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* A free that is out of the registry and not done holds the teardown of the
 * context back: the provider's context is not destroyed under it. */
void
fake_teardown_waits_for_free(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0;
	struct held fr, rel;

	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_FREE);
	held_start(&fr, ctx, HELD_FREE, p, NULL);
	gate_wait_entered();
	held_start(&rel, ctx, HELD_RELEASE, 0, NULL);
	held_still_waiting(&rel);
	gate_open();
	CHECK_EQ(pthread_join(fr.thread, NULL), 0);
	CHECK_EQ(pthread_join(rel.thread, NULL), 0);
	CHECK_EQ(fr.result, CUDA_SUCCESS);
	CHECK_EQ(rel.result, CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
}

/* A thread cancelled while its free waits does not leave the registry
 * locked: the next call works. */
void
fake_cancel_while_waiting(void)
{
	CUcontext ctx = make_context();
	CUdeviceptr p = 0, q = 0;
	struct held copy, fr;

	alarm(60);	/* a registry left locked is a hang: fail, do not wait */
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_READ);
	held_start(&copy, ctx, HELD_DTOH, p, NULL);
	gate_wait_entered();
	held_start(&fr, ctx, HELD_FREE, p, NULL);
	held_still_waiting(&fr);
	CHECK_EQ(pthread_cancel(fr.thread), 0);
	gate_open();
	CHECK_EQ(pthread_join(copy.thread, NULL), 0);
	CHECK_EQ(pthread_join(fr.thread, NULL), 0);
	CHECK_EQ(cuMemAlloc(&q, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(q), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	alarm(0);
}

/* A thread cancelled inside a call that holds a reference, or has taken an
 * allocation out of the registry, is cancelled when the call is done: the
 * reference is released, the allocation freed, and the teardown goes on. */
void
fake_cancel_inside_call(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0, q = 0;
	struct held copy, fr, rel;

	alarm(60);
	/* a copy cancelled while it holds its reference */
	ctx = make_context();
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_READ);
	held_start(&copy, ctx, HELD_DTOH, p, NULL);
	gate_wait_entered();
	CHECK_EQ(pthread_cancel(copy.thread), 0);
	gate_open();
	CHECK_EQ(pthread_join(copy.thread, NULL), 0);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);	/* no busy count is left */
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	/* a free cancelled after it took the allocation out, and the release
	 * of the last primary reference cancelled in its teardown */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&q, 4096), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_FREE);
	held_start(&fr, ctx, HELD_FREE, p, NULL);
	gate_wait_entered();
	CHECK_EQ(pthread_cancel(fr.thread), 0);
	held_start(&rel, ctx, HELD_RELEASE, 0, NULL);
	CHECK_EQ(pthread_cancel(rel.thread), 0);
	gate_open();
	CHECK_EQ(pthread_join(fr.thread, NULL), 0);
	CHECK_EQ(pthread_join(rel.thread, NULL), 0);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	/* the device is not left closing: a retain goes through */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	alarm(0);
}

/* A retain cancelled while it waits for the teardown of the last release
 * leaves the registry lock free: the next retain and release go through.
 * The cancel is acted on when the call is done (the gate is opened after it).
 * The retain thread is known to be in the call before it is cancelled (the
 * kernel shows it asleep on a user lock, held_wait_blocked), so the guard defers
 * the cancel to the end of the call: the retain took its reference and the
 * thread dies with it.  Exactly two references are left, that one and the
 * one of the retain below, and the balance drains exactly two. */
void
fake_cancel_retain_waiting(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0;
	struct held rel, ret;
	unsigned drained;

	/* the name is printed first: an alarm ends the run without a report */
	fprintf(stderr, "robust_test: fake_cancel_retain_waiting\n");
	alarm(60);	/* a lock left held is a hang: fail, do not wait */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_FREE);
	held_start(&rel, ctx, HELD_RELEASE, 0, NULL);
	gate_wait_entered();		/* the teardown is open: closing */
	held_start(&ret, ctx, HELD_RETAIN, 0, NULL);
	held_wait_blocked(&ret);	/* inside the retain, in its wait */
	CHECK_EQ(pthread_cancel(ret.thread), 0);
	gate_open();
	CHECK_EQ(pthread_join(rel.thread, NULL), 0);
	CHECK_EQ(pthread_join(ret.thread, NULL), 0);
	CHECK_EQ(rel.result, CUDA_SUCCESS);
	/* the lock is free and the device is not closing */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	for (drained = 0; drained < 4 &&
	    cuDevicePrimaryCtxRelease(0) == CUDA_SUCCESS; drained++)
		;
	CHECK_EQ(drained, 2);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_ERROR_INVALID_CONTEXT);
	alarm(0);
}

