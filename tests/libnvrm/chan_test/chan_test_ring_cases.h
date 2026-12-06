/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_ring_cases.h - 6 test cases: ring_read_only, semaphore_sanity, set_object_grant, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

/* Copy 64 bytes of src into dst_va on a fresh copy channel; the GPU may not
 * write the ring or the release segments. */
static void
expect_copy_refused(nvrm_client *cl, uint64_t (*where)(const nvrm_chan *))
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_chan_counts_t counts;
	uint32_t before[40], after[40];
	test_buf pb, src;
	nvrm_gp_entry e;
	nvrm_chan *ch;

	ch = make_chan(cl, NVRM_ENG_COPY, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	memset(src.cpu, 0xa5, 64);
	(void)put_copy_frame(&pb, 0, &(copy_frame){ .in = src.va,
	    .out = where(ch), .pitch_in = 64, .pitch_out = 64, .length = 64,
	    .lines = 1, .launch = LAUNCH_PIPELINED_PITCH });
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = 11 };
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	memcpy(before, (char *)ch->cpu + NVRM_CHAN_RING_OFF(ch->entries),
	    sizeof(before));
	memcpy(before + 16, (char *)ch->cpu + NVRM_CHAN_SEG_OFF(ch->entries,
	    0), 8 * sizeof(uint32_t));
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	check_dead(ch, NVRM_FAKE_CHAN_ERR_MMU);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.copies, 1);
	CHECK_EQ(counts.bytes_copied, 0);
	memcpy(after, (char *)ch->cpu + NVRM_CHAN_RING_OFF(ch->entries),
	    sizeof(after));
	memcpy(after + 16, (char *)ch->cpu + NVRM_CHAN_SEG_OFF(ch->entries,
	    0), 8 * sizeof(uint32_t));
	CHECK(memcmp(before, after, sizeof(before)) == 0);
	nvrm_chan_destroy(ch);
	buf_release(cl, &src);
	buf_release(cl, &pb);
}

static uint64_t
ring_where(const nvrm_chan *ch)
{
	return (ch->ring_va + NVRM_CHAN_RING_OFF(ch->entries));
}

static uint64_t
release_where(const nvrm_chan *ch)
{
	return (ch->ring_va + NVRM_CHAN_SEG_OFF(ch->entries, 0));
}

static void
test_ring_read_only(void)
{
	nvrm_client *cl;

	setup();
	cl = open_client();
	expect_copy_refused(cl, ring_where);
	expect_copy_refused(cl, release_where);
	teardown(cl);
}

/* Run the host release of value to the channel's semaphore, one entry only
 * (the core's own release has not run), and look at the channel. */
static void
expect_sem_corruption(nvrm_client *cl, uint64_t value, uint64_t first)
{
	nvrm_chan_info info = { .size = sizeof(info) };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	test_buf pb;
	nvrm_gp_entry e;
	nvrm_chan *ch;

	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	(void)put_sem_frame(&pb, 0, info.sem_va, value,
	    NVRM_SEM_RELEASE | NVRM_SEM_PAYLOAD_64);
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = 6 };
	nvrm_fake_chan_manual(1);
	if (first != 0) {
		CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
		drain(ch, 4);
		CHECK_EQ(nvrm_chan_wait(ch, first, 0), NVRM_OK);
	}
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_DEAD);
	CHECK_EQ(st.error, NVRM_CHAN_ERR_SEMAPHORE);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_E_LOST);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 2000000000ULL), NVRM_E_LOST);
	CHECK_EQ(nvrm_chan_wait(ch, first, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
}

/* The semaphore is GPU-writable: a value no submission can have produced
 * kills the channel and never counts as progress. */
static void
test_semaphore_sanity(void)
{
	nvrm_client *cl;

	setup();
	cl = open_client();
	expect_sem_corruption(cl, UINT64_MAX, 0);	/* above submitted */
	expect_sem_corruption(cl, 0, 1);		/* below completed */
	teardown(cl);
}

/* SET_OBJECT binds only the class granted on its subchannel. */
static void
test_set_object_grant(void)
{
	nvrm_chan_info info = { .size = sizeof(info) };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_chan_counts_t counts;
	uint8_t back[64];
	test_buf pb, src, dst;
	nvrm_gp_entry e;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned pos;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	memset(src.cpu, 0x5a, 64);
	put_inc(&pb, 0, 4, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, 1, NVRM_FAKE_CLASS_COPY);
	pos = put_copy_frame(&pb, 2, &(copy_frame){ .in = src.va,
	    .out = dst.va, .pitch_in = 64, .pitch_out = 64, .length = 64,
	    .lines = 1, .launch = LAUNCH_PIPELINED_PITCH });
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = pos };
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	check_dead(ch, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.copies, 0);
	CHECK_EQ(counts.bytes_copied, 0);
	CHECK_EQ(nvrm_mem_read(dst.mem, 0, back, sizeof(back)), NVRM_OK);
	CHECK_EQ(back[0], 0);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.subch_class[4], 0);
	CHECK_EQ(info.subch_class[1], NVRM_FAKE_CLASS_COMPUTE);
	nvrm_chan_destroy(ch);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	teardown(cl);
}

/* A backend that refuses to destroy its channel keeps the ring memory and VA
 * held: the failure is counted, and the client's close frees them. */
static void
test_destroy_failure(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_client_stats before, after;
	nvrm_fake_mem_stats bs;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t ring_va, again = 0;

	setup();
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	ring_va = ch->ring_va;
	before = client_stats(cl);
	destroy_fails = 1;
	nvrm_chan_destroy(ch);
	CHECK_EQ(destroy_calls, 1);
	CHECK(strstr(nvrm_client_errmsg(cl), "injected destroy failure") !=
	    NULL);
	after = client_stats(cl);
	CHECK_EQ(after.failed_releases, before.failed_releases + 1);
	/* The channel is still live on the device: it stays counted. */
	CHECK_EQ(after.live_channels, before.live_channels);
	CHECK_EQ(after.live_mem, before.live_mem);
	CHECK_EQ(after.live_reservations, before.live_reservations);
	CHECK_EQ(after.live_gpu_maps, before.live_gpu_maps);
	CHECK_EQ(after.live_cpu_maps, before.live_cpu_maps);
	CHECK_EQ(nvrm_va_reserve(cl, &(nvrm_va_params){
	    .bytes = NVRM_CHAN_BYTES(8) }, &again), NVRM_OK);
	CHECK(again != ring_va);
	CHECK_EQ(nvrm_va_release(cl, again), NVRM_OK);
	destroy_fails = 0;
	CHECK_EQ(forget_calls, 0);
	CHECK_EQ(quiesce_calls, 0);
	nvrm_client_close(cl);
	CHECK_EQ(quiesce_calls, 1);
	CHECK_EQ(forget_calls, 1);
	CHECK_EQ(destroy_calls, 1);
	nvrm_fake_mem_stats_get(&bs);
	CHECK_EQ(bs.objects, 0);
	CHECK_EQ(bs.reservations, 0);
	teardown(NULL);
}

/* A refused destroy while the engine still runs.  Another channel waits on
 * an acquire, so the fake scans every channel: the refused one must still be
 * readable (its core record lives until the client closes), and the close
 * forgets it before the memory goes. */
static void
test_refused_destroy_running(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_gp_entry e, ea;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_mem_stats bs;
	test_buf pb, pba, sem;
	nvrm_client *cl;
	nvrm_chan *ch, *other;
	uint32_t value = 9;

	setup();
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	other = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &pba, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &sem, 4096), NVRM_OK);
	make_nops(&pb, 1);
	e = buf_entry(&pb, 0, 0);
	(void)put_sem_frame(&pba, 0, sem.va, 7, NVRM_SEM_ACQ_CIRC_GEQ);
	ea = (nvrm_gp_entry){ .va = pba.va, .dwords = 6 };
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	destroy_fails = 1;
	nvrm_chan_destroy(ch);
	CHECK_EQ(destroy_calls, 1);
	destroy_fails = 0;
	nvrm_fake_chan_manual(0);
	CHECK_EQ(nvrm_chan_submit(other, &ea, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(other, r.point, 0), NVRM_E_TIMEOUT);
	CHECK_EQ(nvrm_mem_write(sem.mem, 0, &value, sizeof(value)), NVRM_OK);
	CHECK_EQ(nvrm_chan_submit(other, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(other, r.point, UINT64_MAX), NVRM_OK);
	nvrm_chan_destroy(other);
	buf_release(cl, &sem);
	buf_release(cl, &pba);
	buf_release(cl, &pb);
	CHECK_EQ(forget_calls, 0);
	CHECK_EQ(quiesce_calls, 0);
	nvrm_client_close(cl);
	CHECK_EQ(quiesce_calls, 1);
	CHECK_EQ(forget_calls, 1);
	CHECK_EQ(destroy_calls, 2);
	nvrm_fake_mem_stats_get(&bs);
	CHECK_EQ(bs.objects, 0);
	CHECK_EQ(bs.reservations, 0);
	teardown(NULL);
}

/* What the fake backend held when the client closed, and what it holds
 * after the client closed: the ring of a channel the device refused to stop
 * must stay mapped and readable until then. */
static unsigned close_objects, close_reservations, close_maps;
static unsigned close_objects_after, close_reservations_after;
static unsigned close_maps_after;
static uint64_t close_failed;
static int close_ring_readable;
static nvrm_client *close_client;
static uint64_t close_ring_va;

static void
watch_client_close(nvrm_bclient *bc)
{
	nvrm_fake_mem_stats bs;
	uint32_t word = 0;

	nvrm_fake_mem_stats_get(&bs);
	close_objects = bs.objects;
	close_reservations = bs.reservations;
	close_maps = bs.gpu_maps;
	close_failed = close_client->st.failed_releases;
	close_ring_readable = (nvrm_fake_gpu_access(close_client, close_ring_va,
	    &word, sizeof(word), 0) == 0);
	/* The backend calls the deferred channel's records got, as they
	 * were when the backend client closed. */
	close_mem_free = count_mem_free;
	close_unmap_gpu = count_unmap_gpu;
	close_unmap_cpu = count_unmap_cpu;
	close_va_release = count_va_release;
	nvrm_fake_mem_ops.client_close(bc);
	nvrm_fake_mem_stats_get(&bs);
	close_objects_after = bs.objects;
	close_reservations_after = bs.reservations;
	close_maps_after = bs.gpu_maps;
}

/* A refused destroy whose channel the device stops at the close: the memory
 * is freed before the backend client closes, and nothing leaks. */
static void
test_quiesce_success_at_close(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_mem_ops mo = nvrm_fake_mem_ops;
	nvrm_client_stats before;
	nvrm_fake_mem_stats bs;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	close_client = cl;
	close_ring_va = ch->ring_va;
	mo.client_close = watch_client_close;
	cl->mops = &mo;
	destroy_fails = 1;
	nvrm_chan_destroy(ch);
	destroy_fails = 0;
	CHECK_EQ(destroy_calls, 1);
	CHECK_EQ(quiesce_calls, 0);
	CHECK_EQ(forget_calls, 0);
	before = client_stats(cl);
	CHECK_EQ(before.failed_releases, 1);
	nvrm_client_close(cl);
	CHECK_EQ(quiesce_calls, 1);
	CHECK_EQ(forget_calls, 1);
	CHECK_EQ(close_failed, 1);
	/* The memory was gone before the backend client closed. */
	CHECK_EQ(close_objects, 0);
	CHECK_EQ(close_reservations, 0);
	CHECK_EQ(close_maps, 0);
	nvrm_fake_mem_stats_get(&bs);
	CHECK_EQ(bs.objects, 0);
	CHECK_EQ(bs.reservations, 0);
	teardown(NULL);
}
