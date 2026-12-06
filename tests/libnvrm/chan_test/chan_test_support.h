/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_support.h - the helpers and the main function of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

#define KIB	1024ULL

#define LAUNCH_PITCH	(NVRM_FAKE_COPY_LAUNCH_SRC_PITCH | \
	NVRM_FAKE_COPY_LAUNCH_DST_PITCH)
#define LAUNCH_PIPELINED_PITCH	(NVRM_FAKE_COPY_TYPE_PIPELINED | LAUNCH_PITCH)

static nvrm_ctx *ctx;

typedef struct test_buf {
	nvrm_mem	*mem;
	uint64_t	va;
	void		*cpu;
	size_t		bytes;
} test_buf;

typedef struct submit_arg {
	nvrm_chan	*ch;
	const nvrm_gp_entry *e;
	unsigned	n;
	const nvrm_submit_opts *o;
	nvrm_submit_result r;
	volatile unsigned phase;
	int		rc;
} submit_arg;

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

static pid_t
other_pid(void)
{
	return (getpid() + 1);
}

static unsigned destroy_calls, backend_calls, forget_calls, quiesce_calls;
static int destroy_fails;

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

/*
 * The memory calls of one memory object: the test watches the object of a
 * channel whose release was deferred.  No release of it may happen before
 * the backend client closes; the two local operations (the forgets) may
 * only happen after it closed.
 */
static nvrm_client_stats client_stats(nvrm_client *cl);

static nvrm_bmem *watch_bmem;
static nvrm_bres *watch_bres;
static nvrm_client *watch_client;
static nvrm_client_stats watch_stats;
static unsigned count_mem_free, count_unmap_gpu, count_unmap_cpu;
static unsigned count_va_release, count_mem_forget, count_res_forget;
static unsigned close_mem_free, close_unmap_gpu, close_unmap_cpu;
static unsigned close_va_release;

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

static void
setup(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	char err[200];

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	nvrm_fake_chan_ops.copy_on_graphics = 1;
	nvrm_fake_chan_manual(0);
	nvrm_fake_chan_lag(0);
	nvrm_fake_chan_event_hook = NULL;
	nvrm_barrier_hook = NULL;
	nvrm_chan_slice_ns = NVRM_CHAN_SLICE_DEFAULT_NS;
	nvrm_chan_presleep_hook = NULL;
	nvrm_getpid_hook = NULL;
}

static nvrm_client *
open_client_flags(uint32_t flags)
{
	nvrm_open_opts o = { .flags = flags };
	nvrm_client *cl = NULL;
	char err[200];

	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err)), NVRM_OK);
	return (cl);
}

static nvrm_client *
open_client(void)
{
	return (open_client_flags(NVRM_OPEN_ALLOW_MAP));
}

static void
teardown(nvrm_client *cl)
{
	if (cl != NULL)
		nvrm_client_close(cl);
	if (ctx != NULL)
		nvrm_close(ctx);
	ctx = NULL;
	nvrm_fake_mem_fail_clear();
	nvrm_fake_chan_manual(0);
	nvrm_fake_chan_lag(0);
	nvrm_fake_chan_read_fail(0);
	nvrm_fake_chan_quiesce_fail(0);
	nvrm_fake_chan_event_hook = NULL;
	nvrm_barrier_hook = NULL;
	nvrm_chan_slice_ns = NVRM_CHAN_SLICE_DEFAULT_NS;
	nvrm_chan_presleep_hook = NULL;
	nvrm_getpid_hook = NULL;
	fail_calloc_at(0);
}

static nvrm_chan *
make_chan(nvrm_client *cl, uint32_t engines, uint32_t entries)
{
	nvrm_chan_params p = { .engines = engines, .entries = entries };
	nvrm_chan *ch = NULL;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	CHECK(ch != NULL);
	return (ch);
}

static int
buf_init_flags(nvrm_client *cl, test_buf *b, size_t bytes, uint32_t map_flags)
{
	nvrm_va_params vp = { .bytes = bytes };
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = bytes };
	nvrm_gpu_map_params gp = { .flags = map_flags };
	int rc;

	memset(b, 0, sizeof(*b));
	rc = nvrm_va_reserve(cl, &vp, &b->va);
	if (rc != NVRM_OK)
		return (rc);
	rc = nvrm_mem_alloc(cl, &mp, &b->mem);
	if (rc != NVRM_OK)
		goto bad;
	gp.va = b->va;
	rc = nvrm_mem_map_gpu(b->mem, &gp);
	if (rc != NVRM_OK)
		goto bad;
	rc = nvrm_mem_map_cpu(b->mem, NVRM_CPU_READ | NVRM_CPU_WRITE, &b->cpu);
	if (rc != NVRM_OK)
		goto bad;
	memset(b->cpu, 0, bytes);
	b->bytes = bytes;
	return (NVRM_OK);
bad:
	if (b->mem != NULL)
		nvrm_mem_free(b->mem);
	(void)nvrm_va_release(cl, b->va);
	return (rc);
}

static int
buf_init(nvrm_client *cl, test_buf *b, size_t bytes)
{
	return (buf_init_flags(cl, b, bytes, 0));
}

static void
buf_release(nvrm_client *cl, test_buf *b)
{
	if (b->cpu != NULL)
		(void)nvrm_mem_unmap_cpu(b->mem);
	if (b->mem != NULL)
		nvrm_mem_free(b->mem);
	if (b->va != 0)
		(void)nvrm_va_release(cl, b->va);
	memset(b, 0, sizeof(*b));
}

static void
put_word(test_buf *b, unsigned pos, uint32_t word)
{
	((uint32_t *)b->cpu)[pos] = word;
}

static void
put_inc(test_buf *b, unsigned pos, unsigned subch, unsigned off,
    unsigned count)
{
	put_word(b, pos, nvrm_method_header(subch, off, count, NVRM_MTHD_OP_INC));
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
