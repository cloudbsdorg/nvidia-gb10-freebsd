/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_remap_cases.h - the copy engine of the fake: the launch words a
 * model load uses on its copy queue (a line copy with flush, and a wait that
 * is a launch of length zero with the remap enabled), the constant remap
 * (constants A and B, component size, number of components) and the
 * semaphore of a launch.  The fields are those of the class header of the
 * copy engine.  Included by chan_test.c, in order; not a file of its own.
 */

enum {
	/* a pipelined copy of lines with flush: the word of a layer load */
	LAUNCH_LAYER_COPY = 0x385,
	/* a non-pipelined launch with flush and the remap enabled, length 0:
	 * the wait for idle of a copy queue */
	LAUNCH_QUEUE_WAIT = 0x586,
	REMAP_BYTES = 64, ELEMENT_COUNT = 16
};

/* The word of SET_REMAP_COMPONENTS: where each destination component comes
 * from, the component size and the numbers of components (all "minus one"). */
static uint32_t
remap_words(unsigned x, unsigned y, unsigned z, unsigned w, unsigned size,
    unsigned nsrc, unsigned ndst)
{
	return (x | y << 4 | z << 8 | w << 12 | (size - 1) << 16 |
	    (nsrc - 1) << 20 | (ndst - 1) << 24);
}

static unsigned
put_remap(test_buf *b, unsigned pos, uint32_t a, uint32_t bconst, uint32_t comp)
{
	put_inc(b, pos, 4, NVRM_FAKE_COPY_REMAP_CONST_A, 3);
	put_word(b, pos + 1, a);
	put_word(b, pos + 2, bconst);
	put_word(b, pos + 3, comp);
	return (pos + 4);
}

/* Run the words on a copy channel; the channel stays alive. */
static nvrm_fake_chan_counts_t
run_copy_words(nvrm_client *cl, test_buf *pb, unsigned dwords)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_fake_chan_counts_t counts;
	nvrm_gp_entry e = { .va = pb->va, .dwords = dwords };
	nvrm_chan *ch = make_chan(cl, NVRM_ENG_COPY, 8);

	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	counts = nvrm_fake_chan_counts(ch);
	nvrm_chan_destroy(ch);
	return (counts);
}

/* The wait of a copy queue: remap enabled, no line, nothing is copied, not a
 * byte of the destination is written. */
static void
test_copy_queue_wait(void)
{
	nvrm_fake_chan_counts_t counts;
	uint8_t back[REMAP_BYTES];
	test_buf pb, src, dst;
	nvrm_client *cl;
	unsigned pos, i;

	setup();
	cl = open_client();
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	memset(src.cpu, 0x33, REMAP_BYTES);
	memset(dst.cpu, 0x5a, REMAP_BYTES);
	pos = put_remap(&pb, 0, 0x01020304, 0, remap_words(4, 0, 0, 0, 4, 1, 1));
	pos = put_copy_frame(&pb, pos, &(copy_frame){ .in = src.va, .out = dst.va,
	    .pitch_in = 0, .pitch_out = 0, .length = 0, .lines = 0,
	    .launch = LAUNCH_QUEUE_WAIT });
	counts = run_copy_words(cl, &pb, pos);
	CHECK_EQ(counts.copies, 1);
	CHECK_EQ(counts.bytes_copied, 0);
	CHECK_EQ(nvrm_mem_read(dst.mem, 0, back, sizeof(back)), NVRM_OK);
	for (i = 0; i < sizeof(back); i++)
		CHECK_EQ(back[i], 0x5a);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	teardown(cl);
}

/* The copy of lines of a layer load (0x385): the bytes arrive. */
static void
test_copy_layer_lines(void)
{
	nvrm_fake_chan_counts_t counts;
	uint8_t back[REMAP_BYTES];
	test_buf pb, src, dst;
	nvrm_client *cl;
	unsigned pos, i;

	setup();
	cl = open_client();
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	for (i = 0; i < REMAP_BYTES; i++)
		((uint8_t *)src.cpu)[i] = (uint8_t)(i * 7 + 1);
	pos = put_copy_frame(&pb, 0, &(copy_frame){ .in = src.va, .out = dst.va,
	    .pitch_in = 16, .pitch_out = 16, .length = 16, .lines = 4,
	    .launch = LAUNCH_LAYER_COPY });
	counts = run_copy_words(cl, &pb, pos);
	CHECK_EQ(counts.bytes_copied, REMAP_BYTES);
	CHECK_EQ(nvrm_mem_read(dst.mem, 0, back, sizeof(back)), NVRM_OK);
	for (i = 0; i < sizeof(back); i++)
		CHECK_EQ(back[i], (uint8_t)(i * 7 + 1));
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	teardown(cl);
}

/* The constant remap: a fill with constant A of four-byte components, then
 * a mix of constants A and B, a kept component and a source component. */
static void
test_copy_remap_constants(void)
{
	uint8_t back[REMAP_BYTES];
	test_buf pb, src, dst;
	nvrm_client *cl;
	unsigned pos, i;

	setup();
	cl = open_client();
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	/* fill: 16 elements of one four-byte component = constant A */
	memset(dst.cpu, 0, REMAP_BYTES);
	pos = put_remap(&pb, 0, 0x01020304, 0, remap_words(4, 0, 0, 0, 4, 1, 1));
	pos = put_copy_frame(&pb, pos, &(copy_frame){ .in = src.va, .out = dst.va,
	    .pitch_in = ELEMENT_COUNT, .pitch_out = ELEMENT_COUNT,
	    .length = ELEMENT_COUNT, .lines = 1,
	    .launch = NVRM_FAKE_COPY_TYPE_PIPELINED | LAUNCH_PITCH |
	    NVRM_FAKE_COPY_LAUNCH_REMAP });
	CHECK_EQ(run_copy_words(cl, &pb, pos).bytes_copied, REMAP_BYTES);
	CHECK_EQ(nvrm_mem_read(dst.mem, 0, back, sizeof(back)), NVRM_OK);
	/* constant A is written little endian: 04 03 02 01 in every element */
	for (i = 0; i < sizeof(back); i++)
		CHECK_EQ(back[i], 4 - i % 4);
	/* mix: four one-byte components: A, B, kept, the source byte */
	memset(dst.cpu, 0xee, REMAP_BYTES);
	for (i = 0; i < 4; i++)
		((uint8_t *)src.cpu)[i] = (uint8_t)(0xa0 + i);
	pos = put_remap(&pb, 0, 0x11, 0x22, remap_words(4, 5, 6, 0, 1, 1, 4));
	pos = put_copy_frame(&pb, pos, &(copy_frame){ .in = src.va, .out = dst.va,
	    .pitch_in = 4, .pitch_out = 16, .length = 4, .lines = 1,
	    .launch = NVRM_FAKE_COPY_TYPE_PIPELINED | LAUNCH_PITCH |
	    NVRM_FAKE_COPY_LAUNCH_REMAP });
	(void)run_copy_words(cl, &pb, pos);
	CHECK_EQ(nvrm_mem_read(dst.mem, 0, back, sizeof(back)), NVRM_OK);
	for (i = 0; i < 4; i++) {
		CHECK_EQ(back[i * 4 + 0], 0x11);
		CHECK_EQ(back[i * 4 + 1], 0x22);
		CHECK_EQ(back[i * 4 + 2], 0xee);
		CHECK_EQ(back[i * 4 + 3], 0xa0 + i);
	}
	CHECK_EQ(back[16], 0xee);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	teardown(cl);
}

/* The semaphore of a launch of length zero: the payload is written, the
 * destination is not. */
static void
test_copy_launch_semaphore(void)
{
	test_buf pb, src, dst, sem;
	nvrm_client *cl;
	unsigned pos;
	uint32_t word = 0;

	setup();
	cl = open_client();
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &sem, 4096), NVRM_OK);
	memset(dst.cpu, 0x5a, 16);
	memset(sem.cpu, 0, 16);
	put_inc(&pb, 0, 4, NVRM_FAKE_COPY_SET_SEMAPHORE_A, 4);
	put_word(&pb, 1, (uint32_t)(sem.va >> 32));
	put_word(&pb, 2, (uint32_t)sem.va);
	put_word(&pb, 3, 0xfeedf00d);
	put_word(&pb, 4, 0);
	pos = put_copy_frame(&pb, 5, &(copy_frame){ .in = src.va, .out = dst.va,
	    .length = 0, .lines = 0,
	    .launch = LAUNCH_QUEUE_WAIT | (NVRM_FAKE_COPY_SEM_ONE_WORD << NVRM_FAKE_COPY_SEM_SHIFT) });
	CHECK_EQ(run_copy_words(cl, &pb, pos).bytes_copied, 0);
	CHECK_EQ(nvrm_mem_read(sem.mem, 0, &word, sizeof(word)), NVRM_OK);
	CHECK_EQ(word, 0xfeedf00d);
	CHECK_EQ(((uint8_t *)dst.cpu)[0], 0x5a);
	buf_release(cl, &sem);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	teardown(cl);
}

/* The buffers of one queued copy and the entry that submits it: a copy of no
 * bytes whose launch waits in the queue, so that its point stays unfinished
 * until the engine steps. */
typedef struct {
	test_buf pb, src, dst;
	nvrm_gp_entry e;
} wait_frame;

static void
wait_frame_init(nvrm_client *cl, wait_frame *wf)
{
	unsigned pos;

	CHECK_EQ(buf_init(cl, &wf->pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &wf->src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &wf->dst, 4096), NVRM_OK);
	pos = put_copy_frame(&wf->pb, 0, &(copy_frame){ .in = wf->src.va,
	    .out = wf->dst.va, .length = 0, .lines = 0,
	    .launch = LAUNCH_QUEUE_WAIT });
	wf->e = (nvrm_gp_entry){ .va = wf->pb.va, .dwords = pos };
}

static void
wait_frame_release(nvrm_client *cl, wait_frame *wf)
{
	buf_release(cl, &wf->dst);
	buf_release(cl, &wf->src);
	buf_release(cl, &wf->pb);
}

/* NVRM_FAKE_FAIL=submit: the channel faults at the doorbell.  The submit
 * reports the loss, and its point and its accepted count are recorded: the
 * caller can see what was published before it failed. */
static void
test_submit_fails_after_point(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	wait_frame wf;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	setenv("NVRM_FAKE_FAIL", "submit", 1);
	ch = make_chan(cl, NVRM_ENG_COPY, 8);
	unsetenv("NVRM_FAKE_FAIL");
	wait_frame_init(cl, &wf);
	CHECK_EQ(nvrm_chan_submit(ch, &wf.e, 1, NULL, &r), NVRM_E_LOST);
	CHECK_EQ(r.point, 1);
	CHECK_EQ(r.accepted, 1);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_DEAD);
	CHECK_EQ(st.error, NVRM_FAKE_CHAN_ERR_MMU);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_E_LOST);
	nvrm_chan_destroy(ch);
	wait_frame_release(cl, &wf);
	teardown(cl);
}

/* A free of memory while a live channel of the client has an unfinished
 * point: the core drains first, so the fake sees one only when the drain is
 * bypassed; it is counted, and refused with NVRM_FAKE_FAIL=freebusy.  A free
 * with nothing in flight is neither counted nor refused. */
static void
test_fake_sees_busy_free(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	uint64_t before;
	char err[200];
	wait_frame wf;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	setenv("NVRM_FAKE_FAIL", "freebusy", 1);
	ch = make_chan(cl, NVRM_ENG_COPY, 8);
	wait_frame_init(cl, &wf);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &wf.e, 1, NULL, &r), NVRM_OK);
	before = nvrm_fake_busy_releases();
	/* the drain bypassed: the fake itself refuses and counts */
	CHECK_EQ(nvrm_fake_mem_ops.mem_free(wf.dst.mem->b, 1, err, sizeof(err)),
	    NVRM_E_BUSY);
	CHECK(strstr(err, "unfinished point") != NULL);
	CHECK_EQ(nvrm_fake_busy_releases(), before + 1);
	/* the work runs; a free with nothing in flight is not seen as busy */
	CHECK_EQ(nvrm_fake_chan_step(ch, 2), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	buf_release(cl, &wf.dst);
	CHECK_EQ(nvrm_fake_busy_releases(), before + 1);
	unsetenv("NVRM_FAKE_FAIL");
	nvrm_chan_destroy(ch);
	buf_release(cl, &wf.src);
	buf_release(cl, &wf.pb);
	teardown(cl);
}

/* The three memsets of NVIDIA's UVM driver (uvm_volta_ce.c, memset_1, _4 and
 * _8): the same words, the same units.  The size in elements is the size in
 * bytes divided by the element size. */
typedef struct {
	uint32_t a, b, comp;	/* constants A and B, the component word */
	uint32_t elements;
	unsigned element_bytes;
	const uint8_t *pattern;
} memset_case;

static void
check_memset(nvrm_client *cl, test_buf *pb, test_buf *dst,
    const memset_case *mc)
{
	uint8_t back[REMAP_BYTES];
	unsigned pos, i;

	memset(dst->cpu, 0x77, REMAP_BYTES + 8);
	pos = put_remap(pb, 0, mc->a, mc->b, mc->comp);
	pos = put_copy_frame(pb, pos, &(copy_frame){ .out = dst->va,
	    .pitch_in = 0, .pitch_out = 0, .length = mc->elements, .lines = 1,
	    .launch = 2 | LAUNCH_PITCH | NVRM_FAKE_COPY_LAUNCH_REMAP });
	CHECK_EQ(run_copy_words(cl, pb, pos).bytes_copied,
	    mc->elements * mc->element_bytes);
	CHECK_EQ(nvrm_mem_read(dst->mem, 0, back, sizeof(back)), NVRM_OK);
	for (i = 0; i < REMAP_BYTES; i++)
		CHECK_EQ(back[i], mc->pattern[i % mc->element_bytes]);
}

static void
test_copy_remap_uvm_memsets(void)
{
	static const uint8_t p1[] = { 0xab };
	static const uint8_t p4[] = { 0xef, 0xbe, 0xad, 0xde };
	static const uint8_t p8[] = { 0x44, 0x33, 0x22, 0x11, 0x88, 0x77, 0x66, 0x55 };
	test_buf pb, dst;
	nvrm_client *cl;

	setup();
	cl = open_client();
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	/* memset_1: constant B, one component of one byte */
	check_memset(cl, &pb, &dst, &(memset_case){ .b = 0xab,
	    .comp = remap_words(5, 0, 0, 0, 1, 1, 1),
	    .elements = REMAP_BYTES, .element_bytes = 1, .pattern = p1 });
	/* memset_4: constant B, one component of four bytes */
	check_memset(cl, &pb, &dst, &(memset_case){ .b = 0xdeadbeef,
	    .comp = remap_words(5, 0, 0, 0, 4, 1, 1),
	    .elements = REMAP_BYTES / 4, .element_bytes = 4, .pattern = p4 });
	/* memset_8: constants A and B, two components of four bytes */
	check_memset(cl, &pb, &dst, &(memset_case){ .a = 0x11223344,
	    .b = 0x55667788, .comp = remap_words(4, 5, 0, 0, 4, 1, 2),
	    .elements = REMAP_BYTES / 8, .element_bytes = 8, .pattern = p8 });
	/* the byte after the last element is untouched */
	CHECK_EQ(((uint8_t *)dst.cpu)[REMAP_BYTES], 0x77);
	buf_release(cl, &dst);
	buf_release(cl, &pb);
	teardown(cl);
}

/* ---- NVRM_FAKE_FAIL is a list; nothing asked for is silently lost -------- */

static int saved_stderr = -1;
static char stderr_file[] = "/tmp/nvrm_fail_XXXXXX";

static void
stderr_capture_begin(void)
{
	int fd;
	const char *dir = getenv("TMPDIR");
	char path[512];

	snprintf(path, sizeof(path), "%s/nvrm_fail_XXXXXX", dir != NULL ? dir : "/tmp");
	fd = mkstemp(path);
	CHECK(fd >= 0);
	snprintf(stderr_file, sizeof(stderr_file), "%s", "");
	(void)stderr_file;
	fflush(stderr);
	saved_stderr = dup(2);
	dup2(fd, 2);
	close(fd);
	setenv("NVRM_TEST_STDERR_FILE", path, 1);
}

/* what was written to stderr since the begin, in buf */
static void
stderr_capture_end(char *buf, size_t len)
{
	const char *path = getenv("NVRM_TEST_STDERR_FILE");
	FILE *f;
	size_t n = 0;

	fflush(stderr);
	dup2(saved_stderr, 2);
	close(saved_stderr);
	f = fopen(path, "r");
	if (f != NULL) {
		n = fread(buf, 1, len - 1, f);
		fclose(f);
	}
	buf[n] = '\0';
	unlink(path);
}

/* An unknown name refuses the open, and says so on stderr. */
static void
test_fail_list_unknown_name(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	char err[300], seen[1024];
	nvrm_ctx *c = NULL;

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	setenv("NVRM_FAKE_FAIL", "submit,sumbit", 1);
	stderr_capture_begin();
	CHECK(nvrm_enumerate(&c, &o, err, sizeof(err)) != NVRM_OK);
	stderr_capture_end(seen, sizeof(seen));
	CHECK(strstr(seen, "\"sumbit\"") != NULL);
	CHECK(strstr(err, "not an injection") != NULL);
	unsetenv("NVRM_FAKE_FAIL");
}

/* "submit,freebusy": both happen in one run (a failed submit leaves its point
 * unfinished, and the release of memory is refused as busy); nothing is
 * reported as lost at the close.  A name that never happens is reported. */
static void
test_fail_list_combined(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	char err[200], seen[1024];
	wait_frame wf;
	nvrm_client *cl;
	nvrm_chan *ch;

	setenv("NVRM_FAKE_FAIL", "submit,freebusy,stall", 1);
	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COPY, 8);
	wait_frame_init(cl, &wf);
	CHECK_EQ(nvrm_chan_submit(ch, &wf.e, 1, NULL, &r), NVRM_E_LOST);
	CHECK_EQ(r.point, 1);
	CHECK_EQ(nvrm_fake_mem_ops.mem_free(wf.dst.mem->b, 1, err, sizeof(err)),
	    NVRM_E_BUSY);
	nvrm_chan_destroy(ch);
	wait_frame_release(cl, &wf);
	stderr_capture_begin();
	teardown(cl);
	stderr_capture_end(seen, sizeof(seen));
	/* submit and freebusy happened; stall needs a second doorbell, which never came */
	CHECK(strstr(seen, "NVRM_FAKE_FAIL=submit") == NULL);
	CHECK(strstr(seen, "NVRM_FAKE_FAIL=freebusy") == NULL);
	CHECK(strstr(seen, "NVRM_FAKE_FAIL=stall was asked for and never happened") != NULL);
	unsetenv("NVRM_FAKE_FAIL");
}

/* NVRM_FAKE_PROGRESS=thread:50000: the doorbell runs nothing; the engine
 * thread finishes the work later, so a program sees work in flight (the copy
 * that finishes while the next kernel runs).  A bad value refuses the open. */
static void
test_progress_thread(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_fake_chan_counts_t counts;
	nvrm_submit_result r = { .size = sizeof(r) };
	char err[300], seen[512];
	wait_frame wf;
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_ctx *c = NULL;

	setenv("NVRM_FAKE_PROGRESS", "sometimes", 1);
	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	stderr_capture_begin();
	CHECK(nvrm_enumerate(&c, &o, err, sizeof(err)) != NVRM_OK);
	stderr_capture_end(seen, sizeof(seen));
	CHECK(strstr(seen, "NVRM_FAKE_PROGRESS") != NULL);
	setenv("NVRM_FAKE_PROGRESS", "thread:50000", 1);
	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COPY, 8);
	wait_frame_init(cl, &wf);
	CHECK_EQ(nvrm_chan_submit(ch, &wf.e, 1, NULL, &r), NVRM_OK);
	/* in flight: the doorbell did not run it */
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.entries, 0);
	CHECK_EQ(counts.copies, 0);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.copies, 1);
	unsetenv("NVRM_FAKE_PROGRESS");
	nvrm_chan_destroy(ch);
	wait_frame_release(cl, &wf);
	teardown(cl);
}

/* NVRM_FAKE_MAX_CHANNELS=2: a third live channel is refused (as a board that
 * has no channel left), and a destroyed one gives its place back. */
static void
test_max_channels(void)
{
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_chan *a = NULL, *b = NULL, *c = NULL;
	nvrm_client *cl;

	setenv("NVRM_FAKE_MAX_CHANNELS", "2", 1);
	setup();
	cl = open_client();
	CHECK_EQ(nvrm_chan_create(cl, &p, &a), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &p, &b), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &p, &c), NVRM_E_NOMEM);
	CHECK(strstr(nvrm_client_errmsg(cl), "NVRM_FAKE_MAX_CHANNELS=2") != NULL);
	nvrm_chan_destroy(a);
	CHECK_EQ(nvrm_chan_create(cl, &p, &c), NVRM_OK);
	nvrm_chan_destroy(b);
	nvrm_chan_destroy(c);
	unsetenv("NVRM_FAKE_MAX_CHANNELS");
	teardown(cl);
}

/* A program that never closes (a failed device creation, an exit in the
 * middle) still hears of an injection that was asked for and never happened:
 * the note comes at the exit of the process.  The child opens the fake with
 * freebusy asked, takes a client and leaves by exit() without a close. */
static void
test_fail_report_at_exit(void)
{
	char seen[1024] = "";
	const char *first;
	int pfd[2], st;
	ssize_t n;
	pid_t pid;

	CHECK_EQ(pipe(pfd), 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (pid == 0) {
		nvrm_client *cl;

		close(pfd[0]);
		dup2(pfd[1], 2);
		close(pfd[1]);
		setenv("NVRM_FAKE_FAIL", "freebusy", 1);
		setup();
		cl = open_client();
		(void)cl;
		exit(0);	/* no close of the client, no close of the context */
	}
	close(pfd[1]);
	n = read(pfd[0], seen, sizeof(seen) - 1);
	seen[n > 0 ? n : 0] = '\0';
	close(pfd[0]);
	CHECK_EQ(waitpid(pid, &st, 0), pid);
	first = strstr(seen, "NVRM_FAKE_FAIL=freebusy was asked for and never happened");
	CHECK(first != NULL);
	/* said once, not at the exit and again at a close */
	CHECK(first == NULL || strstr(first + 1, "NVRM_FAKE_FAIL=freebusy") == NULL);
}

/* GP entries hold 40 bits of the pushbuffer address (GP_ENTRY0_GET 31:2 and
 * GP_ENTRY1_GET_HI 7:0, every host class up to the Blackwell ones).  On a
 * 57-bit chip whose RM places high: the memory of a channel (its ring, its
 * release segments, its semaphore) is below 2^40, a submit works and
 * completes, and a caller's pushbuffer at or above 2^40 is refused, not cut. */
static void
test_pushbuffer_addresses_below_2_40(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e;
	test_buf pb, src, dst;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned pos;

	setenv("NVRM_FAKE_VA_PLACEMENT", "high", 1);
	setup_profile("gb100");
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COPY, 8);
	CHECK((ch->ring_va + NVRM_CHAN_BYTES(ch->entries) - 1) >> NVRM_GP_ENTRY_VA_BITS == 0);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	CHECK(pb.va >= (1ULL << NVRM_GP_ENTRY_VA_BITS));	/* the buffers are high */
	/* a pushbuffer that high cannot be named by a GP entry: refused */
	pos = put_copy_frame(&pb, 0, &(copy_frame){ .in = src.va, .out = dst.va,
	    .length = 0, .lines = 0, .launch = LAUNCH_QUEUE_WAIT });
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = pos };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_E_INVAL);
	/* the release segment of a submit is in the channel memory, below 2^40:
	 * a pushbuffer there (the channel's own ring page is not writable by
	 * the caller, so only the refusal is shown) */
	nvrm_chan_destroy(ch);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	teardown(cl);
	unsetenv("NVRM_FAKE_VA_PLACEMENT");
}
