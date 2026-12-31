/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test_launch_cases_2.h - 4 test cases: launch_desc, icache, close_inflight, ... of compute_test.  Included by compute_test.c, in order; not a file of its own.
 */

/* The low-level calls: a launch of a described kernel, the wait for its
 * point. */
static void
test_launch_desc(void)
{
	nvrm_compute_launch_result lr = { 0 };
	nvrm_submit_opts o = { 0 };
	nvrm_compute_desc d;
	rig r;
	unsigned i;

	setup();
	CHECK(rig_up(&r));
	d = good_desc(&r);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 0);
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 1);
	CHECK_EQ(lr.size, sizeof(lr));
	CHECK_EQ(lr.slot, 0);
	CHECK(lr.point != 0);
	CHECK(lr.qmd_va != 0 && (lr.qmd_va % NVRM_QMD_ALIGN) == 0);
	CHECK_EQ(nvrm_compute_wait_point(r.cx, lr.point, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	/* no result wanted */
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, NULL), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	/* the code of a description is the caller's: every launch drops the
	 * instruction cache (one more than after the first) */
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 2);
	/* limits named in the description win over the device's (48 warps):
	 * 4 warps of 2560 bytes on 64 warps are 16 blocks, the 64 KiB
	 * configuration (code 17); left 0 they are the device's, code 9 */
	{
		uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
		nvrm_compute_desc dl = good_desc(&r);

		dl.block[0] = 128;
		dl.smem_bytes = 2560;
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &dl, NULL, &lr), NVRM_OK);
		CHECK_EQ(nvrm_mem_read(r.cx->mem, lr.qmd_va - r.cx->va, qmd,
		    NVRM_QMD_BYTES), NVRM_OK);
		CHECK_EQ(qget(qmd, NVRM_QMD_F_TARGET_SM_CONFIG), 9);
		dl.max_warps_per_mp = 64;
		dl.max_blocks_per_mp = 32;
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &dl, NULL, &lr), NVRM_OK);
		CHECK_EQ(nvrm_mem_read(r.cx->mem, lr.qmd_va - r.cx->va, qmd,
		    NVRM_QMD_BYTES), NVRM_OK);
		CHECK_EQ(qget(qmd, NVRM_QMD_F_TARGET_SM_CONFIG), 17);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	}
	/* refusals: no queue, a result of a bad size, a bad description */
	CHECK_EQ(nvrm_compute_launch_desc(NULL, &d, NULL, &lr), NVRM_E_INVAL);
	lr.size = 9;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "launch_result.size") != NULL);
	lr.size = 0;
	d.num_gprs = 0;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "num_gprs") != NULL);
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, NULL, NULL, &lr), NVRM_E_INVAL);
	d = good_desc(&r);
	/* a queue has no kick: a launch that would not ring is refused */
	o.flags = NVRM_SUBMIT_NO_KICK;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, &lr), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "no kick") != NULL);
	o.flags = 0;
	/* the point waits */
	CHECK_EQ(nvrm_compute_wait_point(NULL, 1, WAIT_NS), NVRM_E_INVAL);
	CHECK_EQ(nvrm_compute_wait_point(r.cx, 1000000, SHORT_NS), NVRM_E_INVAL);
	CHECK(nvrm_compute_errmsg(r.cx)[0] != '\0');
	/* a slot wait with the caller's timeout: every slot in flight */
	nvrm_fake_chan_manual(1);
	o.timeout_ns = 1;
	for (i = 0; i < NVRM_COMPUTE_SLOTS; i++)
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, &lr), NVRM_OK);
	o.timeout_ns = SHORT_NS;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, &lr), NVRM_E_TIMEOUT);
	/* options without a timeout: the channel's default wait (two seconds) */
	o.timeout_ns = 0;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, &lr), NVRM_E_TIMEOUT);
	drain(&r);
	/* the QMD cannot be written (no parameters to write first) */
	{
		unsigned prot = r.cx->mem->cmaps->prot;
		uint64_t bytes = r.cx->mem->bytes;

		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		r.cx->mem->cmaps->prot = NVRM_CPU_READ;
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr),
		    NVRM_E_DENIED);
		r.cx->mem->cmaps->prot = prot;
		/* the pushbuffer cannot be written: the area ends after the QMD */
		r.cx->mem->bytes = 400;
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr),
		    NVRM_E_RANGE);
		r.cx->mem->bytes = bytes;
	}
	rig_down(&r);
	teardown();
}

/*
 * The GPU's instruction cache is keyed by address.  A kernel destroyed and
 * another made after it get the same code address (the allocator is first
 * fit), and a launch of the second runs the first one's code unless the
 * cache was dropped after the code was written.  The fake engine keeps a
 * cache as the hardware does: here the second kernel's code is not the
 * program the fake knows, so an engine that saw it faults the channel; one
 * that ran the stale code writes the constant and the launch looks fine
 * (the first native CUDA run: the second kernel of the process wrote
 * nothing).  A kernel's first launch drops the cache, its later launches
 * do not, and a launch by description (code the caller owns) always does.
 */
static void
test_icache(void)
{
	nvrm_compute_kernel_params p = kernel_params(), other = kernel_params();
	uint8_t zero[sizeof(nvrm_fake_store_const_code)] = { 0 };
	nvrm_compute_kernel *a = NULL, *b = NULL, *c = NULL;
	nvrm_compute_launch_params lp;
	uint64_t va;
	kparams kp;
	rig r;

	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &a), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, a, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 1);
	/* the same kernel again: its code did not change */
	CHECK_EQ(nvrm_compute_launch(r.cx, a, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 1);
	/* a second kernel alive beside it: its first launch drops the caches;
	 * the first kernel's next launch does not, and the engine fetches its
	 * code (another address) from the memory */
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &c), NVRM_OK);
	CHECK(nvrm_compute_kernel_code_va(c) != nvrm_compute_kernel_code_va(a));
	CHECK_EQ(nvrm_compute_launch(r.cx, c, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, a, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 2);
	nvrm_compute_kernel_destroy(c);
	va = nvrm_compute_kernel_code_va(a);
	nvrm_compute_kernel_destroy(a);
	/* another program at the same address */
	other.code = zero;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &other, &b), NVRM_OK);
	CHECK_EQ(nvrm_compute_kernel_code_va(b), va);
	CHECK_EQ(nvrm_compute_launch(r.cx, b, &lp), NVRM_E_LOST);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 3);
	nvrm_compute_kernel_destroy(b);
	rig_down(&r);
	teardown();
}

/* The option NVRM_FAKE_FOREIGN_KERNELS=count: a program that is not the
 * fake's own is, by default, a fault; with the option it is counted as
 * launched and nothing is computed (the data word stays as it was). */
static void
test_foreign_kernel_option(void)
{
	nvrm_compute_kernel_params other = kernel_params();
	uint8_t zero[sizeof(nvrm_fake_store_const_code)] = { 0 };
	nvrm_compute_kernel *b = NULL;
	nvrm_compute_launch_params lp;
	nvrm_fake_chan_counts_t counts;
	kparams kp;
	rig r;

	unsetenv("NVRM_FAKE_FOREIGN_KERNELS");
	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	other.code = zero;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &other, &b), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, b, &lp), NVRM_E_LOST);
	nvrm_compute_kernel_destroy(b);
	rig_down(&r);
	teardown();

	setenv("NVRM_FAKE_FOREIGN_KERNELS", "count", 1);
	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &other, &b), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, b, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	counts = nvrm_fake_chan_counts(r.ch);
	CHECK_EQ(counts.foreign_launches, 1);
	CHECK_EQ(counts.launches, 1);
	CHECK(data_word(&r) != PAYLOAD);	/* not computed */
	nvrm_compute_kernel_destroy(b);
	rig_down(&r);
	teardown();
	unsetenv("NVRM_FAKE_FOREIGN_KERNELS");
}

/*
 * A 57-bit chip (the fixtures profile gb100: GMMU format version 3) whose RM
 * places high.  libnvrm relies on the addresses it asks for being low in two
 * places, and a cut address is a wrong result without a message:
 *   - the launch area: SEND_PCAS_A holds the QMD address shifted by 8 in 32
 *     bits, so the area must be below 2^40: nvrm_compute_open asks for it
 *     below that limit (the RM takes it as rangeHi), and refuses an area the
 *     backend placed above;
 *   - the addresses of the launch description (code, constant buffers): the
 *     check refuses an address at or above 2^49 (VA_BITS).
 */
static void
test_high_addresses(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_launch_params lp;
	nvrm_compute_kernel *k = NULL;
	kparams kp;
	rig r;

	/* high placement on the 57-bit chip: the queue still opens, its area
	 * is below 2^40, and a launch computes */
	setenv("NVRM_FAKE_VA_PLACEMENT", "high", 1);
	setenv("NVRM_FAKE_PROFILE", "gb100", 1);
	{
		nvrm_enum_opts o = { .backend = "fake" };
		char err[200];

		CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	}
	CHECK(rig_up(&r));
	CHECK(r.cx->va >= (1ULL << 20) && (r.cx->va + 1) >> QMD_VA_BITS == 0);
	CHECK(r.data.va > (1ULL << 49));	/* the buffers are high */
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
	unsetenv("NVRM_FAKE_VA_PLACEMENT");
}

/* A backend that places the launch area above the limit it was given (the
 * seam places the next reservation at 2^41): the reservation is refused as
 * a whole, nothing is cut. */
static void
test_launch_area_above_limit(void)
{
	nvrm_compute *cx = NULL;
	nvrm_client_stats st = { .size = sizeof(st) };
	nvrm_client *cl;
	char limit[32];

	setup();
	cl = open_client();
	nvrm_fake_mem_va_place_fixed(1ULL << 41);
	CHECK_EQ(nvrm_compute_open(cl, nvrm_device_get(ctx, 0), &cx), NVRM_E_RANGE);
	/* the message names the limit, and the reservation is released */
	(void)snprintf(limit, sizeof(limit), "0x%jx", (uintmax_t)1 << QMD_VA_BITS);
	CHECK(strstr(nvrm_client_errmsg(cl), "not below") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), limit) != NULL);
	CHECK(cx == NULL);
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_reservations, 0);
	nvrm_fake_mem_va_place(0);
	nvrm_client_close(cl);
	teardown();
}

/* A queue closed while launches are in flight waits for them; so does a
 * kernel destroyed. */
static void
test_close_inflight(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	kparams kp;
	rig r;

	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	drain(&r);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	CHECK_EQ(r.cx->leaked, 0);
	CHECK_EQ(nvrm_compute_kernel_destroy(NULL), NVRM_OK);
	CHECK_EQ(nvrm_compute_close(NULL), NVRM_OK);
	rig_down(&r);
	teardown();
}

/* A wait that does not finish frees nothing the GPU may still read: the
 * kernel's code stays mapped, and a queue closes its channel before it
 * frees its area. */
static void
test_close_unfinished(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_client_stats st0 = { .size = sizeof(st0) }, st = { .size = sizeof(st) };
	kparams kp;
	rig r;

	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st0), NVRM_OK);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	/* the engine never runs: the wait of the destroy times out, and the
	 * caller is told that the GPU may still read the code */
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_E_TIMEOUT);
	CHECK_EQ(r.cx->leaked, 1);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem);
	CHECK_EQ(st.live_reservations, st0.live_reservations);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 0);
	/* the queue closes: its channel is gone before its memory is, and the
	 * work that never ran is reported, not hidden */
	CHECK_EQ(nvrm_compute_close(r.cx), NVRM_E_TIMEOUT);
	r.cx = NULL;
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_channels, 0);
	/* the kept code went with the channel: the rig's four buffers are left */
	CHECK_EQ(st.live_mem, 4);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_reservations, 4);
	nvrm_client_close(r.cl);
	teardown();
}

/* ---- the fake compute engine ----------------------------------------------- */

/* A pushbuffer written by hand into the rig's buffer and submitted. */
typedef struct hand {
	uint32_t	w[64];
	unsigned	n;
} hand;

static void
hput(hand *h, uint32_t word)
{
	h->w[h->n++] = word;
}

static void
hmeth(hand *h, unsigned off, uint32_t data)
{
	hput(h, nvrm_method_header(NVRM_SUBCH_COMPUTE, off, 1,
	    NVRM_MTHD_OP_INC));
	hput(h, data);
}

/* The state a launch needs, bit by bit: bind, windows, QMD, schedule. */
#define H_BIND		0x1
#define H_SHARED	0x2
#define H_LOCAL		0x4
#define H_PCAS_A	0x8
#define H_PCAS_B	0x10
#define H_ALL		(H_BIND | H_SHARED | H_LOCAL | H_PCAS_A | H_PCAS_B)

static void
hbuild(hand *h, unsigned parts, uint64_t qmd_va, uint32_t pcas_b)
{
	h->n = 0;
	if (parts & H_BIND)
		hmeth(h, NVRM_MTHD_SET_OBJECT, NVRM_FAKE_CLASS_COMPUTE);
	if (parts & H_SHARED)
		hmeth(h, NVRM_CMTHD_SHARED_WINDOW_A, 1);
	if (parts & H_LOCAL)
		hmeth(h, NVRM_CMTHD_LOCAL_WINDOW_B, 0xff000000U);
	if (parts & H_PCAS_A)
		hmeth(h, NVRM_CMTHD_SEND_PCAS_A, (uint32_t)(qmd_va >> 8));
	if (parts & H_PCAS_B)
		hput(h, nvrm_method_immd(NVRM_SUBCH_COMPUTE,
		    NVRM_CMTHD_SEND_SIGNALING_PCAS2_B, pcas_b));
}

/* Submit the hand-written pushbuffer and wait: the channel state after. */
static int
hrun(rig *r, const hand *h, uint64_t *errp)
{
	nvrm_gp_entry e = { 0 };
	nvrm_submit_result sr = { 0 };
	nvrm_chan_status cs = { 0 };
	int rc;

	CHECK_EQ(nvrm_mem_write(r->pb.mem, 0, h->w, h->n * sizeof(h->w[0])),
	    NVRM_OK);
	e.va = r->pb.va;
	e.dwords = h->n;
	rc = nvrm_chan_submit(r->ch, &e, 1, NULL, &sr);
	/* the fake runs the pushbuffer at the doorbell: a channel it kills
	 * may be dead before the submit returns */
	CHECK(rc == NVRM_OK || rc == NVRM_E_LOST);
	if (rc == NVRM_OK)
		rc = nvrm_chan_wait(r->ch, sr.point, SHORT_NS);
	CHECK_EQ(nvrm_chan_status_get(r->ch, &cs), NVRM_OK);
	*errp = cs.error;
	return (rc == NVRM_OK && cs.state == NVRM_CHAN_ALIVE);
}

/* A QMD of the rig's kernel written at the start of the buffer of the QMD
 * (the launch area is the context's, so this one has a page of its own). */
static uint64_t
hand_qmd(rig *r, test_buf *qb, void (*tweak)(uint32_t *q))
{
	nvrm_compute_desc k = good_desc(r);
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];

	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd), NULL,
	    0), NVRM_OK);
	if (tweak != NULL) {
		uint32_t q[NVRM_QMD_DWORDS];

		memcpy(q, qmd, sizeof(q));
		tweak(q);
		memcpy(qmd, q, sizeof(q));
	}
	CHECK_EQ(nvrm_mem_write(qb->mem, 0, qmd, NVRM_QMD_BYTES), NVRM_OK);
	return (qb->va);
}

#define QTWEAK(name, stmt) static void name(uint32_t *q) { stmt; }
