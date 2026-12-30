/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test_fake_cases.h - 5 test cases: fake_sequence, fake_program, fake_unbound, ... of compute_test.  Included by compute_test.c, in order; not a file of its own.
 */

QTWEAK(q_major, nvrm_qmd_set(q, NVRM_QMD_F_MAJOR_VERSION, 3))
QTWEAK(q_minor, nvrm_qmd_set(q, NVRM_QMD_F_MINOR_VERSION, 1))
QTWEAK(q_type, nvrm_qmd_set(q, NVRM_QMD_F_QMD_TYPE, 0))
QTWEAK(q_gw0, nvrm_qmd_set(q, NVRM_QMD_F_GRID_WIDTH, 0))
QTWEAK(q_gh0, nvrm_qmd_set(q, NVRM_QMD_F_GRID_HEIGHT, 0))
QTWEAK(q_gd0, nvrm_qmd_set(q, NVRM_QMD_F_GRID_DEPTH, 0))
QTWEAK(q_tx0, nvrm_qmd_set(q, NVRM_QMD_F_THREADS_X, 0))
QTWEAK(q_ty0, nvrm_qmd_set(q, NVRM_QMD_F_THREADS_Y, 0))
QTWEAK(q_tz0, nvrm_qmd_set(q, NVRM_QMD_F_THREADS_Z, 0))
QTWEAK(q_reg0, nvrm_qmd_set(q, NVRM_QMD_F_REGISTER_COUNT, 0))
QTWEAK(q_prog0, nvrm_qmd_set(q, NVRM_QMD_F_PROGRAM_ADDRESS_LOWER, 0);
    nvrm_qmd_set(q, NVRM_QMD_F_PROGRAM_ADDRESS_UPPER, 0))
QTWEAK(q_prog_al, nvrm_qmd_set(q, NVRM_QMD_F_PROGRAM_ADDRESS_LOWER,
    nvrm_qmd_get(q, NVRM_QMD_F_PROGRAM_ADDRESS_LOWER) + 1))
QTWEAK(q_cb_invalid, nvrm_qmd_set(q, NVRM_QMD_CBUF_VALID(0), 0))
QTWEAK(q_cb_small, nvrm_qmd_set(q, NVRM_QMD_CBUF_SIZE(0), 0))
QTWEAK(q_cb_short, nvrm_qmd_set(q, NVRM_QMD_CBUF_SIZE(0), 2))
QTWEAK(q_prog_unmapped, nvrm_qmd_set(q, NVRM_QMD_F_PROGRAM_ADDRESS_UPPER,
    0x100000))
QTWEAK(q_cb_unmapped, nvrm_qmd_set(q, NVRM_QMD_CBUF_ADDR_UPPER(0), 0x70000))

/* A QMD the hardware would refuse kills the channel with the unsupported
 * error, a QMD that reads outside the mapped memory with the MMU error,
 * and a good one launches. */
static void
test_fake_engine(void)
{
	static const struct {
		const char *what;
		void (*tweak)(uint32_t *);
		uint64_t err;
	} t[] = {
		{ "QMD major version", q_major, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "QMD minor version", q_minor, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "QMD type", q_type, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "grid width 0", q_gw0, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "grid height 0", q_gh0, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "grid depth 0", q_gd0, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "threads x 0", q_tx0, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "threads y 0", q_ty0, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "threads z 0", q_tz0, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "register count 0", q_reg0, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "program address 0", q_prog0, NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "program address unaligned", q_prog_al,
		    NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "constant buffer 0 not valid", q_cb_invalid,
		    NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "constant buffer 0 too small", q_cb_small,
		    NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "constant buffer 0 without the parameters", q_cb_short,
		    NVRM_FAKE_CHAN_ERR_UNSUPPORTED },
		{ "program not mapped", q_prog_unmapped,
		    NVRM_FAKE_CHAN_ERR_MMU },
		{ "constant buffer not mapped", q_cb_unmapped,
		    NVRM_FAKE_CHAN_ERR_MMU },
	};
	unsigned i;
	uint64_t err;
	rig r;
	test_buf qb;
	hand h;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		setup();
		CHECK(rig_up(&r));
		CHECK_EQ(buf_init(r.cl, &qb, 4096), NVRM_OK);
		hbuild(&h, H_ALL, hand_qmd(&r, &qb, t[i].tweak), 3);
		if (hrun(&r, &h, &err) || err != t[i].err) {
			printf("FAIL %s: the channel is alive or error %ju\n",
			    t[i].what, (uintmax_t)err);
			t_fails++;
		}
		t_checks++;
		CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 0);
		CHECK_EQ(data_word(&r), SENTINEL);
		buf_release(r.cl, &qb);
		rig_down(&r);
		teardown();
	}
}

/* The launch needs the class bound and both windows set; PCAS_B with
 * another action, and a method the fake does not know, are ignored. */
static void
test_fake_sequence(void)
{
	static const unsigned missing[] = { H_BIND, H_SHARED, H_LOCAL };
	unsigned i;
	uint64_t err;
	rig r;
	test_buf qb;
	hand h;

	setup();
	CHECK(rig_up(&r));
	CHECK_EQ(buf_init(r.cl, &qb, 4096), NVRM_OK);
	/* the whole sequence, by hand, launches */
	hbuild(&h, H_ALL, hand_qmd(&r, &qb, NULL), 3);
	CHECK(hrun(&r, &h, &err));
	CHECK_EQ(data_word(&r), PAYLOAD);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 1);
	/* another action, an unknown method, the second window half: no
	 * launch, no fault */
	hbuild(&h, H_ALL & ~H_PCAS_B, qb.va, 0);
	hput(&h, nvrm_method_immd(NVRM_SUBCH_COMPUTE,
	    NVRM_CMTHD_SEND_SIGNALING_PCAS2_B, 1));
	hput(&h, nvrm_method_immd(NVRM_SUBCH_COMPUTE,
	    NVRM_CMTHD_SEND_SIGNALING_PCAS_B, NVRM_PCAS_SCHEDULE |
	    NVRM_PCAS_INVALIDATE));
	hput(&h, nvrm_method_immd(NVRM_SUBCH_COMPUTE, NVRM_CMTHD_WAIT_FOR_IDLE,
	    0));
	hmeth(&h, NVRM_CMTHD_SHARED_WINDOW_B, 0);
	hmeth(&h, NVRM_CMTHD_LOCAL_WINDOW_A, 0);
	CHECK(hrun(&r, &h, &err));
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 1);
	/* INVALIDATE_SHADER_CACHES drops the instruction cache only when its
	 * instruction bit is set */
	hbuild(&h, H_BIND, qb.va, 0);
	hput(&h, nvrm_method_immd(NVRM_SUBCH_COMPUTE,
	    NVRM_CMTHD_INVALIDATE_SHADER_CACHES,
	    NVRM_INVALIDATE_SHADER_DATA | NVRM_INVALIDATE_SHADER_CONSTANT));
	CHECK(hrun(&r, &h, &err));
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 0);
	hput(&h, nvrm_method_immd(NVRM_SUBCH_COMPUTE,
	    NVRM_CMTHD_INVALIDATE_SHADER_CACHES,
	    NVRM_INVALIDATE_SHADER_INSTRUCTION));
	CHECK(hrun(&r, &h, &err));
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 1);
	buf_release(r.cl, &qb);
	rig_down(&r);
	teardown();
	for (i = 0; i < sizeof(missing) / sizeof(missing[0]); i++) {
		setup();
		CHECK(rig_up(&r));
		CHECK_EQ(buf_init(r.cl, &qb, 4096), NVRM_OK);
		hbuild(&h, H_ALL & ~missing[i], hand_qmd(&r, &qb, NULL), 3);
		CHECK(!hrun(&r, &h, &err));
		CHECK_EQ(err, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 0);
		buf_release(r.cl, &qb);
		rig_down(&r);
		teardown();
	}
	/* the QMD address is not mapped: the read of the QMD faults */
	setup();
	CHECK(rig_up(&r));
	hbuild(&h, H_ALL, 0x7fff00000ULL, 3);
	CHECK(!hrun(&r, &h, &err));
	CHECK_EQ(err, NVRM_FAKE_CHAN_ERR_MMU);
	rig_down(&r);
	teardown();
}

/* A program the fake does not know is not run; a target it cannot write
 * kills the channel. */
static void
test_fake_program(void)
{
	uint64_t err, bad_target = 0x7fff00000ULL;
	uint8_t zero[sizeof(nvrm_fake_store_const_code)] = { 0 };
	rig r;
	test_buf qb;
	hand h;

	setup();
	CHECK(rig_up(&r));
	CHECK_EQ(buf_init(r.cl, &qb, 4096), NVRM_OK);
	/* another program: the code buffer holds zeros */
	CHECK_EQ(nvrm_mem_write(r.code.mem, 0, zero, sizeof(zero)), NVRM_OK);
	hbuild(&h, H_ALL, hand_qmd(&r, &qb, NULL), 3);
	CHECK(!hrun(&r, &h, &err));
	CHECK_EQ(err, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	CHECK_EQ(data_word(&r), SENTINEL);
	buf_release(r.cl, &qb);
	rig_down(&r);
	teardown();
	/* the constants name an address that is not mapped */
	setup();
	CHECK(rig_up(&r));
	CHECK_EQ(buf_init(r.cl, &qb, 4096), NVRM_OK);
	CHECK_EQ(nvrm_mem_write(r.cbuf.mem, NVRM_CB0_PARAMS + LK_PARAM_TARGET_OFF, &bad_target,
	    sizeof(bad_target)), NVRM_OK);
	hbuild(&h, H_ALL, hand_qmd(&r, &qb, NULL), 3);
	CHECK(!hrun(&r, &h, &err));
	CHECK_EQ(err, NVRM_FAKE_CHAN_ERR_MMU);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 0);
	buf_release(r.cl, &qb);
	rig_down(&r);
	teardown();
}

/* A compute method on a subchannel whose class was never bound kills the
 * channel; a method on another subchannel is not the compute engine's. */
static void
test_fake_unbound(void)
{
	uint64_t err;
	rig r;
	hand h;

	setup();
	CHECK(rig_up(&r));
	h.n = 0;
	hmeth(&h, NVRM_CMTHD_SHARED_WINDOW_A, 1);
	CHECK(!hrun(&r, &h, &err));
	CHECK_EQ(err, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	rig_down(&r);
	teardown();
	/* each method the fake implements is refused on its own while the class
	 * is not bound: the QMD address, the local window, the schedule */
	{
		static const unsigned only[] = { H_PCAS_A, H_LOCAL, H_PCAS_B };
		unsigned i;

		for (i = 0; i < sizeof(only) / sizeof(only[0]); i++) {
			setup();
			CHECK(rig_up(&r));
			hbuild(&h, only[i], 0x1000, 3);
			CHECK(!hrun(&r, &h, &err));
			CHECK_EQ(err, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
			rig_down(&r);
			teardown();
		}
	}
	/* a channel without the compute engine: subchannel 1 has no class and
	 * no object is bound there: the method is refused (every method of an
	 * unbound subchannel is) */
	setup();
	{
		nvrm_client *cl = open_client();
		nvrm_chan *cp = make_chan(cl, NVRM_ENG_COPY);
		test_buf pb;
		nvrm_gp_entry e = { 0 };
		nvrm_submit_result sr = { 0 };

		CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
		h.n = 0;
		hmeth(&h, NVRM_CMTHD_SEND_PCAS_A, 0x10);
		CHECK_EQ(nvrm_mem_write(pb.mem, 0, h.w, h.n * sizeof(h.w[0])),
		    NVRM_OK);
		e.va = pb.va;
		e.dwords = h.n;
		{
			nvrm_chan_status cs = { .size = sizeof(cs) };
			int rc = nvrm_chan_submit(cp, &e, 1, NULL, &sr);

			CHECK(rc == NVRM_OK || rc == NVRM_E_LOST);
			(void)nvrm_chan_wait(cp, sr.point, SHORT_NS);
			CHECK_EQ(nvrm_chan_status_get(cp, &cs), NVRM_OK);
			CHECK_EQ(cs.state, NVRM_CHAN_DEAD);
			CHECK_EQ(cs.error, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		}
		buf_release(cl, &pb);
		nvrm_chan_destroy(cp);
		nvrm_client_close(cl);
	}
	teardown();
	/* the 2D subchannel is not compute */
	setup();
	CHECK(rig_up(&r));
	h.n = 0;
	hput(&h, nvrm_method_header(3, NVRM_CMTHD_SHARED_WINDOW_A, 1,
	    NVRM_MTHD_OP_INC));
	hput(&h, 1);
	/* nothing is bound on the 2D subchannel: refused, not ignored */
	CHECK(!hrun(&r, &h, &err));
	CHECK_EQ(err, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	rig_down(&r);
	teardown();
}

/* A queue whose channel died while a launch was in flight is closed all the
 * same, and says so. */
static void
test_close_dead(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_client_stats st = { .size = sizeof(st) };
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
	nvrm_fake_chan_fault(r.ch, 21);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_E_LOST);
	CHECK_EQ(nvrm_compute_close(r.cx), NVRM_E_LOST);
	r.cx = NULL;
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_channels, 0);
	rig_down(&r);
	teardown();
}

/* The occupancy in the QMD: the target shared memory configuration is for as
 * many blocks as the multiprocessor holds, by its warps and by its blocks. */
static void
test_qmd_occupancy(void)
{
	static const struct {
		uint32_t smem, thr, warps, blocks;
		unsigned target;
		const char *why;
	} t[] = {
		/* 4 warps, 2560 bytes: 48/4 = 12 blocks want 30 KiB (the 32
		 * KiB configuration, code 9); 64/4 = 16 want 40 KiB (64 KiB,
		 * code 17) */
		{ 2560, 128, 0, 0, 17, "defaults: 64 warps" },
		{ 2560, 128, 48, 24, 9, "48 warps override" },
		{ 2560, 128, 64, 24, 17, "64 warps (GB100)" },
		/* 1 warp, 1280 bytes: the 32 blocks of the default want 40 KiB
		 * (code 17); 24 blocks want 30 KiB (code 9); 8 blocks want
		 * 10 KiB (16 KiB, code 5) */
		{ 1280, 32, 0, 0, 17, "defaults: 32 blocks" },
		{ 1280, 32, 64, 24, 9, "24 blocks" },
		{ 1280, 32, 64, 32, 17, "32 blocks" },
		{ 1280, 32, 64, 8, 5, "8 blocks" },
		/* a block of 32 warps on an SM of 16: one block at least */
		{ 2048, 1024, 16, 24, 3, "no fewer than one block" },
	};
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
	nvrm_compute_desc k;
	unsigned i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		k = good_desc(NULL);
		k.smem_bytes = t[i].smem;
		k.block[0] = t[i].thr;
		k.max_warps_per_mp = t[i].warps;
		k.max_blocks_per_mp = t[i].blocks;
		CHECK_EQ(nvrm_compute_qmd_build(CLASS_A, &k, qmd, sizeof(qmd),
		    NULL, 0), NVRM_OK);
		if (qget(qmd, NVRM_QMD_F_TARGET_SM_CONFIG) != t[i].target)
			printf("(occupancy case: %s)\n", t[i].why);
		CHECK_EQ(qget(qmd, NVRM_QMD_F_TARGET_SM_CONFIG), t[i].target);
	}
	/* the limits are checked at the exact boundary */
	k = good_desc(NULL);
	k.max_warps_per_mp = 64;
	k.max_blocks_per_mp = 32;
	CHECK_EQ(nvrm_compute_qmd_build(CLASS_B, &k, qmd, sizeof(qmd), NULL, 0),
	    NVRM_OK);
	k.max_warps_per_mp = 65;
	CHECK_EQ(nvrm_compute_qmd_build(CLASS_B, &k, qmd, sizeof(qmd), NULL, 0),
	    NVRM_E_RANGE);
	k.max_warps_per_mp = 64;
	k.max_blocks_per_mp = 33;
	CHECK_EQ(nvrm_compute_qmd_build(CLASS_B, &k, qmd, sizeof(qmd), NULL, 0),
	    NVRM_E_RANGE);
}

/* A launch of a queue builds its QMD with the device's limits: the same
 * kernel on the GB100 fake (64 warps) and on the default fake (48). */
static uint32_t force_blocks;	/* the client's block limit, when a test sets one */
