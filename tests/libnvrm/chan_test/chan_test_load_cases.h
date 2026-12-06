/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_load_cases.h - 5 test cases: load_entry_failures, faults, wait_rules, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

static void
test_load_entry_failures(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_gp_entry e;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 1);
	e = buf_entry(&pb, 0, 0);
	fail_calloc_at(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	fail_calloc_at(0);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	CHECK_EQ(st.submitted, 1);
	CHECK_EQ(st.completed, 0);
	CHECK_EQ(st.gp_get, 0);
	nvrm_fake_chan_manual(1);
	fail_calloc_at(1);
	CHECK_EQ(nvrm_fake_chan_step(ch, 2), NVRM_E_NOMEM);
	fail_calloc_at(0);
	CHECK_EQ(nvrm_fake_chan_step(ch, 2), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	nvrm_fake_chan_manual(0);

	saved = cl->ops;
	co = nvrm_fake_chan_ops;
	co.create = miswired_create;
	be = *saved;
	be.chan = &co;
	cl->ops = &be;
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	check_dead(ch, NVRM_FAKE_CHAN_ERR_MMU);
	nvrm_chan_destroy(ch);
	cl->ops = saved;
	buf_release(cl, &pb);
	teardown(cl);
}

/* k: fetch and copy MMU faults kill only the channel that caused them. */
static void
test_faults(void)
{
	nvrm_gp_entry bad_e = { .va = 0x1000, .dwords = 1 };
	nvrm_gp_entry copy_e, survivor_e;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_submit_result survivor_r = { .size = sizeof(survivor_r) };
	nvrm_fake_chan_counts_t counts;
	test_buf copy_pb, survivor_pb, src, dst;
	nvrm_client *cl;
	nvrm_chan *bad, *copy, *survivor;
	uint64_t began, elapsed;
	unsigned space = 99;

	setup();
	cl = open_client();
	bad = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	copy = make_chan(cl, NVRM_ENG_COPY, 8);
	survivor = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &copy_pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &survivor_pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init_flags(cl, &dst, 4096, NVRM_MAP_READ_ONLY), NVRM_OK);
	make_nops(&survivor_pb, 1);
	survivor_e = buf_entry(&survivor_pb, 0, 0);
	(void)put_copy_frame(&copy_pb, 0, &(copy_frame){ .in = src.va,
	    .out = dst.va, .pitch_in = 64, .pitch_out = 64, .length = 64,
	    .lines = 1, .launch = LAUNCH_PIPELINED_PITCH });
	copy_e = (nvrm_gp_entry){ .va = copy_pb.va, .dwords = 11 };
	nvrm_fake_chan_manual(1);
	nvrm_chan_slice_ns = 50000000ULL;

	CHECK_EQ(nvrm_chan_submit(bad, &bad_e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(bad, 1), NVRM_OK);
	check_dead(bad, NVRM_FAKE_CHAN_ERR_MMU);
	began = monotime();
	CHECK_EQ(nvrm_chan_wait(bad, r.point, UINT64_MAX), NVRM_E_LOST);
	elapsed = monotime() - began;
	CHECK(elapsed < 2 * nvrm_chan_slice_ns);
	CHECK_EQ(nvrm_chan_wait(bad, 0, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_submit(bad, &bad_e, 1, NULL, &r), NVRM_E_LOST);
	CHECK_EQ(r.accepted, 0);
	CHECK(strstr(nvrm_client_errmsg(cl), "the channel is dead (error "
	    "notifier 31): destroy it and create a new channel") != NULL);
	CHECK_EQ(nvrm_chan_kick(bad), NVRM_E_LOST);
	CHECK_EQ(nvrm_chan_gp_space(bad, &space), NVRM_E_LOST);
	CHECK_EQ(space, 99);

	CHECK_EQ(nvrm_chan_submit(survivor, &survivor_e, 1, NULL,
	    &survivor_r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(survivor, 2), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(survivor, survivor_r.point, 0), NVRM_OK);

	CHECK_EQ(nvrm_chan_submit(copy, &copy_e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(copy, 1), NVRM_OK);
	check_dead(copy, NVRM_FAKE_CHAN_ERR_MMU);
	counts = nvrm_fake_chan_counts(copy);
	CHECK_EQ(counts.copies, 1);
	CHECK_EQ(counts.bytes_copied, 0);
	CHECK_EQ(nvrm_chan_wait(copy, r.point, 0), NVRM_E_LOST);
	CHECK_EQ(nvrm_fake_chan_step(copy, 2), NVRM_OK);

	CHECK_EQ(nvrm_chan_submit(survivor, &survivor_e, 1, NULL,
	    &survivor_r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(survivor, 2), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(survivor, survivor_r.point, 0), NVRM_OK);
	nvrm_fake_chan_fault(survivor, 77);
	check_dead(survivor, 77);
	nvrm_fake_chan_fault(survivor, 88);
	check_dead(survivor, 77);

	nvrm_chan_destroy(bad);
	nvrm_chan_destroy(copy);
	nvrm_chan_destroy(survivor);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &survivor_pb);
	buf_release(cl, &copy_pb);
	teardown(cl);
}

/* l: completed, impossible, pending and zero-point waits are distinct. */
static void
test_wait_rules(void)
{
	nvrm_gp_entry e;
	nvrm_submit_result r = { .size = sizeof(r) };
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 1);
	e = buf_entry(&pb, 0, 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_wait(ch, 0, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, 0, UINT64_MAX - 1), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, 1, 0), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "exceeds submitted") != NULL);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_client_errmsg(cl), "progress point") != NULL);
	drain(ch, 2);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, UINT64_MAX), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point + 1, 0), NVRM_E_INVAL);
	nvrm_fake_chan_fault(ch, NVRM_FAKE_CHAN_ERR_MMU);
	CHECK_EQ(nvrm_chan_wait(ch, r.point + 5, 0), NVRM_E_LOST);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/*
 * The child of the deadline test: it opens a client of its own (a forked
 * child may not use the client's of its parent: the owner is the process
 * that opened it), submits, and waits for a GPU that never answers.  It
 * returns 0 when the wait stopped at its deadline and said what it waited
 * for.
 */
static int
wait_deadline_child(void)
{
	nvrm_gp_entry e;
	nvrm_submit_opts o = { .size = sizeof(o) };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_info info = { .size = sizeof(info) };
	nvrm_client *cl;
	nvrm_chan *ch;
	test_buf pb;
	const char *msg;
	uint64_t began, took;
	char want[64];
	int rc;

	nvrm_fake_chan_manual(1);
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	if (buf_init(cl, &pb, 4096) != NVRM_OK)
		return (1);
	make_nops(&pb, 1);
	e = buf_entry(&pb, 0, 0);
	if (nvrm_chan_submit(ch, &e, 1, &o, &r) != NVRM_OK)
		return (1);
	if (nvrm_chan_info_get(ch, &info) != NVRM_OK)
		return (1);
	began = monotime();
	rc = nvrm_chan_wait(ch, r.point, 0);
	took = monotime() - began;
	if (rc != NVRM_E_TIMEOUT)
		return (1);
	/* the wait stopped at the deadline, and not a moment sooner or
	 * later: a wait that names no timeout takes the library's default */
	if (took < nvrm_chan_wait_default_ns / 2 ||
	    took > nvrm_chan_wait_default_ns * 4)
		return (1);
	/* the message says what it waited for: the semaphore's address, the
	 * point it was waiting for, and the ring's two ends */
	msg = nvrm_client_errmsg(cl);
	if (msg == NULL || strstr(msg, "semaphore") == NULL ||
	    strstr(msg, "put is") == NULL || strstr(msg, "get is") == NULL)
		return (1);
	snprintf(want, sizeof(want), "0x%jx", (uintmax_t)info.sem_va);
	if (strstr(msg, want) == NULL)
		return (1);
	snprintf(want, sizeof(want), "progress point %ju:", (uintmax_t)r.point);
	if (strstr(msg, want) == NULL)
		return (1);
	return (0);
}

/*
 * A fake GPU that never releases: the wait must stop at its deadline and
 * say what it waited for.  The wait runs in a child process under a
 * timeout, so that a wait that never stops fails the test instead of
 * hanging the suite.
 */
static void
test_wait_default_deadline(void)
{
	pid_t pid;
	int status;
	unsigned i;
	int stopped = 0;

	setup();
	pid = fork();
	CHECK(pid >= 0);
	if (pid == 0)
		_exit(wait_deadline_child());
	/* the child must stop: it waits at most a minute */
	for (i = 0; i < 600; i++) {
		if (waitpid(pid, &status, WNOHANG) == pid) {
			stopped = 1;
			break;
		}
		usleep(100000);
	}
	if (!stopped) {
		(void)kill(pid, SIGKILL);
		(void)waitpid(pid, &status, 0);
	}
	CHECK(stopped);
	if (stopped) {
		CHECK(WIFEXITED(status));
		CHECK_EQ(WEXITSTATUS(status), 0);
	}
	teardown(NULL);
}

static void
check_copy_results(const test_buf *src, const test_buf *dst)
{
	static uint8_t expected[64 * KIB], back[64 * KIB];
	const uint8_t *s = src->cpu;
	unsigned line;

	CHECK_EQ(nvrm_mem_read(dst->mem, 0, back, sizeof(back)), NVRM_OK);
	CHECK(memcmp(back, s, sizeof(back)) == 0);
	for (line = 0; line < 16; line++)
		memcpy(expected + line * 4096, s + 128 * KIB + line * 8192,
		    4096);
	CHECK_EQ(nvrm_mem_read(dst->mem, 128 * KIB, back, sizeof(back)),
	    NVRM_OK);
	CHECK(memcmp(back, expected, sizeof(back)) == 0);
}

/* j: the copy class handles linear and pitched transfers of 64 KiB each. */
static void
test_copy(void)
{
	nvrm_gp_entry e[2];
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_params p = { .engines = NVRM_ENG_3D | NVRM_ENG_COPY,
	    .entries = 8 };
	nvrm_chan_info info = { .size = sizeof(info) };
	nvrm_fake_chan_counts_t counts;
	test_buf src, dst, pb;
	nvrm_client *cl;
	nvrm_chan *ch, *graphics, *refused = NULL;
	uint8_t *s;
	unsigned i, line, pos;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COPY, 8);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.runlist, NVRM_RUNLIST_COPY);
	CHECK_EQ(info.subch_class[4], NVRM_FAKE_CLASS_COPY);
	CHECK_EQ(buf_init(cl, &src, 256 * KIB), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 256 * KIB), NVRM_OK);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	s = src.cpu;
	for (i = 0; i < 64 * KIB; i++)
		s[i] = (uint8_t)(i * 13 + 7);
	for (line = 0; line < 16; line++)
		for (i = 0; i < 4096; i++)
			s[128 * KIB + line * 8192 + i] =
			    (uint8_t)(line * 29 + i * 3);
	pos = put_copy_frame(&pb, 0, &(copy_frame){ .in = src.va,
	    .out = dst.va, .pitch_in = 64 * KIB, .pitch_out = 64 * KIB,
	    .length = 64 * KIB, .lines = 1,
	    .launch = LAUNCH_PIPELINED_PITCH });
	pos = put_copy_frame(&pb, pos, &(copy_frame){
	    .in = src.va + 128 * KIB, .out = dst.va + 128 * KIB,
	    .pitch_in = 8192, .pitch_out = 4096, .length = 4096, .lines = 16,
	    .launch = LAUNCH_PIPELINED_PITCH | NVRM_FAKE_COPY_LAUNCH_MULTI_LINE });
	CHECK_EQ(pos, 22);
	e[0] = (nvrm_gp_entry){ .va = pb.va, .dwords = 11 };
	e[1] = (nvrm_gp_entry){ .va = pb.va + 11 * 4, .dwords = 11 };
	CHECK_EQ(nvrm_chan_submit(ch, e, 2, NULL, &r), NVRM_OK);
	CHECK_EQ(r.accepted, 2);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.copies, 2);
	CHECK_EQ(counts.bytes_copied, 128 * KIB);
	CHECK_EQ(counts.entries, 3);
	check_copy_results(&src, &dst);

	graphics = make_chan(cl, NVRM_ENG_3D | NVRM_ENG_COPY, 8);
	CHECK_EQ(nvrm_chan_info_get(graphics, &info), NVRM_OK);
	CHECK_EQ(info.runlist, NVRM_RUNLIST_GRAPHICS);
	CHECK_EQ(info.subch_class[4], NVRM_FAKE_CLASS_COPY);
	nvrm_fake_chan_ops.copy_on_graphics = 0;
	CHECK_EQ(nvrm_chan_create(cl, &p, &refused), NVRM_E_NOTSUP);
	CHECK(refused == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "copy class") != NULL);
	nvrm_fake_chan_ops.copy_on_graphics = 1;
	nvrm_chan_destroy(graphics);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	teardown(cl);
}
