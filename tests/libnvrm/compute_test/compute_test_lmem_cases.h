/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test_lmem_cases.h - local memory of a launch: the area's size from
 * the device's own numbers, the QMD fields of every layout, the area of a
 * queue (made, grown, kept, freed), and the engine's fault for a launch that
 * asks for local memory the area does not give.  Included by compute_test.c.
 */

/* ga106m as the fake reports it: 15 TPCs, 2 SMs of a TPC, 48 warps of an SM. */
enum {
	LM_TPCS = 15, LM_MP_PER_TPC = 2, LM_WARPS = 48,
	LM_THREAD_BYTES = 1024,
	/* 1024 * 32 = 32768 = a warp; * 48 * 2 = 3145728 = a TPC (already
	 * 0x8000 aligned); * 15 = 47185920 = the area (0x20000 aligned) */
	LM_PER_WARP = 32768, LM_PER_TPC = 3145728, LM_AREA = 47185920
};

static void
test_lmem_size(void)
{
	nvrm_lmem_size sz;

	CHECK(nvrm_lmem_size_for(LM_THREAD_BYTES, 0, LM_WARPS, LM_MP_PER_TPC,
	    LM_TPCS, &sz));
	CHECK_EQ(sz.per_warp, LM_PER_WARP);
	CHECK_EQ(sz.per_tpc, LM_PER_TPC);
	CHECK_EQ(sz.total, LM_AREA);
	/* 16 bytes: a warp is 512 (already 0x200); a TPC 512*96 = 49152 is
	 * aligned up to 0x8000 multiples = 65536; the area 15 TPCs = 983040, aligned to 1048576 */
	CHECK(nvrm_lmem_size_for(16, 0, LM_WARPS, LM_MP_PER_TPC, LM_TPCS, &sz));
	CHECK_EQ(sz.per_warp, 512);
	CHECK_EQ(sz.per_tpc, 65536);
	CHECK_EQ(sz.total, 1048576);
	/* 4 bytes: 128 aligns to a 0x200 warp */
	CHECK(nvrm_lmem_size_for(4, 0, 1, 1, 1, &sz));
	CHECK_EQ(sz.per_warp, 512);
	CHECK_EQ(sz.per_tpc, 0x8000);
	CHECK_EQ(sz.total, 0x20000);
	/* a call-return stack adds to the warp before the alignment (NVK:
	 * align(32 * bytes + crs, 0x200)): 32768 + 100 aligns to 33280 */
	CHECK(nvrm_lmem_size_for(LM_THREAD_BYTES, 100, LM_WARPS, LM_MP_PER_TPC,
	    LM_TPCS, &sz));
	CHECK_EQ(sz.per_warp, 33280);
	CHECK_EQ(NVRM_LMEM_CRS_BYTES, 0);
	/* a number the device did not report: no area */
	CHECK(!nvrm_lmem_size_for(0, 0, LM_WARPS, LM_MP_PER_TPC, LM_TPCS, &sz));
	CHECK(!nvrm_lmem_size_for(16, 0, 0, LM_MP_PER_TPC, LM_TPCS, &sz));
	CHECK(!nvrm_lmem_size_for(16, 0, LM_WARPS, 0, LM_TPCS, &sz));
	CHECK(!nvrm_lmem_size_for(16, 0, LM_WARPS, LM_MP_PER_TPC, 0, &sz));
	/* the area does not fit 64 bits */
	CHECK(!nvrm_lmem_size_for(UINT32_MAX, 0, UINT32_MAX, UINT32_MAX,
	    UINT32_MAX, &sz));
}

/* The size of a thread's local memory lands where each layout puts it: the
 * bits are those of Mesa's MIT class headers (clc3c0, clc6c0, clcbc0 and
 * clcdc0 qmd.h), read by a decoder that shares nothing with the library. */
static void
test_lmem_qmd_fields(void)
{
	static const struct {
		uint32_t cls;
		unsigned lo_hi, lo_lo, hi_hi, hi_lo;
	} v[] = {
		{ TURING_COMPUTE_A, 951, 928, 983, 960 },
		{ AMPERE_COMPUTE_A, 759, 736, 1623, 1600 },
		{ HOPPER_COMPUTE_A, 535, 512, 567, 544 },
	};
	nvrm_compute_desc k = good_desc(NULL);
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
	unsigned i;

	k.lmem_bytes = 1000;
	for (i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
		memset(qmd, 0, sizeof(qmd));
		CHECK_EQ(nvrm_compute_qmd_build(v[i].cls, &k, qmd, sizeof(qmd),
		    NULL, 0), NVRM_OK);
		/* 1000 rounds up to 1008, a multiple of 16 */
		CHECK_EQ(wire_bits((const uint32_t *)(void *)qmd, v[i].lo_hi,
		    v[i].lo_lo), 1008);
		CHECK_EQ(wire_bits((const uint32_t *)(void *)qmd, v[i].hi_hi,
		    v[i].hi_lo), 0);
	}
	memset(qmd, 0, sizeof(qmd));
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd), NULL,
	    0), NVRM_OK);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_LOCAL_LOW), 1008 >> NVRM_QMD_LOCAL_SHIFT);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_LOCAL_HIGH), 0);
	/* a kernel without local memory leaves the fields 0 */
	k.lmem_bytes = 0;
	memset(qmd, 0xff, sizeof(qmd));
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd), NULL,
	    0), NVRM_OK);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_LOCAL_LOW), 0);
}

/* The rig on the fake GPU of a profile, and the parameters of a launch of the
 * probe's kernel into its data buffer. */
static void
lm_rig_on(const char *profile, rig *r, kparams *kp,
    nvrm_compute_launch_params *lp)
{
	setenv("NVRM_FAKE_PROFILE", profile, 1);
	setup_keep_profile();
	CHECK(rig_up(r));
	kp->target = r->data.va + TARGET_OFF;
	kp->value = PAYLOAD;
	*lp = launch_params(kp);
}

static void
lm_rig(rig *r, kparams *kp, nvrm_compute_launch_params *lp)
{
	lm_rig_on("ga106m", r, kp, lp);
}

/* The area is made at the first launch that needs it, is the device's size,
 * grows for a kernel that needs more, stays for one that needs less, and
 * goes with the queue. */
static void
test_lmem_area(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_client_stats st0 = { .size = sizeof(st0) }, st = { .size = sizeof(st) };
	kparams kp;
	rig r;

	lm_rig(&r, &kp, &lp);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st0), NVRM_OK);
	CHECK_EQ(r.cx->lmem_bytes, 0);
	p.local_bytes = LM_THREAD_BYTES;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	CHECK_EQ(r.cx->lmem_bytes, LM_AREA);
	CHECK_EQ(r.cx->lmem.bytes_per_tpc, LM_PER_TPC);
	CHECK(r.cx->lmem.va != 0);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem + 2);	/* the kernel, the area */
	/* the same again, and a smaller one: the same area */
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(r.cx->lmem_bytes, LM_AREA);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	p.local_bytes = 16;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(r.cx->lmem_bytes, LM_AREA);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	/* a bigger one grows it: one area, the old one freed */
	p.local_bytes = 2 * LM_THREAD_BYTES;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	CHECK_EQ(r.cx->lmem_bytes, 2 * LM_AREA);
	CHECK_EQ(r.cx->lmem.bytes_per_tpc, 2 * LM_PER_TPC);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem + 2);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	/* the queue's end frees it */
	nvrm_compute_close(r.cx);
	r.cx = NULL;
	r.ch = NULL;
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem - 2);	/* the queue's memory too */
	rig_down(&r);
	teardown();
}

/* The engine faults a launch whose local memory has no area, or one that is
 * too small: what the card does without a place for it.  The area is broken
 * on purpose after the library made it. */
static void
test_lmem_fault(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_chan_status cs = { 0 };
	kparams kp;
	unsigned mode;
	rig r;

	p.local_bytes = LM_THREAD_BYTES;
	for (mode = 0; mode < 3; mode++) {
		lm_rig(&r, &kp, &lp);
		CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
		CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, LM_THREAD_BYTES, WAIT_NS),
		    NVRM_OK);
		if (mode == 0)
			r.cx->lmem.va = 0;		/* no area bound */
		else if (mode == 1)
			r.cx->lmem.bytes_per_tpc -= 0x8000;	/* too small */
		else
			r.cx->lmem.va += LM_AREA;	/* not mapped */
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_LOST);
		CHECK_EQ(nvrm_chan_status_get(r.ch, &cs), NVRM_OK);
		CHECK_EQ(cs.state, NVRM_CHAN_DEAD);
		CHECK_EQ(cs.error, NVRM_FAKE_CHAN_ERR_MMU);
		CHECK(data_word(&r) != PAYLOAD);
		/* the pointer of the area is the library's again for the free */
		if (mode == 0)
			r.cx->lmem.va = r.cx->lmem_va;
		else if (mode == 2)
			r.cx->lmem.va -= LM_AREA;
		nvrm_compute_kernel_destroy(k);
		k = NULL;
		rig_down(&r);
		teardown();
	}
}

/* More local memory than a thread may have, and than the device can give. */
static void
test_lmem_bounds(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_client_stats st0 = { .size = sizeof(st0) }, st = { .size = sizeof(st) };
	kparams kp;
	rig r;

	lm_rig(&r, &kp, &lp);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st0), NVRM_OK);
	p.local_bytes = NVRM_COMPUTE_MAX_LMEM + 1;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_E_RANGE);
	/* the largest a thread may have: 512 KiB for 2880 threads is above
	 * half of a small card's memory: a clear refusal, nothing made */
	r.cl->vram_size.value = 64ULL << 20;
	p.local_bytes = NVRM_COMPUTE_MAX_LMEM;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_NOMEM);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "local memory") != NULL);
	CHECK_EQ(r.cx->lmem_bytes, 0);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem + 1);	/* the kernel only */
	/* a device that reports no TPCs: the area cannot be sized */
	r.cl->tpc_count = 0;
	p.local_bytes = LM_THREAD_BYTES;
	nvrm_compute_kernel_destroy(k);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_NOTSUP);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
}

/*
 * Every generation's profile runs a kernel with local memory: the QMD layout of
 * its class carries the size, the methods name the area, and the fake engine
 * checks the area against the profile's own warps, SMs and TPCs.
 */
static void
test_lmem_profiles(void)
{
	static const char *const names[] = { "ga106m", "discrete", "gb100",
	    "unified" };
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	unsigned i;
	kparams kp;
	rig r;

	p.local_bytes = LM_THREAD_BYTES;
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		lm_rig_on(names[i], &r, &kp, &lp);
		CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		CHECK_EQ(data_word(&r), PAYLOAD);
		CHECK(r.cx->lmem_bytes >= r.cx->lmem.bytes_per_tpc);
		CHECK_EQ(r.cx->lmem.bytes_per_tpc % 0x8000, 0);
		CHECK_EQ(r.cx->lmem_bytes % 0x20000, 0);
		nvrm_compute_kernel_destroy(k);
		k = NULL;
		rig_down(&r);
		teardown();
	}
}

/* An area that would land in the local or shared memory window is placed
 * somewhere else on the same call (the launch succeeds, the area is outside
 * the windows), the first time and when it grows; the address that was in the
 * windows is given back, and the area the queue held until then is the old
 * one's only until the new one is made. */
static void
test_lmem_window_placement(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_client_stats st0 = { .size = sizeof(st0) }, st = { .size = sizeof(st) };
	uint64_t first_va;
	unsigned round;
	kparams kp;
	rig r;

	lm_rig(&r, &kp, &lp);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st0), NVRM_OK);
	for (round = 0; round < 2; round++) {
		p.local_bytes = (round + 1) * LM_THREAD_BYTES;
		CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
		/* the next reservation is placed inside the windows */
		nvrm_fake_mem_va_place(window_begin(r.cx->row));
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		CHECK_EQ(data_word(&r), PAYLOAD);
		CHECK(r.cx->lmem_va != 0);
		CHECK(!nvrm_compute_in_windows(r.cx->row, r.cx->lmem_va,
		    r.cx->lmem_bytes));
		CHECK_EQ(r.cx->lmem_bytes, (round + 1) * LM_AREA);
		CHECK_EQ(r.cx->lmem.va, r.cx->lmem_va);
		CHECK_EQ(r.cx->lmem.bytes_per_tpc, (round + 1) * LM_PER_TPC);
		if (round == 0)
			first_va = r.cx->lmem_va;
		CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
		k = NULL;
	}
	CHECK(r.cx->lmem_va != first_va || first_va != 0);
	/* one area, one address: the held hole and the old area are gone */
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_reservations, st0.live_reservations + 1);
	CHECK_EQ(st.live_mem, st0.live_mem + 1);
	rig_down(&r);
	teardown();
}

/* The per-thread bytes whose area is about fraction/16 of the device's video
 * memory (46080 bytes of area for each byte of a thread on ga106m). */
static uint32_t
lm_bytes_for(const nvrm_client *cl, unsigned sixteenths)
{
	nvrm_lmem_size sz;
	uint64_t target = cl->vram_size.value / 16 * sixteenths;
	uint32_t t = (uint32_t)(target / (LM_AREA / LM_THREAD_BYTES));

	t &= ~(NVRM_LMEM_ALIGN - 1);
	/* the alignments make the area a little more than the product */
	while (t > NVRM_LMEM_ALIGN && (!nvrm_lmem_size_for(t, 0, LM_WARPS,
	    LM_MP_PER_TPC, LM_TPCS, &sz) || sz.total > target))
		t -= NVRM_LMEM_ALIGN;
	CHECK(t <= NVRM_COMPUTE_MAX_LMEM);
	return (t);
}

/* Video memory held by something else: sixteenths of the device's memory
 * (sparse in the fake, nothing is touched). */
static nvrm_mem *
lm_occupy(nvrm_client *cl, unsigned sixteenths)
{
	nvrm_mem_params mp = { .kind = NVRM_MEM_VRAM };
	nvrm_mem *m = NULL;

	mp.bytes = cl->vram_size.value / 16 * sixteenths;
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &m), NVRM_OK);
	return (m);
}

/* Two queues of one client, both near the bound: the second gets the clear
 * memory error and has no area and no stale numbers, the first goes on. */
static void
test_lmem_two_queues(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_compute *cx2 = NULL;
	nvrm_mem *other;
	uint32_t t;
	kparams kp;
	rig r;

	lm_rig(&r, &kp, &lp);
	CHECK_EQ(nvrm_compute_open(r.cl, nvrm_device_get(ctx, 0), &cx2),
	    NVRM_OK);
	other = lm_occupy(r.cl, 3);
	t = lm_bytes_for(r.cl, 8);		/* half of the video memory */
	p.local_bytes = t;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK(r.cx->lmem_bytes != 0);
	CHECK_EQ(nvrm_compute_lmem_ensure(cx2, t, WAIT_NS), NVRM_E_NOMEM);
	CHECK(strstr(nvrm_compute_errmsg(cx2), "local memory") != NULL);
	CHECK_EQ(cx2->lmem_bytes, 0);
	CHECK_EQ(cx2->lmem_per_thread, 0);
	CHECK_EQ(cx2->lmem.va, 0);
	CHECK(cx2->lmem_mem == NULL && cx2->lmem_va == 0);
	/* the first queue goes on working */
	CHECK_EQ(nvrm_mem_write(r.data.mem, TARGET_OFF, &(uint32_t){ 0 }, 4),
	    NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	/* and when the first is closed the second can have its area */
	nvrm_compute_kernel_destroy(k);
	nvrm_compute_close(r.cx);
	r.cx = NULL;
	r.ch = NULL;
	CHECK_EQ(nvrm_compute_lmem_ensure(cx2, t, WAIT_NS), NVRM_OK);
	nvrm_compute_close(cx2);
	nvrm_mem_free(other);
	rig_down(&r);
	teardown();
}

/* Growing needs the old and the new area at once; when the new one does not
 * fit, the old one goes and the make is tried once more.  When that fails
 * too, the queue has no area and no stale numbers, and the next ask makes
 * one. */
static void
test_lmem_grow_when_full(void)
{
	uint32_t small, big;
	nvrm_mem *other;
	kparams kp;
	nvrm_compute_launch_params lp;
	rig r;

	lm_rig(&r, &kp, &lp);
	small = lm_bytes_for(r.cl, 3);
	big = lm_bytes_for(r.cl, 8);
	/* 6 held by another, 3 by the queue: 8 does not fit beside the old
	 * area (6 + 3 + 8 > 16) but does once it is freed (6 + 8) */
	other = lm_occupy(r.cl, 6);
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, small, WAIT_NS), NVRM_OK);
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, big, WAIT_NS), NVRM_OK);
	CHECK_EQ(r.cx->lmem_per_thread, big);
	CHECK(r.cx->lmem_bytes > 0 && r.cx->lmem.va == r.cx->lmem_va);
	CHECK(r.cx->lmem_mem != NULL);
	nvrm_compute_lmem_free(r.cx);
	nvrm_mem_free(other);
	/* 9 held by another: 8 does not fit with the old 3 (9 + 3 + 8) and
	 * not without it (9 + 8 > 16) */
	other = lm_occupy(r.cl, 9);
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, small, WAIT_NS), NVRM_OK);
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, big, WAIT_NS), NVRM_E_NOMEM);
	CHECK_EQ(r.cx->lmem_bytes, 0);
	CHECK_EQ(r.cx->lmem_per_thread, 0);
	CHECK_EQ(r.cx->lmem.va, 0);
	CHECK_EQ(r.cx->lmem.bytes_per_tpc, 0);
	CHECK(r.cx->lmem_mem == NULL && r.cx->lmem_va == 0);
	/* the next ask makes an area once the other let go */
	nvrm_mem_free(other);
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, big, WAIT_NS), NVRM_OK);
	CHECK_EQ(r.cx->lmem_per_thread, big);
	rig_down(&r);
	teardown();
}

/*
 * The kernels of the CUDA math library built for sm_86 that need local memory
 * (registers and bytes of each thread as the assembler reports them for the
 * eighteen of them; the families gemv, matinv, factor, lu_solve, gels and
 * qr_batched): none is refused any more, each launch runs on a ga106m.
 */
static void
test_lmem_math_library_kernels(void)
{
	static const struct { const char *name; unsigned gprs, lmem; } k18[] = {
		{ "gels_kernelIL14cudaDataType_t0EL12cb_trsm_type0EEv11cb_gels_job", 255, 1464 },
		{ "gels_kernelIL14cudaDataType_t1EL12cb_trsm_type1EEv11cb_gels_job", 255, 1464 },
		{ "gels_kernelIL14cudaDataType_t4EL12cb_trsm_type2EEv11cb_gels_job", 255, 1464 },
		{ "gels_kernelIL14cudaDataType_t5EL12cb_trsm_type3EEv11cb_gels_job", 255, 1464 },
		{ "gemv_kernel11cb_gemv_jobi", 48, 32 },
		{ "factor_kernelIL10cb_lu_type3EEv9cb_lu_job", 64, 52 },
		{ "matinv_kernelI6float2Ev13cb_matinv_job", 48, 32 },
		{ "matinv_kernelI7double2Ev13cb_matinv_job", 48, 32 },
		{ "matinv_kernelIdEv13cb_matinv_job", 48, 32 },
		{ "matinv_kernelIfEv13cb_matinv_job", 48, 32 },
		{ "lu_solve_kernelIL12cb_trsm_type0EEv11cb_lu_solvel", 64, 104 },
		{ "lu_solve_kernelIL12cb_trsm_type1EEv11cb_lu_solvel", 64, 104 },
		{ "lu_solve_kernelIL12cb_trsm_type2EEv11cb_lu_solvel", 64, 104 },
		{ "lu_solve_kernelIL12cb_trsm_type3EEv11cb_lu_solvel", 64, 104 },
		{ "qr_batched_kernelIL14cudaDataType_t0EEv9cb_qr_job", 255, 684 },
		{ "qr_batched_kernelIL14cudaDataType_t1EEv9cb_qr_job", 255, 684 },
		{ "qr_batched_kernelIL14cudaDataType_t4EEv9cb_qr_job", 255, 684 },
		{ "qr_batched_kernelIL14cudaDataType_t5EEv9cb_qr_job", 255, 684 },
	};
	nvrm_compute_launch_params lp;
	unsigned i;
	kparams kp;
	rig r;

	lm_rig(&r, &kp, &lp);
	for (i = 0; i < sizeof(k18) / sizeof(k18[0]); i++) {
		nvrm_compute_kernel_params p = kernel_params();
		nvrm_compute_kernel *k = NULL;
		uint32_t zero = 0;

		p.name = k18[i].name;
		p.gprs = k18[i].gprs;
		p.local_bytes = k18[i].lmem;
		CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
		CHECK_EQ(nvrm_mem_write(r.data.mem, TARGET_OFF, &zero, 4),
		    NVRM_OK);
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		CHECK_EQ(data_word(&r), PAYLOAD);
		nvrm_compute_kernel_destroy(k);
	}
	/* the largest of them (1464 bytes) set the area */
	CHECK(r.cx->lmem_per_thread == 1464);
	rig_down(&r);
	teardown();
}

/*
 * An SoC reports no video memory: the area is made in system memory and the
 * launch runs, for a small kernel (24 bytes of each thread, the size a card
 * boot showed a refused kernel to need) and for the 1 KiB array.  A size whose
 * bytes for each TPC do not fit the 40 bits of the size methods is refused by
 * name and nothing is made.
 */
static void
test_lmem_soc_and_size_bits(void)
{
	static const uint32_t sizes[] = { 24, LM_THREAD_BYTES };
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_launch_params lp;
	unsigned i;
	kparams kp;
	rig r;

	lm_rig_on("unified", &r, &kp, &lp);
	CHECK(!NVRM_HAVE(r.cl->vram_size) || r.cl->vram_size.value == 0);
	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		nvrm_compute_kernel *k = NULL;

		p.local_bytes = sizes[i];
		CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		CHECK_EQ(data_word(&r), PAYLOAD);
		nvrm_compute_kernel_destroy(k);
	}
	CHECK(r.cx->lmem_per_thread == LM_THREAD_BYTES);
	/* a device that does not say how much video memory it has is treated
	 * the same way */
	r.cl->vram_size.reason = NVRM_R_RM_FAILED;
	nvrm_compute_lmem_free(r.cx);
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, LM_THREAD_BYTES, WAIT_NS), NVRM_OK);
	CHECK(r.cx->lmem_bytes != 0);
	/* the bytes for each TPC above 2^40: no device is that big, so the
	 * device's numbers are set to what makes it so */
	r.cl->max_warps_per_mp = 1U << 12;
	r.cl->mp_per_tpc = 1U << 14;
	nvrm_compute_lmem_free(r.cx);
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, LM_THREAD_BYTES, WAIT_NS), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "40-bit") != NULL);
	CHECK_EQ(r.cx->lmem_bytes, 0);
	rig_down(&r);
	teardown();
}

/* The stack of a thread a caller asks for is added to the kernel's own local
 * memory; the sum is bounded; a launch description of the size before the
 * member has none. */
static void
test_lmem_stack_bytes(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	kparams kp;
	rig r;

	lm_rig(&r, &kp, &lp);
	p.local_bytes = LM_THREAD_BYTES;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	/* the size before stack_bytes: nothing is added */
	lp.size = NVRM_COMPUTE_LAUNCH_PARAMS_SIZE_BASE;
	lp.stack_bytes = 4096;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(r.cx->lmem_per_thread, LM_THREAD_BYTES);
	/* the whole structure: the stack is added, the area grows */
	lp.size = sizeof(lp);
	lp.stack_bytes = LM_THREAD_BYTES;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	CHECK_EQ(r.cx->lmem_per_thread, 2 * LM_THREAD_BYTES);
	CHECK_EQ(r.cx->lmem_bytes, 2 * LM_AREA);
	/* the sum above the most a thread may have */
	lp.stack_bytes = NVRM_COMPUTE_MAX_LMEM;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "stack") != NULL);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
}

/* The arithmetic of the area refuses what does not fit 64 bits, at each of
 * its three products. */
static void
test_lmem_size_overflow(void)
{
	nvrm_lmem_size sz;

	/* the warp's bytes times the warps of an SM */
	CHECK(!nvrm_lmem_size_for(UINT32_MAX, 0, UINT32_MAX, 1, 1, &sz));
	/* then the SMs of a TPC */
	CHECK(!nvrm_lmem_size_for(UINT32_MAX, 0, 1U << 20, UINT32_MAX, 1, &sz));
	/* then the TPCs */
	CHECK(!nvrm_lmem_size_for(UINT32_MAX, 0, 1U << 12, 1U << 12, UINT32_MAX,
	    &sz));
	/* each alignment adds before it rounds: a sum that wraps is no small
	 * area that succeeds.  The bytes for each TPC: 0xffffffe0 * 32 bytes a
	 * warp, 0x08000001 warps is 0xfffffffffffffc00, and the 0x8000
	 * alignment would add past 2^64. */
	CHECK(!nvrm_lmem_size_for(0xffffffe0U, 0, 0x08000001U, 1, 1, &sz));
	/* The area: 1 KiB a thread is 0x8000 a warp, and 3254779710 warps of
	 * 172961 SMs make 2^49 - 2 of them, 2^64 - 0x10000 bytes: the 0x20000
	 * alignment of the area would add past 2^64. */
	CHECK(!nvrm_lmem_size_for(1024, 0, 3254779710U, 172961U, 1, &sz));
	/* the numbers just below those that wrap fit */
	CHECK(nvrm_lmem_size_for(0xffffffe0U, 0, 0x08000000U, 1, 1, &sz));
	CHECK(nvrm_lmem_size_for(1024, 0, 3254779710U, 172960U, 1, &sz));
	/* one step below each: it fits */
	CHECK(nvrm_lmem_size_for(1 << 16, 0, 1 << 12, 1 << 12, 1 << 12, &sz));
}

/* The refusals of the area that need a queue: a device that reports one of
 * the numbers as 0, an area that does not fit 64 bits, an address that fails,
 * a queue that is dead when the area has to grow, and a device whose windows
 * leave no address for the area. */
static void
test_lmem_ensure_refusals(void)
{
	nvrm_compute_launch_params lp;
	nvrm_cs_class windows;
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	uint32_t saved[3];
	unsigned i;
	kparams kp;
	rig r;

	lm_rig(&r, &kp, &lp);
	saved[0] = r.cl->tpc_count;
	saved[1] = r.cl->mp_per_tpc;
	saved[2] = r.cl->max_warps_per_mp;
	/* each number of the device, 0 in turn */
	for (i = 0; i < 3; i++) {
		r.cl->tpc_count = i == 0 ? 0 : saved[0];
		r.cl->mp_per_tpc = i == 1 ? 0 : saved[1];
		r.cl->max_warps_per_mp = i == 2 ? 0 : saved[2];
		CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, LM_THREAD_BYTES, WAIT_NS),
		    NVRM_E_NOTSUP);
	}
	r.cl->tpc_count = saved[0];
	r.cl->mp_per_tpc = saved[1];
	r.cl->max_warps_per_mp = saved[2];
	/* an area that does not fit 64 bits */
	r.cl->mp_per_tpc = UINT32_MAX;
	r.cl->max_warps_per_mp = UINT32_MAX;
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, NVRM_COMPUTE_MAX_LMEM, WAIT_NS),
	    NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "64 bits") != NULL);
	r.cl->mp_per_tpc = saved[1];
	r.cl->max_warps_per_mp = saved[2];
	/* the address of the area cannot be reserved */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_VA_RESERVE, 1);
	CHECK(nvrm_compute_lmem_ensure(r.cx, LM_THREAD_BYTES, WAIT_NS) != NVRM_OK);
	nvrm_fake_mem_fail_clear();
	CHECK_EQ(r.cx->lmem_bytes, 0);
	/* the windows leave no address below the limit: every try is inside */
	windows = *r.cx->row;
	windows.local_window = 0;
	windows.shared_window = 0;
	{
		const nvrm_cs_class *row = r.cx->row;

		r.cx->row = &windows;
		CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, LM_THREAD_BYTES, WAIT_NS),
		    NVRM_E_RANGE);
		CHECK(strstr(nvrm_compute_errmsg(r.cx), "no address") != NULL);
		CHECK_EQ(r.cx->lmem_bytes, 0);
		r.cx->row = row;
	}
	/* an area that has to grow while the queue is dead */
	p.local_bytes = LM_THREAD_BYTES;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	nvrm_fake_chan_fault(r.ch, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	CHECK_EQ(nvrm_compute_lmem_ensure(r.cx, 2 * LM_THREAD_BYTES, WAIT_NS),
	    NVRM_E_LOST);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "idle") != NULL);
	CHECK_EQ(r.cx->lmem_per_thread, LM_THREAD_BYTES);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
}

/* A profile that gives none of the device's numbers: the library, told the
 * numbers by the caller, makes an area, and the engine, which has no numbers
 * to size one from, faults the launch as it would without a place for it. */
static void
test_lmem_engine_without_numbers(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	kparams kp;
	rig r;

	lm_rig_on("untabled", &r, &kp, &lp);
	r.cl->tpc_count = LM_TPCS;
	r.cl->mp_per_tpc = LM_MP_PER_TPC;
	r.cl->max_warps_per_mp = LM_WARPS;
	p.local_bytes = LM_THREAD_BYTES;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_LOST);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
}

/* A launch description of the size before stack_bytes, and one of size 0 (the
 * older meaning of "the current size"), has no stack_bytes: the bytes after the
 * structure are not read.  The structure sits at the end of a page and the page
 * after it is not readable. */
static void
test_lmem_launch_size_layout(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_launch_params lp, *guarded;
	nvrm_compute_kernel *k = NULL;
	size_t page = (size_t)sysconf(_SC_PAGESIZE);
	unsigned sizes[2] = { 0, NVRM_COMPUTE_LAUNCH_PARAMS_SIZE_BASE };
	unsigned i;
	char *mem;
	kparams kp;
	rig r;

	lm_rig(&r, &kp, &lp);
	mem = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0);
	CHECK(mem != MAP_FAILED);
	if (mem == MAP_FAILED)
		return;
	CHECK_EQ(mprotect(mem + page, page, PROT_NONE), 0);
	guarded = (nvrm_compute_launch_params *)(void *)(mem + page -
	    NVRM_COMPUTE_LAUNCH_PARAMS_SIZE_BASE);
	p.local_bytes = LM_THREAD_BYTES;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	for (i = 0; i < 2; i++) {
		memcpy(guarded, &lp, NVRM_COMPUTE_LAUNCH_PARAMS_SIZE_BASE);
		guarded->size = sizes[i];
		CHECK_EQ(nvrm_compute_launch(r.cx, k, guarded), NVRM_OK);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		/* no stack was asked for: the area is the kernel's own */
		CHECK_EQ(r.cx->lmem_per_thread, LM_THREAD_BYTES);
	}
	nvrm_compute_kernel_destroy(k);
	CHECK_EQ(munmap(mem, 2 * page), 0);
	rig_down(&r);
	teardown();
}

/* The wait for the queue to go idle before the area grows lasts as long as
 * the launch that asks for it says: with a launch pending on a queue that does
 * not run, a launch of 30 ms ends at about 30 ms and not at the default wait of
 * two seconds. */
static void
test_lmem_grow_timeout(void)
{
	enum { TIMEOUT_NS = 30000000, SLACK_NS = 500000000 };
	nvrm_compute_desc d = { 0 };
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = TIMEOUT_NS };
	struct timespec t0, t1;
	uint64_t spent;
	kparams kp;
	nvrm_compute_launch_params lp;
	rig r;

	lm_rig(&r, &kp, &lp);
	d = good_desc(&r);
	d.lmem_bytes = LM_THREAD_BYTES;
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, NULL), NVRM_OK);
	d.lmem_bytes = 2 * LM_THREAD_BYTES;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, NULL), NVRM_E_TIMEOUT);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	spent = (uint64_t)(t1.tv_sec - t0.tv_sec) * 1000000000ULL +
	    (uint64_t)t1.tv_nsec - (uint64_t)t0.tv_nsec;
	CHECK(spent >= TIMEOUT_NS);
	CHECK(spent < SLACK_NS);
	/* the area did not grow while the queue was busy */
	CHECK_EQ(r.cx->lmem_per_thread, LM_THREAD_BYTES);
	drain(&r);
	rig_down(&r);
	teardown();
}
