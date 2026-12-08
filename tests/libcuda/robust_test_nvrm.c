/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_nvrm.c - the nvrm launch ops against a scripted compute
 * interface of libnvrm that is safe to call from several threads.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_nvrm_compute.h"

#include "t_shared.h"
#include "robust_test_internal.h"
#include "nv_image.h"

/* ---- the nvrm launch ops against a scripted compute interface ---------- */

/* The scripted interface of libnvrm, made safe for threads: the counters
 * and the "memory" of the queues and kernels are under one mutex. */
static pthread_mutex_t sc_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
	unsigned opens, closes, kernels, destroyed, launches, waits;
	unsigned live_queues, live_kernels, bad;
	unsigned launched_by_queue[64];
	int fail_launch;
	int slow;
} sc;

struct sc_queue {
	unsigned id;
	unsigned in_use;	/* threads inside a call of the queue */
	int closed;
};
struct sc_kernel {
	struct sc_queue *q;
	int destroyed;
};

static int
sc_open(nvrm_client *cl, const nvrm_device *dev, nvrm_compute **cp)
{
	struct sc_queue *q = calloc(1, sizeof(*q));

	(void)cl;
	(void)dev;
	if (q == NULL)
		return (NVRM_E_NOMEM);
	pthread_mutex_lock(&sc_lock);
	q->id = sc.opens++;
	sc.live_queues++;
	pthread_mutex_unlock(&sc_lock);
	*cp = (nvrm_compute *)q;
	return (NVRM_OK);
}

static int
sc_close(nvrm_compute *c)
{
	struct sc_queue *q = (struct sc_queue *)c;

	pthread_mutex_lock(&sc_lock);
	sc.closes++;
	sc.live_queues--;
	if (q->in_use != 0 || q->closed)
		sc.bad++;
	q->closed = 1;
	pthread_mutex_unlock(&sc_lock);
	free(q);
	return (NVRM_OK);
}

static int
sc_kernel_create(nvrm_compute *c, const nvrm_compute_kernel_params *p,
    nvrm_compute_kernel **kp)
{
	struct sc_kernel *k;

	if (p->size != sizeof(*p))
		sc.bad++;
	k = calloc(1, sizeof(*k));
	if (k == NULL)
		return (NVRM_E_NOMEM);
	k->q = (struct sc_queue *)c;
	pthread_mutex_lock(&sc_lock);
	sc.kernels++;
	sc.live_kernels++;
	pthread_mutex_unlock(&sc_lock);
	*kp = (nvrm_compute_kernel *)k;
	return (NVRM_OK);
}

static int
sc_kernel_destroy(nvrm_compute_kernel *kk)
{
	struct sc_kernel *k = (struct sc_kernel *)kk;

	pthread_mutex_lock(&sc_lock);
	sc.destroyed++;
	sc.live_kernels--;
	if (k->destroyed || k->q->closed)
		sc.bad++;
	k->destroyed = 1;
	pthread_mutex_unlock(&sc_lock);
	free(k);
	return (NVRM_OK);
}

static int
sc_launch(nvrm_compute *c, nvrm_compute_kernel *kk,
    const nvrm_compute_launch_params *p)
{
	struct sc_queue *q = (struct sc_queue *)c;
	struct sc_kernel *k = (struct sc_kernel *)kk;
	int rc;

	pthread_mutex_lock(&sc_lock);
	if (q->closed || k->q != q || p->size != sizeof(*p))
		sc.bad++;
	q->in_use++;
	sc.launches++;
	if (q->id < 64)
		sc.launched_by_queue[q->id]++;
	rc = sc.fail_launch;
	pthread_mutex_unlock(&sc_lock);
	if (sc.slow)
		usleep(100);
	pthread_mutex_lock(&sc_lock);
	q->in_use--;
	pthread_mutex_unlock(&sc_lock);
	return (rc);
}

static int
sc_wait(nvrm_compute *c, uint64_t timeout_ns)
{
	struct sc_queue *q = (struct sc_queue *)c;

	(void)timeout_ns;
	pthread_mutex_lock(&sc_lock);
	if (q->closed)
		sc.bad++;
	sc.waits++;
	pthread_mutex_unlock(&sc_lock);
	return (NVRM_OK);
}

static const char *
sc_errmsg(const nvrm_compute *c)
{
	(void)c;
	return ("");
}

static const cuda_nvrm_compute_api scripted = {
	.open = sc_open, .close = sc_close, .kernel_create = sc_kernel_create,
	.kernel_destroy = sc_kernel_destroy, .launch = sc_launch,
	.wait = sc_wait, .errmsg = sc_errmsg
};

static struct {
	const cuda_launch_ops *ops;
	cuda_ptx_info info;
	cuda_code code;
	cuda_module_image image;
} nv;

static void
nv_setup(void)
{
	ROBUST_TEST_T_DONE_IS_USED();
	nv.ops = cuda_nvrm_test_launch_ops();
	CHECK(nv.ops != NULL && nv.ops->needs_code == 1);
	nv_image_make(&nv.info, &nv.code, &nv.image, kernel_ptx, nv_answer);
	cudaNvrmBindComputeApi(&scripted);
}

/* The request of one launch of entry 0: one thread, params as given. */
static void
nv_request(cuda_launch_request *req, const void *params, size_t bytes)
{
	memset(req, 0, sizeof(*req));
	req->entry = &nv.info.entries[0];
	req->grid[0] = req->grid[1] = req->grid[2] = 1;
	req->block[0] = req->block[1] = req->block[2] = 1;
	req->params = params;
	req->param_bytes = bytes;
}

static void
nv_teardown(void)
{
	cuda_ptx_free(&nv.info);
	cuda_code_free(&nv.code);
}

static unsigned
sc_held(void)
{
	unsigned n;

	pthread_mutex_lock(&sc_lock);
	n = sc.live_queues + sc.live_kernels;
	pthread_mutex_unlock(&sc_lock);
	return (n);
}

struct nv_worker {
	void *ctx;
	pthread_t thread;
	unsigned ok, bad;
	unsigned launches;
	int load_only;
};

static void *
nv_launcher(void *arg)
{
	struct nv_worker *w = arg;
	cuda_launch_request req;
	unsigned char params[12];
	void *mod = NULL;
	unsigned i;

	memset(params, 0, sizeof(params));
	if (nv.ops->module_load(w->ctx, &nv.image, &mod) != CUDA_SUCCESS) {
		w->bad++;
		return (NULL);
	}
	nv_request(&req, params, sizeof(params));
	for (i = 0; i < w->launches; i++) {
		if (nv.ops->launch(w->ctx, mod, &req) == CUDA_SUCCESS)
			w->ok++;
		else
			w->bad++;
	}
	if (nv.ops->module_unload(mod) != CUDA_SUCCESS)
		w->bad++;
	return (NULL);
}

static void
sc_reset(void)
{
	pthread_mutex_lock(&sc_lock);
	memset(&sc, 0, sizeof(sc));
	pthread_mutex_unlock(&sc_lock);
}

/* NTHREADS threads load a module, launch and unload on ONE context: the
 * queue of the context is opened once, however the loads interleave. */
static void
nv_shared_context(void)
{
	struct nv_worker w[NTHREADS];
	void *ctx = NULL;
	unsigned i;

	sc_reset();
	sc.slow = 1;
	CHECK_EQ(cuda_nvrm_test_context(&ctx), CUDA_SUCCESS);
	memset(w, 0, sizeof(w));
	for (i = 0; i < NTHREADS; i++) {
		w[i].ctx = ctx;
		w[i].launches = LAUNCHES / 4;
		CHECK_EQ(pthread_create(&w[i].thread, NULL, nv_launcher,
		    &w[i]), 0);
	}
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(pthread_join(w[i].thread, NULL), 0);
		CHECK_EQ(w[i].ok, LAUNCHES / 4);
		CHECK_EQ(w[i].bad, 0);
	}
	CHECK_EQ(sc.launches, NTHREADS * (LAUNCHES / 4));
	CHECK_EQ(sc.waits, sc.launches);
	CHECK_EQ(sc.kernels, NTHREADS);
	CHECK_EQ(sc.destroyed, NTHREADS);
	/* one queue for the context, not one per racing load */
	CHECK_EQ(sc.opens, 1);
	CHECK_EQ(cuda_nvrm_test_destroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(sc.closes, sc.opens);
	CHECK_EQ(sc.live_queues, 0);
	CHECK_EQ(sc.live_kernels, 0);
	CHECK_EQ(sc.bad, 0);
}

/* One context per thread: each has its queue, no launch reaches another's. */
static void
nv_separate_contexts(void)
{
	struct nv_worker w[NTHREADS];
	unsigned i;

	sc_reset();
	memset(w, 0, sizeof(w));
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(cuda_nvrm_test_context(&w[i].ctx), CUDA_SUCCESS);
		w[i].launches = LAUNCHES;
		CHECK_EQ(pthread_create(&w[i].thread, NULL, nv_launcher,
		    &w[i]), 0);
	}
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(pthread_join(w[i].thread, NULL), 0);
		CHECK_EQ(w[i].ok, LAUNCHES);
		CHECK_EQ(w[i].bad, 0);
		CHECK_EQ(cuda_nvrm_test_destroy(w[i].ctx), CUDA_SUCCESS);
	}
	CHECK_EQ(sc.opens, NTHREADS);
	CHECK_EQ(sc.closes, NTHREADS);
	for (i = 0; i < NTHREADS; i++)
		CHECK_EQ(sc.launched_by_queue[i], LAUNCHES);
	CHECK_EQ(sc.live_queues + sc.live_kernels, 0);
	CHECK_EQ(sc.bad, 0);
}

/* A failing launch from several threads at once: every thread sees its own
 * error and the queue is still usable. */
static void
nv_errors_threads(void)
{
	struct nv_worker w[NTHREADS];
	void *ctx = NULL;
	unsigned i;

	sc_reset();
	sc.fail_launch = NVRM_E_LOST;
	CHECK_EQ(cuda_nvrm_test_context(&ctx), CUDA_SUCCESS);
	memset(w, 0, sizeof(w));
	for (i = 0; i < NTHREADS; i++) {
		w[i].ctx = ctx;
		w[i].launches = 50;
		CHECK_EQ(pthread_create(&w[i].thread, NULL, nv_launcher,
		    &w[i]), 0);
	}
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(pthread_join(w[i].thread, NULL), 0);
		CHECK_EQ(w[i].ok, 0);
		CHECK_EQ(w[i].bad, 50);
	}
	sc.fail_launch = 0;
	CHECK_EQ(cuda_nvrm_test_destroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(sc.live_queues + sc.live_kernels, 0);
	CHECK_EQ(sc.bad, 0);
}

/* Bad handles and a stale context on the launch ops. */
static void
nv_misuse(void)
{
	cuda_launch_request req;
	unsigned char params[12] = { 0 };
	void *ctx = NULL, *ctx2 = NULL, *mod = NULL;
	void *other_mod = NULL;

	sc_reset();
	CHECK_EQ(cuda_nvrm_test_context(&ctx), CUDA_SUCCESS);
	CHECK_EQ(cuda_nvrm_test_context(&ctx2), CUDA_SUCCESS);
	CHECK_EQ(nv.ops->module_load(ctx, &nv.image, &mod), CUDA_SUCCESS);
	nv_request(&req, params, sizeof(params));
	/* no module, no context, no request, an entry the module lacks */
	CHECK(nv.ops->launch(ctx, NULL, &req) != CUDA_SUCCESS);
	CHECK(nv.ops->launch(NULL, mod, &req) != CUDA_SUCCESS);
	CHECK(nv.ops->launch(ctx, mod, NULL) != CUDA_SUCCESS);
	CHECK(nv.ops->module_unload(NULL) != CUDA_SUCCESS);
	req.entry = &nv.info.entries[0] + 1;
	CHECK(nv.ops->launch(ctx, mod, &req) != CUDA_SUCCESS);
	req.entry = &nv.info.entries[0];
	CHECK_EQ(nv.ops->launch(ctx, mod, &req), CUDA_SUCCESS);
	CHECK_EQ(nv.ops->module_load(ctx2, &nv.image, &other_mod), CUDA_SUCCESS);
	CHECK_EQ(nv.ops->module_unload(other_mod), CUDA_SUCCESS);
	CHECK_EQ(nv.ops->module_unload(mod), CUDA_SUCCESS);
	CHECK_EQ(cuda_nvrm_test_destroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuda_nvrm_test_destroy(ctx2), CUDA_SUCCESS);
	CHECK_EQ(sc.live_queues + sc.live_kernels, 0);
}

static void
nv_cycle(void)
{
	void *ctx = NULL, *mod = NULL;
	cuda_launch_request req;
	unsigned char params[12] = { 0 };

	if (cuda_nvrm_test_context(&ctx) != CUDA_SUCCESS) {
		CHECK(0);
		return;
	}
	CHECK_EQ(nv.ops->module_load(ctx, &nv.image, &mod), CUDA_SUCCESS);
	nv_request(&req, params, sizeof(params));
	CHECK_EQ(nv.ops->launch(ctx, mod, &req), CUDA_SUCCESS);
	/* a launch that the queue refuses, and a module left loaded: the
	 * context takes the kernels with it */
	sc.fail_launch = NVRM_E_LOST;
	CHECK(nv.ops->launch(ctx, mod, &req) != CUDA_SUCCESS);
	sc.fail_launch = 0;
	CHECK_EQ(nv.ops->module_unload(mod), CUDA_SUCCESS);
#ifndef ROBUST_MUTANT_NOCLOSE	/* the mutant never closes the context */
	CHECK_EQ(cuda_nvrm_test_destroy(ctx), CUDA_SUCCESS);
#endif
}

int
test_nvrm(void)
{
	nv_setup();
	nv_shared_context();
	nv_separate_contexts();
	nv_errors_threads();
	nv_misuse();
	sc_reset();
	leak_check("nvrm cycle", nv_cycle, sc_held);
	CHECK_EQ(sc.bad, 0);
	CHECK_EQ(sc.opens, sc.closes);
	CHECK_EQ(sc.kernels, sc.destroyed);
	nv_teardown();
	return (0);
}
