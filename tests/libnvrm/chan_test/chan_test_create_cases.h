/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_create_cases.h - 4 test cases: create_smoke, incomplete_waits, one_batch, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

typedef struct copy_frame {
	uint64_t	in;
	uint64_t	out;
	uint32_t	pitch_in;
	uint32_t	pitch_out;
	uint32_t	length;
	uint32_t	lines;
	uint32_t	launch;
} copy_frame;

static unsigned
put_copy_frame(test_buf *b, unsigned pos, const copy_frame *f)
{
	uint64_t in = f->in, out = f->out;
	uint32_t pitch_in = f->pitch_in, pitch_out = f->pitch_out;
	uint32_t length = f->length, lines = f->lines, launch = f->launch;

	put_inc(b, pos, 4, NVRM_FAKE_COPY_OFFSET_IN_UPPER, 4);
	put_word(b, pos + 1, (uint32_t)(in >> 32));
	put_word(b, pos + 2, (uint32_t)in);
	put_word(b, pos + 3, (uint32_t)(out >> 32));
	put_word(b, pos + 4, (uint32_t)out);
	put_inc(b, pos + 5, 4, NVRM_FAKE_COPY_PITCH_IN, 4);
	put_word(b, pos + 6, pitch_in);
	put_word(b, pos + 7, pitch_out);
	put_word(b, pos + 8, length);
	put_word(b, pos + 9, lines);
	put_word(b, pos + 10, nvrm_method_immd(4, NVRM_FAKE_COPY_LAUNCH_DMA,
	    launch));
	return (pos + 11);
}

static void
make_nops(test_buf *b, unsigned n)
{
	unsigned i;

	for (i = 0; i < n; i++)
		put_word(b, i * 4, nvrm_method_immd(0, NVRM_MTHD_NOP, 0));
}

static nvrm_gp_entry
buf_entry(const test_buf *b, unsigned element, uint32_t flags)
{
	nvrm_gp_entry e = { .va = b->va + element * 16, .dwords = 1,
	    .flags = flags };

	return (e);
}

/* A fresh client with an 8-entry compute channel, and a buffer of n nop
 * pushbuffer elements described by e. */
static nvrm_chan *
setup_nops(nvrm_client **cl, test_buf *pb, unsigned n, nvrm_gp_entry *e)
{
	nvrm_chan *ch;
	unsigned i;

	setup();
	*cl = open_client();
	ch = make_chan(*cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(*cl, pb, 4096), NVRM_OK);
	make_nops(pb, n);
	for (i = 0; i < n; i++)
		e[i] = buf_entry(pb, i, 0);
	return (ch);
}

typedef struct fake_action {
	nvrm_chan	*ch;
	unsigned	entries;
	uint32_t	fault_code;
	int		rc;
} fake_action;

static void *
fake_action_thread(void *arg)
{
	fake_action *a = arg;

	usleep(20000);
	if (a->fault_code != 0) {
		nvrm_fake_chan_fault(a->ch, a->fault_code);
		a->rc = NVRM_OK;
	} else {
		a->rc = nvrm_fake_chan_step(a->ch, a->entries);
	}
	return (NULL);
}

static void *
submit_thread(void *arg)
{
	submit_arg *a = arg;

	__atomic_store_n(&a->phase, 1, __ATOMIC_RELEASE);
	a->rc = nvrm_chan_submit(a->ch, a->e, a->n, a->o, &a->r);
	__atomic_store_n(&a->phase, 2, __ATOMIC_RELEASE);
	return (NULL);
}

static void
submit_start(pthread_t *tid, submit_arg *a)
{
	memset(&a->r, 0, sizeof(a->r));
	a->r.size = sizeof(a->r);
	a->phase = 0;
	a->rc = NVRM_E_BUSY;
	CHECK_EQ(pthread_create(tid, NULL, submit_thread, a), 0);
	while (__atomic_load_n(&a->phase, __ATOMIC_ACQUIRE) == 0)
		usleep(1000);
}

static void
submit_join(pthread_t tid, submit_arg *a)
{
	unsigned i;

	for (i = 0; i < 10000 &&
	    __atomic_load_n(&a->phase, __ATOMIC_ACQUIRE) != 2; i++)
		usleep(1000);
	CHECK_EQ(__atomic_load_n(&a->phase, __ATOMIC_ACQUIRE), 2);
	CHECK_EQ(pthread_join(tid, NULL), 0);
}

static unsigned
queue_len(nvrm_chan *ch)
{
	const nvrm_chan_waiter *it;
	unsigned n = 0;

	(void)pthread_mutex_lock(&ch->lock);
	for (it = ch->q_head; it != NULL; it = it->next)
		n++;
	(void)pthread_mutex_unlock(&ch->lock);
	return (n);
}

/* Wait until exactly want submitters stand in the channel queue. */
static void
wait_queued(nvrm_chan *ch, unsigned want)
{
	unsigned i;

	for (i = 0; i < 10000; i++) {
		if (queue_len(ch) == want)
			return;
		usleep(1000);
	}
	CHECK_EQ(queue_len(ch), want);
}

/* Step the fake channel, wait for the submitter to reach phase 2, and
 * return the time that took. */
static uint64_t
step_and_wait(nvrm_chan *ch, unsigned steps, unsigned polls,
    const submit_arg *a)
{
	uint64_t began;
	unsigned i;

	began = monotime();
	CHECK_EQ(nvrm_fake_chan_step(ch, steps), NVRM_OK);
	for (i = 0; i < polls && a->phase != 2; i++)
		usleep(1000);
	return (monotime() - began);
}

static void
drain(nvrm_chan *ch, unsigned entries)
{
	unsigned i;

	for (i = 0; i < entries * 3 + 4; i++)
		(void)nvrm_fake_chan_step(ch, 1);
}

static void
test_create_smoke(void)
{
	nvrm_chan_info info = { .size = sizeof(info) };
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.entries, 8);
	CHECK_EQ(info.runlist, NVRM_RUNLIST_GRAPHICS);
	CHECK_EQ(info.cls_gpfifo, NVRM_FAKE_CLASS_GPFIFO);
	CHECK_EQ(info.subch_class[1], NVRM_FAKE_CLASS_COMPUTE);
	CHECK(info.sem_va != 0);
	nvrm_chan_destroy(ch);
	nvrm_chan_destroy(NULL);
	teardown(cl);
}

/* With one caller slot free, an indivisible pair waits for two ring entries.
 * The room is counted with the progress semaphore: the slots of a batch are
 * free again when the release of that batch has run, so a batch of three
 * entries and a batch of one leave two free slots and room for one entry. */
static void
test_incomplete_waits(void)
{
	nvrm_gp_entry first[4], pair[2];
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	submit_arg a;
	pthread_t tid;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned space, i;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 6);
	for (i = 0; i < 4; i++)
		first[i] = buf_entry(&pb, i, 0);
	pair[0] = buf_entry(&pb, 4, NVRM_GP_INCOMPLETE);
	pair[1] = buf_entry(&pb, 5, 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, first, 3, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_submit(ch, first + 3, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
	CHECK_EQ(space, 0);
	a.ch = ch;
	a.e = pair;
	a.n = 2;
	a.o = NULL;
	submit_start(&tid, &a);
	usleep(20000);
	CHECK_EQ(a.phase, 1);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_put, 6);
	/* the four entries of the first batch, its release among them: the
	 * release runs and the room for the pair is there */
	CHECK_EQ(nvrm_fake_chan_step(ch, 4), NVRM_OK);
	submit_join(tid, &a);
	CHECK_EQ(a.rc, NVRM_OK);
	CHECK_EQ(a.r.accepted, 2);
	drain(ch, 8);
	CHECK_EQ(nvrm_chan_wait(ch, a.r.point, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

static void
decode_ring(nvrm_chan *ch, unsigned index, uint64_t *va, uint32_t *dwords)
{
	const uint32_t *ring = (const uint32_t *)((const char *)ch->cpu +
	    NVRM_CHAN_RING_OFF(ch->entries));

	*va = nvrm_gp_decode_va(ring[index * 2], ring[index * 2 + 1]);
	*dwords = nvrm_gp_decode_dwords(ring[index * 2 + 1]);
}

/* Six caller elements occupy six slots; the core release is the seventh. */
static void
test_one_batch(void)
{
	nvrm_gp_entry e[6];
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t va;
	uint32_t dwords;
	unsigned i;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 6);
	for (i = 0; i < 6; i++)
		e[i] = buf_entry(&pb, i, i == 0 ? NVRM_GP_NO_PREFETCH : 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, e, 6, NULL, &r), NVRM_OK);
	CHECK_EQ(r.accepted, 6);
	CHECK_EQ(r.point, 1);
	for (i = 0; i < 6; i++) {
		decode_ring(ch, i, &va, &dwords);
		CHECK_EQ(va, e[i].va);
		CHECK_EQ(dwords, 1);
	}
	decode_ring(ch, 6, &va, &dwords);
	CHECK_EQ(va, ch->ring_va + NVRM_CHAN_SEG_OFF(ch->entries, 6));
	CHECK_EQ(dwords, NVRM_RELEASE_DWORDS);
	CHECK(nvrm_gp_decode_no_prefetch(((uint32_t *)ch->cpu)[1]) != 0);
	CHECK_EQ(nvrm_chan_wait(ch, 1, 0), NVRM_E_TIMEOUT);
	drain(ch, 7);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, 1, 0), NVRM_OK);
	CHECK_EQ(st.submitted, 1);
	CHECK_EQ(st.completed, 1);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* Record the caller elements as the fake consumes each ring slot. */
static void
step_and_record(nvrm_chan *ch, const test_buf *pb, unsigned *seen)
{
	nvrm_chan_status st = { .size = sizeof(st) };
	uint64_t va;
	uint32_t dwords;

	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	if (st.gp_get != st.gp_put) {
		decode_ring(ch, st.gp_get, &va, &dwords);
		if (va >= pb->va && va < pb->va + pb->bytes) {
			CHECK_EQ(va, pb->va + *seen * 16);
			(*seen)++;
		}
		(void)nvrm_fake_chan_step(ch, 1);
	}
}

static void
test_split_in_order(void)
{
	nvrm_gp_entry e[24];
	submit_arg a;
	pthread_t tid;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i, seen = 0;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 24);
	for (i = 0; i < 24; i++)
		e[i] = buf_entry(&pb, i, 0);
	nvrm_fake_chan_manual(1);
	a.ch = ch;
	a.e = e;
	a.n = 24;
	a.o = NULL;
	submit_start(&tid, &a);
	for (i = 0; i < 10000 &&
	    __atomic_load_n(&a.phase, __ATOMIC_ACQUIRE) != 2; i++) {
		step_and_record(ch, &pb, &seen);
		usleep(1000);
	}
	submit_join(tid, &a);
	for (i = 0; i < 8; i++)
		step_and_record(ch, &pb, &seen);
	CHECK_EQ(a.rc, NVRM_OK);
	CHECK_EQ(a.r.accepted, 24);
	CHECK(a.r.point >= 4 && a.r.point <= 24);
	CHECK_EQ(seen, 24);
	CHECK_EQ(nvrm_chan_wait(ch, a.r.point, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}
