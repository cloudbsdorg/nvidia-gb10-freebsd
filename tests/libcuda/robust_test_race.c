/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_race.c - the races of the review findings: frees, copies and
 * the primary context released against a retain.
 */
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"

#include "t_shared.h"
#include "robust_test_internal.h"

#define RACE_THREADS	4

struct race {
	pthread_barrier_t start, end;
	CUcontext ctx;
	CUdeviceptr ptr;
	unsigned rounds;
	unsigned ok[RACE_THREADS];	/* answers: success */
	unsigned invalid[RACE_THREADS];	/* answers: INVALID_VALUE */
	unsigned other[RACE_THREADS];	/* any other answer */
};

struct race_arg {
	struct race *r;
	unsigned id;
};

static void
race_count(struct race *r, unsigned id, CUresult res)
{
	ROBUST_TEST_T_DONE_IS_USED();
	if (res == CUDA_SUCCESS)
		r->ok[id]++;
	else if (res == CUDA_ERROR_INVALID_VALUE)
		r->invalid[id]++;
	else
		r->other[id]++;
}

/* Every thread frees the one pointer at the same moment: one of them
 * frees it and the others are refused cleanly. */
static void *
race_free_worker(void *arg)
{
	struct race_arg *a = arg;
	struct race *r = a->r;
	unsigned i;

	if (cuCtxSetCurrent(r->ctx) != CUDA_SUCCESS)
		r->other[a->id]++;
	for (i = 0; i < r->rounds; i++) {
		pthread_barrier_wait(&r->start);
		race_count(r, a->id, cuMemFree(r->ptr));
		pthread_barrier_wait(&r->end);
	}
	return (NULL);
}

/* One thread frees a pointer while the others copy to and from it: a copy
 * in flight keeps the allocation alive, a copy after the free is refused,
 * and the free itself succeeds. */
static void *
race_copy_worker(void *arg)
{
	struct race_arg *a = arg;
	struct race *r = a->r;
	char buf[64];
	unsigned i, tries;
	CUresult res;

	memset(buf, a->id, sizeof(buf));
	if (cuCtxSetCurrent(r->ctx) != CUDA_SUCCESS)
		r->other[a->id]++;
	for (i = 0; i < r->rounds; i++) {
		pthread_barrier_wait(&r->start);
		if (a->id == 0) {
			sched_yield();
			race_count(r, 0, cuMemFree(r->ptr));
		} else {
			for (tries = 0; tries < 100000; tries++) {
				/* reads only: two writers of one memory are
				 * a race of the caller, not of the library */
				res = cuMemcpyDtoH(buf, r->ptr, sizeof(buf));
				if (res != CUDA_SUCCESS) {
					race_count(r, a->id, res);
					break;
				}
			}
			if (tries == 100000)
				r->other[a->id]++;	/* never refused */
		}
		pthread_barrier_wait(&r->end);
	}
	return (NULL);
}

/* Run the workers over `rounds` fresh pointers; the totals are returned. */
static void
fake_race_run(void *(*worker)(void *), unsigned rounds, unsigned *ok,
    unsigned *invalid, unsigned *other, unsigned *first_ok)
{
	struct race r;
	struct race_arg a[RACE_THREADS];
	pthread_t t[RACE_THREADS];
	unsigned i, round;

	memset(&r, 0, sizeof(r));
	r.rounds = rounds;
	r.ctx = make_context();
	CHECK_EQ(pthread_barrier_init(&r.start, NULL, RACE_THREADS + 1), 0);
	CHECK_EQ(pthread_barrier_init(&r.end, NULL, RACE_THREADS + 1), 0);
	for (i = 0; i < RACE_THREADS; i++) {
		a[i].r = &r;
		a[i].id = i;
		CHECK_EQ(pthread_create(&t[i], NULL, worker, &a[i]), 0);
	}
	for (round = 0; round < rounds; round++) {
		char fill[64] = { 1 };

		CHECK_EQ(cuMemAlloc(&r.ptr, 4096), CUDA_SUCCESS);
		CHECK_EQ(cuMemcpyHtoD(r.ptr, fill, sizeof(fill)), CUDA_SUCCESS);
		pthread_barrier_wait(&r.start);
		pthread_barrier_wait(&r.end);
	}
	*ok = *invalid = *other = 0;
	for (i = 0; i < RACE_THREADS; i++) {
		CHECK_EQ(pthread_join(t[i], NULL), 0);
		*ok += r.ok[i];
		*invalid += r.invalid[i];
		*other += r.other[i];
	}
	*first_ok = r.ok[0];
	pthread_barrier_destroy(&r.start);
	pthread_barrier_destroy(&r.end);
	CHECK_EQ(cuCtxDestroy(r.ctx), CUDA_SUCCESS);
}

void
fake_free_race(unsigned rounds)
{
	unsigned ok, invalid, other, first;

	fake_race_run(race_free_worker, rounds, &ok, &invalid, &other, &first);
	/* one free per pointer, every other free refused: no other answer */
	CHECK_EQ(ok, rounds);
	CHECK_EQ(invalid, rounds * (RACE_THREADS - 1));
	CHECK_EQ(other, 0);
}

void
fake_copy_free_race(unsigned rounds)
{
	unsigned ok, invalid, other, first;

	fake_race_run(race_copy_worker, rounds, &ok, &invalid, &other, &first);
	CHECK_EQ(first, rounds);	/* every free succeeded */
	CHECK_EQ(ok, rounds);		/* no copy answered success last */
	CHECK_EQ(invalid, rounds * (RACE_THREADS - 1));
	CHECK_EQ(other, 0);
}

/* The last release of the primary context against a retain: the memory the
 * new retain allocates is its own, and the old teardown does not free it. */
struct primary_race {
	pthread_barrier_t a, b, c;
	unsigned rounds;
	unsigned bad_release, bad_release2, bad_retain, lost, bad_free;
};

static void *
primary_releaser(void *arg)
{
	struct primary_race *p = arg;
	unsigned i;

	for (i = 0; i < p->rounds; i++) {
		pthread_barrier_wait(&p->a);
		if (cuDevicePrimaryCtxRelease(0) != CUDA_SUCCESS)
			p->bad_release++;
		pthread_barrier_wait(&p->b);
		pthread_barrier_wait(&p->c);
	}
	return (NULL);
}

static void *
primary_retainer(void *arg)
{
	struct primary_race *p = arg;
	CUcontext ctx;
	CUdeviceptr q;
	char in[32], out[32];
	unsigned i;

	memset(in, 0x5a, sizeof(in));
	for (i = 0; i < p->rounds; i++) {
		ctx = NULL;
		q = 0;
		pthread_barrier_wait(&p->a);
		if (cuDevicePrimaryCtxRetain(&ctx, 0) != CUDA_SUCCESS ||
		    cuCtxSetCurrent(ctx) != CUDA_SUCCESS ||
		    cuMemAlloc(&q, 4096) != CUDA_SUCCESS ||
		    cuMemcpyHtoD(q, in, sizeof(in)) != CUDA_SUCCESS)
			p->bad_retain++;
		pthread_barrier_wait(&p->b);
		/* the release of the other thread is done: what this thread
		 * allocated is still its own */
		memset(out, 0, sizeof(out));
		if (q == 0 || cuMemcpyDtoH(out, q, sizeof(out)) != CUDA_SUCCESS ||
		    memcmp(in, out, sizeof(in)) != 0)
			p->lost++;
		if (q == 0 || cuMemFree(q) != CUDA_SUCCESS)
			p->bad_free++;
		if (cuDevicePrimaryCtxRelease(0) != CUDA_SUCCESS)
			p->bad_release2++;
		cuCtxSetCurrent(NULL);
		pthread_barrier_wait(&p->c);
	}
	return (NULL);
}

void
fake_primary_race(unsigned rounds)
{
	struct primary_race p;
	pthread_t rel, ret;
	CUcontext ctx;
	CUdeviceptr q;
	unsigned round, k;

	memset(&p, 0, sizeof(p));
	p.rounds = rounds;
	CHECK_EQ(pthread_barrier_init(&p.a, NULL, 3), 0);
	CHECK_EQ(pthread_barrier_init(&p.b, NULL, 3), 0);
	CHECK_EQ(pthread_barrier_init(&p.c, NULL, 3), 0);
	CHECK_EQ(pthread_create(&rel, NULL, primary_releaser, &p), 0);
	CHECK_EQ(pthread_create(&ret, NULL, primary_retainer, &p), 0);
	for (round = 0; round < rounds; round++) {
		/* the reference of this thread goes to the releaser, and
		 * the context holds memory for the teardown to free */
		CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
		CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
		for (k = 0; k < 32; k++)
			CHECK_EQ(cuMemAlloc(&q, 4096), CUDA_SUCCESS);
		cuCtxSetCurrent(NULL);
		pthread_barrier_wait(&p.a);
		pthread_barrier_wait(&p.b);
		pthread_barrier_wait(&p.c);
	}
	CHECK_EQ(pthread_join(rel, NULL), 0);
	CHECK_EQ(pthread_join(ret, NULL), 0);
	CHECK_EQ(p.bad_release, 0);
	CHECK_EQ(p.bad_release2, 0);
	CHECK_EQ(p.bad_retain, 0);
	CHECK_EQ(p.lost, 0);
	CHECK_EQ(p.bad_free, 0);
	pthread_barrier_destroy(&p.a);
	pthread_barrier_destroy(&p.b);
	pthread_barrier_destroy(&p.c);
	/* nothing is held: the next release is refused */
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_ERROR_INVALID_CONTEXT);
}

/* A primary context nobody holds is not a context: its device and provider
 * are not given out, and the reason says so. */
void
fake_primary_zero_references(void)
{
	CUcontext ctx = NULL;

	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK(cuda_registry_context_device(ctx) != NULL);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	cuda_reason_clear();
	CHECK(cuda_registry_context_device(ctx) == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "cuDevicePrimaryCtxRetain") != NULL);
	cuda_reason_clear();
	CHECK(cuda_registry_context_provider(ctx) == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "cuDevicePrimaryCtxRetain") != NULL);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_ERROR_INVALID_CONTEXT);
	/* the next retain gives it life again */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK(cuda_registry_context_device(ctx) != NULL);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
}

void
fake_free_race_cycle(void)
{
	fake_free_race(8);
}

void
fake_copy_free_race_cycle(void)
{
	fake_copy_free_race(8);
}

void
fake_primary_race_cycle(void)
{
	fake_primary_race(8);
}


