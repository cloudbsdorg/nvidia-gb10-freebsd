/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test_open_cases.h - 3 test cases: open, open_refused, kernel_refused of compute_test.  Included by compute_test.c, in order; not a file of its own.
 */

static void
test_open(void)
{
	nvrm_compute_info info = { 0 };
	nvrm_client_stats st = { .size = sizeof(st) };
	nvrm_compute *c = NULL;
	nvrm_client *cl;
	unsigned i;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_compute_open(cl, nvrm_device_get(ctx, 0), &c), NVRM_OK);
	CHECK(c != NULL);
	CHECK_STR(nvrm_compute_errmsg(c), "");
	CHECK_EQ(nvrm_compute_info_get(c, &info), NVRM_OK);
	CHECK_EQ(info.size, sizeof(info));
	CHECK_EQ(info.cls_compute, NVRM_FAKE_CLASS_COMPUTE);
	CHECK_EQ(info.subch, NVRM_SUBCH_COMPUTE);
	CHECK_EQ(info.qmd_major, 5);
	CHECK_EQ(info.qmd_minor, 0);
	CHECK_EQ(info.qmd_bytes, NVRM_QMD_BYTES);
	CHECK_EQ(info.slots, NVRM_COMPUTE_SLOTS);
	CHECK_EQ(info.cls_gpfifo, NVRM_FAKE_CLASS_GPFIFO);
	/* the README and nvrm_compute(3) say 8 slots of 4864 bytes */
	CHECK_EQ(info.slots, 8);
	CHECK_EQ(info.slot_bytes, 4864);
	CHECK_EQ(info.subch_class[NVRM_SUBCH_COMPUTE], NVRM_FAKE_CLASS_COMPUTE);
	CHECK(info.area_va != 0 && (info.area_va % NVRM_QMD_ALIGN) == 0);
	CHECK(info.sem_va != 0);
	/* the queue holds a channel, and a page-rounded launch area */
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_channels, 1);
	CHECK(st.live_reservations >= 1 && st.live_mem >= 1);
	/* status of the queue's channel */
	{
		nvrm_chan_status cs = { 0 };

		CHECK_EQ(nvrm_compute_status_get(c, &cs), NVRM_OK);
		CHECK_EQ(cs.state, NVRM_CHAN_ALIVE);
		CHECK_EQ(nvrm_compute_status_get(NULL, &cs), NVRM_E_INVAL);
	}
	nvrm_compute_close(c);
	nvrm_compute_close(NULL);
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, 0);
	CHECK_EQ(st.live_reservations, 0);
	CHECK_EQ(st.live_gpu_maps, 0);
	CHECK_EQ(st.live_cpu_maps, 0);
	CHECK_EQ(st.live_channels, 0);
	/* the same on every compute class the fake can be told to grant */
	for (i = 0; i < 2; i++) {
		uint32_t want = i == 0 ? NVRM_FAKE_CLASS_COMPUTE : CLASS_A;

		nvrm_fake_chan_compute_class(want);
		CHECK_EQ(nvrm_compute_open(cl, NULL, &c), NVRM_OK);
		CHECK_EQ(nvrm_compute_info_get(c, &info), NVRM_OK);
		CHECK_EQ(info.cls_compute, want);
		CHECK_EQ(c->cls, want);
		nvrm_compute_close(c);
	}
	/* the two are two classes */
	CHECK(CLASS_A != NVRM_FAKE_CLASS_COMPUTE);
	nvrm_fake_chan_compute_class(0);
	nvrm_client_close(cl);
	teardown();
}

/* The reservations with a limit that use the low window of a client up: more
 * than the window holds (it is a few MiB), so the rest go to the backend. */
enum { FILL_COUNT = 16, FILL_BYTES = 1 << 20 };
static uint64_t fill_va[FILL_COUNT];

static void
fill_low_window(nvrm_client *cl)
{
	nvrm_va_params vp = { .size = sizeof(vp), .bytes = FILL_BYTES,
	    .limit = 1ULL << 40 };
	unsigned i;

	for (i = 0; i < FILL_COUNT; i++)
		CHECK_EQ(nvrm_va_reserve(cl, &vp, &fill_va[i]), NVRM_OK);
}

static void
release_low_window(nvrm_client *cl)
{
	unsigned i;

	for (i = 0; i < FILL_COUNT; i++)
		CHECK_EQ(nvrm_va_release(cl, fill_va[i]), NVRM_OK);
}

static void
test_open_refused(void)
{
	nvrm_compute_info info = { 0 };
	nvrm_client_stats st = { .size = sizeof(st) };
	nvrm_compute *c = NULL;
	nvrm_client *cl;
	int rc;

	setup();
	cl = open_client();
	/* no client, no place for the queue */
	CHECK_EQ(nvrm_compute_open(NULL, NULL, &c), NVRM_E_INVAL);
	CHECK_EQ(nvrm_compute_open(cl, NULL, NULL), NVRM_E_INVAL);
	/* a compute class the library has no layout for */
	nvrm_fake_chan_compute_class(nvrm_cs_class_lowest() - 1);
	CHECK_EQ(nvrm_compute_open(cl, NULL, &c), NVRM_E_NOTSUP);
	CHECK(c == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "not implemented") != NULL);
	nvrm_fake_chan_compute_class(nvrm_cs_class_highest() + 0x100);
	CHECK_EQ(nvrm_compute_open(cl, NULL, &c), NVRM_E_NOTSUP);
	CHECK(c == NULL);
	nvrm_fake_chan_compute_class(0);
	/* no memory for the queue */
	calloc_calls = 0;
	calloc_fail_at = 1;
	CHECK_EQ(nvrm_compute_open(cl, NULL, &c), NVRM_E_NOMEM);
	calloc_fail_at = 0;
	CHECK(c == NULL);
	/* the channel is refused: the reason is the channel's */
	setenv("NVRM_FAKE_FAIL", "chancreate", 1);
	CHECK(nvrm_compute_open(cl, NULL, &c) != NVRM_OK);
	unsetenv("NVRM_FAKE_FAIL");
	CHECK(strstr(nvrm_client_errmsg(cl), "channel create failed") != NULL);
	/* every memory step of the open failing, whichever object it is the
	 * one of (the channel's own or the launch area's), leaves nothing
	 * behind; the launch area's steps are the last ones of each kind */
	{
		static const int ops[] = { NVRM_FAKE_OP_VA_RESERVE,
		    NVRM_FAKE_OP_ALLOC, NVRM_FAKE_OP_MAP_GPU,
		    NVRM_FAKE_OP_MAP_CPU };
		unsigned i, n, failed = 0;

		for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
			for (n = 1; n <= 8; n++) {
				nvrm_fake_mem_fail(ops[i], n);
				rc = nvrm_compute_open(cl, NULL, &c);
				nvrm_fake_mem_fail_clear();
				if (rc == NVRM_OK) {
					nvrm_compute_close(c);
					c = NULL;
					continue;
				}
				failed++;
				CHECK(c == NULL);
				CHECK(nvrm_client_errmsg(cl)[0] != '\0');
				CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
				CHECK_EQ(st.live_mem, 0);
				CHECK_EQ(st.live_reservations, 0);
				CHECK_EQ(st.live_gpu_maps, 0);
				CHECK_EQ(st.live_cpu_maps, 0);
				CHECK_EQ(st.live_channels, 0);
			}
		}
		CHECK(failed >= 8);
	}
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, 0);
	CHECK_EQ(st.live_reservations, 0);
	CHECK_EQ(st.live_gpu_maps, 0);
	CHECK_EQ(st.live_cpu_maps, 0);
	CHECK_EQ(st.live_channels, 0);
	/* an area the RM placed in the windows is refused, with the way out:
	 * the low window of the client is full first (the area is placed in it
	 * at an address of the library's choosing, which the RM keeps) */
	fill_low_window(cl);
	nvrm_fake_mem_va_place(0xfeffd000ULL);
	CHECK_EQ(nvrm_compute_open(cl, NULL, &c), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "windows") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "open the queue again") != NULL);
	nvrm_fake_mem_va_place(0);
	release_low_window(cl);
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, 0);
	CHECK_EQ(st.live_reservations, 0);
	CHECK_EQ(st.live_channels, 0);
	/* the info call's own refusals */
	CHECK_EQ(nvrm_compute_open(cl, NULL, &c), NVRM_OK);
	CHECK_EQ(nvrm_compute_info_get(NULL, &info), NVRM_E_INVAL);
	CHECK_EQ(nvrm_compute_info_get(c, NULL), NVRM_E_INVAL);
	info.size = 5;
	CHECK_EQ(nvrm_compute_info_get(c, &info), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "nvrm_compute_info.size") != NULL);
	CHECK_STR(nvrm_compute_errmsg(NULL), "");
	nvrm_compute_close(c);
	nvrm_client_close(cl);
	teardown();
}

/* ---- kernels and launches --------------------------------------------------- */

static void
test_kernel_refused(void)
{
	nvrm_compute_kernel_params p;
	nvrm_compute_kernel *k = NULL;
	nvrm_compute *c = NULL;
	nvrm_client *cl;
	nvrm_client_stats st0 = { .size = sizeof(st0) }, st = { .size = sizeof(st) };
	unsigned i;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_compute_open(cl, NULL, &c), NVRM_OK);
	CHECK_EQ(nvrm_client_stats_get(cl, &st0), NVRM_OK);
	p = kernel_params();
	CHECK_EQ(nvrm_compute_kernel_create(NULL, &p, &k), NVRM_E_INVAL);
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_compute_kernel_create(c, NULL, &k), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(c), "needs its code") != NULL);
	p.code = NULL;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_INVAL);
	p = kernel_params();
	p.code_bytes = 0;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_INVAL);
	p = kernel_params();
	CHECK_EQ(nvrm_compute_kernel_create_in(c, 99, &p, &k), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(c), "kind 99") != NULL);
	p.gprs = 0;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(c), "gprs") != NULL);
	p.gprs = 256;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_RANGE);
	p = kernel_params();
	p.shared_bytes = NVRM_COMPUTE_MAX_SMEM + 1;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(c), "shared_bytes") != NULL);
	p = kernel_params();
	p.local_bytes = NVRM_COMPUTE_MAX_LMEM + 1;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(c), "local_bytes") != NULL);
	p = kernel_params();
	p.param_bytes = NVRM_COMPUTE_PARAM_MAX + 1;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(c), "param_bytes") != NULL);
	p = kernel_params();
	p.code_bytes = NVRM_COMPUTE_CODE_MAX + 1;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(c), "the most is") != NULL);
	CHECK(k == NULL);
	/* no memory for the kernel */
	p = kernel_params();
	calloc_calls = 0;
	calloc_fail_at = 1;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_NOMEM);
	calloc_fail_at = 0;
	/* each step of placing the code failing: nothing is left, the reason
	 * stays; the write failure is the video memory's (a device write) */
	{
		static const int ops[] = { NVRM_FAKE_OP_VA_RESERVE,
		    NVRM_FAKE_OP_ALLOC, NVRM_FAKE_OP_MAP_GPU,
		    NVRM_FAKE_OP_MAP_CPU };

		for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
			nvrm_fake_mem_fail(ops[i], 1);
			CHECK(nvrm_compute_kernel_create_in(c, NVRM_MEM_SYSMEM,
			    &p, &k) != NVRM_OK);
			nvrm_fake_mem_fail_clear();
			CHECK(k == NULL);
			CHECK(nvrm_compute_errmsg(c)[0] != '\0');
		}
	}
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem);
	CHECK_EQ(st.live_reservations, st0.live_reservations);
	CHECK_EQ(st.live_gpu_maps, st0.live_gpu_maps);
	CHECK_EQ(st.live_cpu_maps, st0.live_cpu_maps);
	/* code the RM placed so that it runs into the windows is refused */
	{
		static uint8_t big[0x20000];

		p.code = big;
		p.code_bytes = sizeof(big);
		nvrm_fake_mem_va_place(0xfeff0000ULL);
		CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_RANGE);
		p = kernel_params();
	}
	CHECK(k == NULL);
	CHECK(strstr(nvrm_compute_errmsg(c), "create the kernel again") != NULL);
	nvrm_fake_mem_va_place(0);
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem);
	CHECK_EQ(st.live_reservations, st0.live_reservations);
	/* a kernel without a name has an empty name */
	p.name = NULL;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_OK);
	CHECK_STR(k->name, "");
	CHECK(nvrm_compute_kernel_code_va(k) != 0);
	CHECK_EQ(nvrm_compute_kernel_code_va(NULL), 0);
	nvrm_compute_kernel_destroy(k);
	nvrm_compute_kernel_destroy(NULL);
	nvrm_compute_close(c);
	nvrm_client_close(cl);
	teardown();
}
