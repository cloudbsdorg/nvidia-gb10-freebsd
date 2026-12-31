/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test_queue_cases.h - 3 test cases: queue_occupancy, param_sizes, max_params of compute_test.  Included by compute_test.c, in order; not a file of its own.
 */

static uint32_t
queue_target_config(const char *profile)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
	nvrm_compute_launch_result lr = { 0 };
	uint32_t cfg = 0;
	kparams kp;
	rig r;

	setenv("NVRM_FAKE_PROFILE", profile, 1);
	setup_keep_profile();
	CHECK(rig_up(&r));
	if (force_blocks != 0)
		r.cl->max_blocks_per_mp = force_blocks;
	p.shared_bytes = 2560;
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	lp.block[0] = 128;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(nvrm_compute_info_get(r.cx, &(nvrm_compute_info){ 0 }), NVRM_OK);
	(void)lr;
	CHECK_EQ(nvrm_mem_read(r.cx->mem, 0, qmd, NVRM_QMD_BYTES), NVRM_OK);
	cfg = (uint32_t)qget(qmd, NVRM_QMD_F_TARGET_SM_CONFIG);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	rig_down(&r);
	teardown();
	return (cfg);
}

static void
test_queue_occupancy(void)
{
	/* a device that reports more than the hardware holds is held to 64
	 * warps and 32 blocks: 1000 of each is the 64-warp result */
	{
		nvrm_fake_inject_value(NVRM_P_MAX_WARPS_PER_MP, 1000);
		CHECK_EQ(queue_target_config("discrete"), 17);
		force_blocks = 1000;
		CHECK_EQ(queue_target_config("discrete"), 17);
		force_blocks = 0;
		nvrm_fake_inject_clear();
	}
	CHECK_EQ(queue_target_config("gb100"), 17);
	CHECK_EQ(queue_target_config("discrete"), 9);
}

/* The structures of the kernel and the launch carry their size. */
static void
test_param_sizes(void)
{
	/* CPD-OFF -- the rig set-up every launch test repeats, kept inline so each test reads alone */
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
	/* CPD-ON */
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st0), NVRM_OK);
	/* a size that is neither 0 nor this version's is refused, and the
	 * boundaries (one less, one more) are refused too */
	p.size = sizeof(p) - 1;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "nvrm_compute_kernel_params.size") != NULL);
	p.size = sizeof(p) + 1;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_E_INVAL);
	p.size = sizeof(p);
	p.reserved = 1;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "reserved") != NULL);
	p.reserved = 0;
	CHECK(k == NULL);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	lp.size = sizeof(lp) - 1;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "nvrm_compute_launch_params.size") != NULL);
	lp.size = sizeof(lp) + 1;
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_E_INVAL);
	lp.size = sizeof(lp);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	/* the refusals made nothing */
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem);
	rig_down(&r);
	teardown();
}

/* The largest parameter buffer fits the constant buffer of a slot, to the
 * byte, and one byte more is refused: nothing is written past a slot. */
static void
test_max_params(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	static uint8_t big[NVRM_COMPUTE_PARAM_MAX + 1];
	rig r;

	setup();
	CHECK(rig_up(&r));
	memset(big, 0x5c, sizeof(big));
	p.param_bytes = NVRM_COMPUTE_PARAM_MAX;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	memset(&lp, 0, sizeof(lp));
	lp.grid[0] = lp.grid[1] = lp.grid[2] = 1;
	lp.block[0] = lp.block[1] = lp.block[2] = 1;
	lp.params = big;
	lp.param_bytes = NVRM_COMPUTE_PARAM_MAX;
	/* the probe's kernel reads its target and value from the first 12
	 * bytes; the rest of the buffer is the 0x5c pattern, and slot 1 holds
	 * a guard pattern the launch of slot 0 must leave alone */
	{
		kparams kp = { .target = r.data.va + TARGET_OFF,
		    .value = PAYLOAD };
		uint8_t guard[64], after[64];
		nvrm_compute_info ci = { 0 };

		memcpy(big, &kp, sizeof(kp));
		CHECK_EQ(nvrm_compute_info_get(r.cx, &ci), NVRM_OK);
		memset(guard, 0xa7, sizeof(guard));
		CHECK_EQ(nvrm_mem_write(r.cx->mem, ci.slot_bytes, guard,
		    sizeof(guard)), NVRM_OK);
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		CHECK_EQ(data_word(&r), PAYLOAD);
		CHECK_EQ(nvrm_mem_read(r.cx->mem, ci.slot_bytes, after,
		    sizeof(after)), NVRM_OK);
		CHECK(memcmp(guard, after, sizeof(guard)) == 0);
	}
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	p.param_bytes = NVRM_COMPUTE_PARAM_MAX + 1;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_E_RANGE);
	rig_down(&r);
	teardown();
}

#include "compute_test_rows.h"
#include "compute_test_lmem_cases.h"

#define LIST(X, N)							\
	X("launch", test_compute_rows)					\
	X("qmd", test_qmd_golden)					\
	X("qmd", test_qmd_fields)					\
	X("qmd", test_qmd_smem)						\
	X("qmd", test_wire)						\
	X("validate", test_bad_text)					\
	X("validate", test_validate_boundaries)				\
	X("validate", test_qmd_refusals)				\
	X("queue", test_open)						\
	X("queue", test_open_refused)					\
	X("launch", test_kernel_refused)				\
	X("launch", test_launch)					\
	X("launch", test_launch_class)					\
	X("launch", test_launch_moddata)				\
	X("launch", test_kernel_const_layout)				\
	X("launch", test_dead_message)					\
	X("launch", test_launch_refused)				\
	X("launch", test_errmsg_under_lock)			\
	X("qmd", test_qmd_fits)					\
	X("launch", test_launch_desc)					\
	X("launch", test_icache)					\
	X("launch", test_foreign_kernel_option)			\
	X("launch", test_high_addresses)			\
	X("launch", test_launch_area_above_limit)		\
	X("launch", test_close_inflight)				\
	X("launch", test_close_unfinished)				\
	X("launch", test_close_dead)					\
	X("qmd", test_qmd_occupancy)					\
	X("qmd", test_queue_occupancy)				\
	X("launch", test_param_sizes)					\
	X("launch", test_max_params)					\
	X("fake", test_fake_engine)					\
	X("fake", test_fake_sequence)					\
	X("fake", test_fake_program)					\
	X("lmem", test_lmem_size)					\
	X("lmem", test_lmem_qmd_fields)				\
	X("lmem", test_lmem_area)					\
	X("lmem", test_lmem_fault)					\
	X("lmem", test_lmem_bounds)					\
	X("lmem", test_lmem_profiles)					\
	X("lmem", test_lmem_window_placement)			\
	X("lmem", test_lmem_two_queues)				\
	X("lmem", test_lmem_grow_when_full)			\
	X("lmem", test_lmem_math_library_kernels)		\
	X("lmem", test_lmem_soc_and_size_bits)			\
	X("lmem", test_lmem_stack_bytes)				\
	X("lmem", test_lmem_size_overflow)			\
	X("lmem", test_lmem_ensure_refusals)			\
	X("lmem", test_lmem_launch_size_layout)		\
	X("lmem", test_lmem_grow_timeout)			\
	X("lmem", test_lmem_engine_without_numbers)					\
	X("fake", test_fake_unbound)

T_TABLE(tests, LIST);

int
main(void)
{
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("compute_test"));
}
