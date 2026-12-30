/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_support_counting.h - counting backends, stats checks and semaphore frames of chan_test only
 */

static unsigned destroy_calls, backend_calls, forget_calls, quiesce_calls;

static nvrm_bmem *watch_bmem;

static nvrm_bres *watch_bres;

static int destroy_fails;

/*
 * The memory calls of one memory object: the test watches the object of a
 * channel whose release was deferred.  No release of it may happen before
 * the backend client closes; the two local operations (the forgets) may
 * only happen after it closed.
 */
static nvrm_client_stats client_stats(nvrm_client *cl);

static nvrm_client *watch_client;

static nvrm_client_stats watch_stats;

static unsigned count_mem_free, count_unmap_gpu, count_unmap_cpu;

static unsigned count_va_release, count_mem_forget, count_res_forget;

static unsigned close_mem_free, close_unmap_gpu, close_unmap_cpu;

static unsigned close_va_release;

static pid_t
other_pid(void)
{
	return (getpid() + 1);
}

static int
counting_destroy(nvrm_bchan *b, char *err, size_t errlen)
{
	destroy_calls++;
	if (destroy_fails) {
		snprintf(err, errlen, "injected destroy failure");
		return (NVRM_E_RM);
	}
	return (nvrm_fake_chan_ops.destroy(b, err, errlen));
}

/* The device side of a refused destroy: it is a backend call. */
static int
counting_quiesce(nvrm_bchan *b, char *err, size_t errlen)
{
	quiesce_calls++;
	backend_calls++;
	return (nvrm_fake_chan_ops.quiesce(b, err, errlen));
}

/* Forget is local: it touches no device state, so it is no backend call. */
static void
counting_forget(nvrm_bchan *b)
{
	forget_calls++;
	nvrm_fake_chan_ops.forget(b);
}

/* Every other backend call is counted: a fork child must make none. */
static uint32_t
counting_gp_get(nvrm_bchan *b)
{
	backend_calls++;
	return (nvrm_fake_chan_ops.gp_get(b));
}

static uint32_t
counting_error(nvrm_bchan *b)
{
	backend_calls++;
	return (nvrm_fake_chan_ops.error(b));
}

static uint64_t
counting_gen(nvrm_bclient *bc)
{
	backend_calls++;
	return (nvrm_fake_chan_ops.progress_gen(bc));
}

static int
counting_wait(nvrm_bclient *bc, uint64_t slice_ns, uint64_t gen)
{
	backend_calls++;
	return (nvrm_fake_chan_ops.wait(bc, slice_ns, gen));
}

static int
counting_mem_free(nvrm_bmem *m, int owner, char *err, size_t errlen)
{
	if (m == watch_bmem)
		count_mem_free++;
	return (nvrm_fake_mem_ops.mem_free(m, owner, err, errlen));
}

static void
counting_mem_forget(nvrm_bmem *m)
{
	if (m == watch_bmem) {
		count_mem_forget++;
		/* The core records are gone by now: the counters of the
		 * client end where they must. */
		watch_stats = client_stats(watch_client);
	}
	nvrm_fake_mem_ops.mem_forget(m);
}

static void
counting_res_forget(nvrm_bres *r)
{
	if (r == watch_bres)
		count_res_forget++;
	nvrm_fake_mem_ops.res_forget(r);
}

static int
counting_va_release(nvrm_bres *r, int owner, char *err, size_t errlen)
{
	if (r == watch_bres)
		count_va_release++;
	return (nvrm_fake_mem_ops.va_release(r, owner, err, errlen));
}

static int
counting_unmap_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t length,
    int owner, char *err, size_t errlen)
{
	if (m == watch_bmem)
		count_unmap_gpu++;
	return (nvrm_fake_mem_ops.unmap_gpu(m, r, va, length, owner, err,
	    errlen));
}

static int
counting_unmap_cpu(nvrm_bmem *m, void *addr, uint64_t cookie, int owner,
    char *err, size_t errlen)
{
	if (m == watch_bmem)
		count_unmap_cpu++;
	return (nvrm_fake_mem_ops.unmap_cpu(m, addr, cookie, owner, err, errlen));
}

/* The memory ops of a test that watches one memory object. */
static nvrm_mem_ops
counting_mem_ops(void)
{
	nvrm_mem_ops mo = nvrm_fake_mem_ops;

	watch_bmem = NULL;
	watch_bres = NULL;
	watch_client = NULL;
	count_mem_free = 0;
	count_unmap_gpu = 0;
	count_unmap_cpu = 0;
	count_va_release = 0;
	count_mem_forget = 0;
	count_res_forget = 0;
	mo.mem_free = counting_mem_free;
	mo.mem_forget = counting_mem_forget;
	mo.res_forget = counting_res_forget;
	mo.va_release = counting_va_release;
	mo.unmap_gpu = counting_unmap_gpu;
	mo.unmap_cpu = counting_unmap_cpu;
	return (mo);
}

static int
reject_create(nvrm_bclient *bc, const nvrm_bchan_cfg *cfg, nvrm_bchan **bp,
    nvrm_bchan_info *out, char *err, size_t errlen)
{
	*bp = NULL;
	snprintf(err, errlen, "injected channel create failure");
	return (NVRM_E_RM);
}

static int
miswired_create(nvrm_bclient *bc, const nvrm_bchan_cfg *cfg, nvrm_bchan **bp,
    nvrm_bchan_info *out, char *err, size_t errlen)
{
	nvrm_bchan_cfg copy = *cfg;

	copy.ring_va = 0x1000;
	return (nvrm_fake_chan_ops.create(bc, &copy, bp, out, err, errlen));
}

static nvrm_client_stats
client_stats(nvrm_client *cl)
{
	nvrm_client_stats st = { .size = sizeof(st) };

	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	return (st);
}

static void
check_live_stats(nvrm_client *cl, const nvrm_client_stats *want)
{
	nvrm_client_stats st = client_stats(cl);

	CHECK_EQ(st.live_mem, want->live_mem);
	CHECK_EQ(st.live_reservations, want->live_reservations);
	CHECK_EQ(st.live_gpu_maps, want->live_gpu_maps);
	CHECK_EQ(st.live_cpu_maps, want->live_cpu_maps);
	CHECK_EQ(st.live_channels, want->live_channels);
}

static uint64_t
monotime(void)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec);
}

static unsigned
put_sem_frame(test_buf *b, unsigned pos, uint64_t sem_va, uint64_t payload,
    uint32_t execute)
{
	put_inc(b, pos, 0, NVRM_MTHD_SEM_ADDR_LO, 5);
	put_word(b, pos + 1, (uint32_t)sem_va & 0xfffffffcU);
	put_word(b, pos + 2, (uint32_t)(sem_va >> 32));
	put_word(b, pos + 3, (uint32_t)payload);
	put_word(b, pos + 4, (uint32_t)(payload >> 32));
	put_word(b, pos + 5, execute);
	return (pos + 6);
}
