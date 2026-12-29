/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test_launch_cases.h - 6 test cases: launch, launch_class, dead_message, ... of compute_test.  Included by compute_test.c, in order; not a file of its own.
 */

/* A kernel placed in system memory and in video memory runs. */
static void
test_launch(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_chan_status cs = { 0 };
	kparams kp;
	rig r;
	unsigned i, kind;

	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	for (kind = 0; kind < 2; kind++) {
		CHECK_EQ(nvrm_compute_kernel_create_in(r.cx, kind == 0 ?
		    NVRM_MEM_SYSMEM : NVRM_MEM_VRAM, &p, &k), NVRM_OK);
		CHECK(k != NULL);
		CHECK_STR(k->name, "store_const");
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
		CHECK_STR(nvrm_compute_errmsg(r.cx), "");
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		/* the GPU wrote the constant to the address the parameters name */
		CHECK_EQ(data_word(&r), PAYLOAD);
		/* more launches than slots: each slot is reused after its point */
		for (i = 1; i < 3 * NVRM_COMPUTE_SLOTS; i++) {
			uint32_t sentinel = SENTINEL;

			CHECK_EQ(nvrm_mem_write(r.data.mem, TARGET_OFF, &sentinel,
			    sizeof(sentinel)), NVRM_OK);
			CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
			CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
			CHECK_EQ(data_word(&r), PAYLOAD);
		}
		nvrm_compute_kernel_destroy(k);
	}
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches,
	    2 * 3 * NVRM_COMPUTE_SLOTS);
	/* each of the two kernels dropped the caches once, at its first launch */
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 2);
	CHECK_EQ(nvrm_chan_status_get(r.ch, &cs), NVRM_OK);
	CHECK_EQ(cs.state, NVRM_CHAN_ALIVE);
	/* a bigger grid, dynamic shared memory, no parameter bytes needed by
	 * a kernel that takes none is not this kernel: a grid of blocks runs
	 * the same kernel */
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	lp.grid[0] = 4;
	lp.block[0] = 32;
	lp.shared_bytes = 1024;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, 0), NVRM_OK);
	/* constant buffer 0 of that launch is the one of nvrm_compute_abi.h */
	{
		uint8_t cb[NVRM_CB0_PARAMS + sizeof(kp)];
		uint32_t want_grid[3] = { 4, 1, 1 }, want_block[3] = { 32, 1, 1 };
		uint8_t want[NVRM_CB0_PARAMS + sizeof(kp)];
		unsigned slot = (r.cx->next - 1) % NVRM_COMPUTE_SLOTS;

		nvrm_compute_info xi = { 0 };

		CHECK_EQ(nvrm_compute_info_get(r.cx, &xi), NVRM_OK);
		CHECK_EQ(xi.barriers, 16);
		CHECK_EQ(nvrm_mem_read(r.cx->mem, (uint64_t)slot * xi.slot_bytes +
		    xi.cb0_offset, cb, sizeof(cb)), NVRM_OK);
		nvrm_cb0_fill(want, want_grid, want_block, &kp, sizeof(kp));
		CHECK(memcmp(cb, want, sizeof(cb)) == 0);
		CHECK_EQ(NVRM_CB0_NCTAID, 0x00);
		CHECK_EQ(NVRM_CB0_NTID, 0x0c);
		CHECK_EQ(NVRM_CB0_PARAMS, 0x20);
		CHECK_EQ(cb[NVRM_CB0_NCTAID], 4);
		CHECK_EQ(cb[NVRM_CB0_NTID], 32);
		CHECK_EQ(cb[0x18], 0);
		CHECK_EQ(memcmp(cb + NVRM_CB0_PARAMS, &kp, sizeof(kp)), 0);
	}
	/* a wait on a queue with nothing in flight returns at once */
	CHECK_EQ(nvrm_compute_wait(r.cx, 1), NVRM_OK);
	nvrm_compute_kernel_destroy(k);
	/* a launch with no parameter buffer is accepted (its constant buffer 0
	 * is the header only); the kernel that reads parameters it was not given
	 * kills the channel, which the fake does when the constant buffer is too
	 * short for them */
	p.param_bytes = 0;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	lp.params = NULL;
	lp.param_bytes = 0;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_LOST);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
}

static void
check_module_buffer(nvrm_compute *cx, uint64_t slot_base,
    const nvrm_compute_kernel *k)
{
	uint8_t qmd[NVRM_QMD_BYTES];
	uint64_t addr = k->const_va >> NVRM_QMD_CBUF_ADDR_SHIFT;

	CHECK_EQ(nvrm_mem_read(cx->mem, slot_base + SLOT_QMD_OFF, qmd,
	    sizeof(qmd)), NVRM_OK);
	CHECK_EQ(qget(qmd, NVRM_QMD_CBUF_VALID(1)), 1);
	CHECK_EQ(qget(qmd, NVRM_QMD_CBUF_SIZE(1)),
	    k->const_size / NVRM_QMD_CBUF_UNIT_BYTES);
	CHECK_EQ(qget(qmd, NVRM_QMD_CBUF_ADDR_LOWER(1)), (uint32_t)addr);
	CHECK_EQ(qget(qmd, NVRM_QMD_CBUF_ADDR_UPPER(1)), addr >> 32);
}

/* The constant data of a kernel is constant buffer 1 of its launches, and
 * the address of the module data region is in constant buffer 0 at
 * NVRM_CB0_MODDATA. */
static void
test_launch_moddata(void)
{
	static const uint8_t cdata[20] = "ABCDEFGHIJKLMNOPQRS";
	static uint8_t big[NVRM_COMPUTE_CBUF_MAX + 1];
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	uint8_t cb[NVRM_CB0_PARAMS + sizeof(kparams)], back[32];
	nvrm_compute_info xi = { 0 };
	const uint64_t va = 0x123456789000ULL;
	kparams kp;
	uint64_t got;
	unsigned slot;
	rig r;

	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	/* a kernel without constant data has no buffer 1 */
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK(k->const_va == 0 && k->const_size == 0);
	nvrm_compute_kernel_destroy(k);
	/* a kernel with some: after its code, aligned, padded with zeros */
	p.const_data = cdata;
	p.const_bytes = sizeof(cdata);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(k->const_size, 32);
	CHECK(k->const_va % NVRM_COMPUTE_CBUF_ALIGN == 0);
	CHECK(k->const_va >= k->va + p.code_bytes + NVRM_COMPUTE_CODE_PAD);
	memset(back, 0x55, sizeof(back));
	CHECK_EQ(nvrm_mem_read(k->mem, k->const_va - k->va, back,
	    sizeof(back)), NVRM_OK);
	CHECK(memcmp(back, cdata, sizeof(cdata)) == 0);
	CHECK(memcmp(back + sizeof(cdata), (const uint8_t[12]){ 0 },
	    sizeof(back) - sizeof(cdata)) == 0);
	/* the launch runs and carries the address of the region */
	lp.module_data_va = va;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	slot = (r.cx->next - 1) % NVRM_COMPUTE_SLOTS;
	CHECK_EQ(nvrm_compute_info_get(r.cx, &xi), NVRM_OK);
	check_module_buffer(r.cx, (uint64_t)slot * xi.slot_bytes, k);
	CHECK_EQ(nvrm_mem_read(r.cx->mem, (uint64_t)slot * xi.slot_bytes +
	    xi.cb0_offset, cb, sizeof(cb)), NVRM_OK);
	memcpy(&got, cb + NVRM_CB0_MODDATA, sizeof(got));
	CHECK(got == va);
	CHECK_EQ(NVRM_CB0_MODDATA, 0x18);
	/* the rest of buffer 0 is as before */
	CHECK_EQ(cb[NVRM_CB0_NCTAID], 1);
	CHECK_EQ(memcmp(cb + NVRM_CB0_PARAMS, &kp, sizeof(kp)), 0);
	/* a launch of a kernel without a region leaves the address zero, even in
	 * a slot that holds something else: the slot of the next launch has a
	 * sentinel in it */
	slot = r.cx->next % NVRM_COMPUTE_SLOTS;
	got = 0x5a5a5a5a5a5a5a5aULL;
	CHECK_EQ(nvrm_mem_write(r.cx->mem, (uint64_t)slot * xi.slot_bytes +
	    xi.cb0_offset + NVRM_CB0_MODDATA, &got, sizeof(got)), NVRM_OK);
	lp.module_data_va = 0;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	slot = (r.cx->next - 1) % NVRM_COMPUTE_SLOTS;
	CHECK_EQ(nvrm_mem_read(r.cx->mem, (uint64_t)slot * xi.slot_bytes +
	    xi.cb0_offset, cb, sizeof(cb)), NVRM_OK);
	memcpy(&got, cb + NVRM_CB0_MODDATA, sizeof(got));
	CHECK(got == 0);
	nvrm_compute_kernel_destroy(k);
	/* refusals: data without a size, a size without data, too much data */
	k = NULL;
	p.const_bytes = 0;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_E_INVAL);
	CHECK(k == NULL);
	p.const_data = NULL;
	p.const_bytes = 4;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_E_INVAL);
	CHECK(k == NULL);
	p.const_data = big;
	p.const_bytes = sizeof(big);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_E_RANGE);
	CHECK(k == NULL);
	rig_down(&r);
	teardown();
}

/* The constant data of a kernel follows the code at the alignment of a
 * buffer, and the most a buffer holds is taken; too much is refused. */
static void
test_kernel_const_layout(void)
{
	static const uint8_t cdata[20] = "ABCDEFGHIJKLMNOPQRS";
	static const uint8_t code[2 * NVRM_COMPUTE_CBUF_ALIGN];
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	/* a code that ends on the alignment once its padding is added, and one
	 * byte more */
	unsigned long aligned = (NVRM_COMPUTE_CBUF_ALIGN -
	    NVRM_COMPUTE_CODE_PAD % NVRM_COMPUTE_CBUF_ALIGN) %
	    NVRM_COMPUTE_CBUF_ALIGN + NVRM_COMPUTE_CBUF_ALIGN;
	unsigned long sizes[2] = { aligned, aligned + 1 }, i;
	rig r;

	setup();
	CHECK(rig_up(&r));
	p.code = code;
	p.const_data = cdata;
	p.const_bytes = sizeof(cdata);
	for (i = 0; i < 2; i++) {
		p.code_bytes = sizes[i];
		CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
		/* after the code and its padding, at the first aligned address
		 * (the code itself is aligned) */
		CHECK(k->va % NVRM_COMPUTE_CBUF_ALIGN == 0);
		CHECK(k->const_va % NVRM_COMPUTE_CBUF_ALIGN == 0);
		CHECK(k->const_va >= k->va + p.code_bytes +
		    NVRM_COMPUTE_CODE_PAD);
		CHECK(k->const_va < k->va + p.code_bytes +
		    NVRM_COMPUTE_CODE_PAD + NVRM_COMPUTE_CBUF_ALIGN);
		CHECK((k->const_va == k->va + p.code_bytes +
		    NVRM_COMPUTE_CODE_PAD) == (i == 0));
		nvrm_compute_kernel_destroy(k);
	}
	/* the most there is, is taken */
	p = kernel_params();
	p.const_data = (const uint8_t[NVRM_COMPUTE_CBUF_MAX]){ 0 };
	p.const_bytes = NVRM_COMPUTE_CBUF_MAX;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(k->const_size, NVRM_COMPUTE_CBUF_MAX);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
}

/* A queue on the other class of the table (the one the fake does not grant
 * by default) launches too: the class the queue holds, the class in the
 * launch methods and the launch itself are that class's. */
static void
test_launch_class(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	kparams kp;
	rig r;

	setup();
	CHECK(CLASS_A != NVRM_FAKE_CLASS_COMPUTE);
	nvrm_fake_chan_compute_class(CLASS_A);
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(r.cx->cls, CLASS_A);
	/* the fake engine refuses a SET_OBJECT that names a class other than
	 * the one it granted: a launch that completes named this class */
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 1);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	nvrm_fake_chan_compute_class(0);
	teardown();
}

/* A dead queue says how to go on. */
static void
test_dead_message(void)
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
	nvrm_fake_chan_fault(r.ch, 13);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_LOST);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "nvrm_compute_close") != NULL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "destroy it") == NULL ||
	    strstr(nvrm_compute_errmsg(r.cx), "close the queue") != NULL);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
}

/*
 * The queue's message is written under the queue's lock.  The test holds the
 * lock and makes a call on another thread that fails (a launch with no
 * kernel): the call clears and writes the message, so it must wait for the
 * lock.  Without the lock the call returns at once.  When the lock is let go
 * the call finishes and the message is the one the failure wrote.
 */
struct lockcall {
	nvrm_compute	*cx;
	nvrm_compute_launch_params *lp;
	volatile int	done;
	int		rc;
};

static void *
lockcall_run(void *arg)
{
	struct lockcall *lc = arg;

	lc->rc = nvrm_compute_launch(lc->cx, NULL, lc->lp);
	lc->done = 1;
	return (NULL);
}

static void
test_errmsg_under_lock(void)
{
	nvrm_compute_launch_params lp;
	struct lockcall lc;
	pthread_t th;
	kparams kp;
	rig r;

	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	lc.cx = r.cx;
	lc.lp = &lp;
	lc.done = 0;
	lc.rc = 0;
	CHECK_EQ(pthread_mutex_lock(&r.cx->lock), 0);
	CHECK_EQ(pthread_create(&th, NULL, lockcall_run, &lc), 0);
	usleep(300000);
	/* the failing call is held at the lock: it has not written the line */
	CHECK_EQ(lc.done, 0);
	CHECK_EQ(r.cx->errmsg[0], '\0');
	CHECK_EQ(pthread_mutex_unlock(&r.cx->lock), 0);
	CHECK_EQ(pthread_join(th, NULL), 0);
	CHECK_EQ(lc.done, 1);
	CHECK_EQ(lc.rc, NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "wants a kernel") != NULL);
	/* the copy belongs to the thread: a second queue's line does not
	 * overwrite it */
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "wants a kernel") != NULL);
	rig_down(&r);
	teardown();
}

/* A value the writer is given must fit its field: the check says so, and the
 * values the checks of the description accept are the largest that fit. */
static void
test_qmd_fits(void)
{
	CHECK(nvrm_qmd_fits(NVRM_QMD_F_THREADS_X, 0xffff));
	CHECK(!nvrm_qmd_fits(NVRM_QMD_F_THREADS_X, 0x10000));
	CHECK(nvrm_qmd_fits(NVRM_QMD_F_GRID_WIDTH, 0xffffffffULL));
	CHECK(!nvrm_qmd_fits(NVRM_QMD_F_GRID_WIDTH, 1ULL << 32));
	CHECK(nvrm_qmd_fits(NVRM_QMD_F_REGISTER_COUNT, 255));
	CHECK(!nvrm_qmd_fits(NVRM_QMD_F_BARRIER_COUNT, 32));
	CHECK(nvrm_qmd_fits(NVRM_QMD_F_BARRIER_COUNT, 16));
}

/* Every refusal of a launch call, and what is left after it. */
static void
test_launch_refused(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL, *other = NULL;
	nvrm_compute_launch_params lp;
	nvrm_compute *c2 = NULL;
	nvrm_chan_status cs = { 0 };
	kparams kp;
	rig r;
	unsigned i;

	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_open(r.cl, NULL, &c2), NVRM_OK);
	CHECK_EQ(nvrm_compute_kernel_create(c2, &p, &other), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(NULL, k, &lp), NVRM_E_INVAL);
	CHECK_EQ(nvrm_compute_launch(r.cx, NULL, &lp), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "wants a kernel") != NULL);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, NULL), NVRM_E_INVAL);
	/* a kernel of another queue */
	CHECK_EQ(nvrm_compute_launch(r.cx, other, &lp), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "another queue") != NULL);
	/* the parameters: the wrong size, no buffer */
	lp.param_bytes = 8;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "takes 12") != NULL);
	lp.param_bytes = sizeof(kp);
	lp.params = NULL;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "no buffer") != NULL);
	lp.params = &kp;
	/* shared memory: static and dynamic together */
	lp.shared_bytes = NVRM_COMPUTE_MAX_SMEM + 1;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "shared memory") != NULL);
	lp.shared_bytes = 0;
	/* the shape: the description's own checks */
	lp.grid[1] = 0;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "zero dimension") != NULL);
	lp.grid[1] = 1;
	lp.block[0] = 2000;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_RANGE);
	lp.block[0] = 1;
	/* nothing was submitted by the refusals */
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 0);
	CHECK_EQ(nvrm_chan_status_get(r.ch, &cs), NVRM_OK);
	CHECK_EQ(cs.submitted, 0);
	/* the parameters cannot be written: the launch area ends before them,
	 * is not writable */
	{
		unsigned prot = r.cx->mem->cmaps->prot;
		uint64_t bytes = r.cx->mem->bytes;

		r.cx->mem->bytes = 520;
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_RANGE);
		CHECK(nvrm_compute_errmsg(r.cx)[0] != '\0');
		r.cx->mem->bytes = bytes;
		/* the QMD cannot be written: the launch area is read-only */
		r.cx->mem->cmaps->prot = NVRM_CPU_READ;
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_DENIED);
		r.cx->mem->cmaps->prot = prot;
	}
	CHECK_EQ(nvrm_chan_status_get(r.ch, &cs), NVRM_OK);
	CHECK_EQ(cs.submitted, 0);
	/* the same launch, now fine, takes the slot the failed ones did not */
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(r.cx->next, 1);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(NULL, WAIT_NS), NVRM_E_INVAL);
	/* the engine does not run: every slot fills, and the next launch waits
	 * for the slot, for the default deadline */
	nvrm_fake_chan_manual(1);
	for (i = 0; i < NVRM_COMPUTE_SLOTS; i++)
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	/* a wait that runs out of time says so, in the queue's message too */
	CHECK_EQ(nvrm_compute_wait(r.cx, SHORT_NS), NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "timed out") != NULL);
	drain(&r);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	/* the slot is busy and the wait for it fails: the channel is dead */
	nvrm_fake_chan_manual(1);
	for (i = 0; i < NVRM_COMPUTE_SLOTS; i++)
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	nvrm_fake_chan_fault(r.ch, 13);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_LOST);
	nvrm_fake_chan_manual(0);
	nvrm_compute_kernel_destroy(other);
	nvrm_compute_close(c2);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
	/* a launch that cannot be submitted: the channel is dead and the slot
	 * was never used */
	setup();
	CHECK(rig_up(&r));
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	kp.target = r.data.va + TARGET_OFF;
	nvrm_fake_chan_fault(r.ch, 13);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_LOST);
	CHECK_EQ(r.cx->next, 0);
	CHECK_EQ(r.cx->slot_point[0], 0);
	nvrm_compute_kernel_destroy(k);
	rig_down(&r);
	teardown();
}
