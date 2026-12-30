/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_support.h - what every channel test program uses
 */

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_support.h - the helpers and the main function of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

#define KIB	1024ULL

#define LAUNCH_PITCH	(NVRM_FAKE_COPY_LAUNCH_SRC_PITCH | \
	NVRM_FAKE_COPY_LAUNCH_DST_PITCH)
#define LAUNCH_PIPELINED_PITCH	(NVRM_FAKE_COPY_TYPE_PIPELINED | LAUNCH_PITCH)

static nvrm_ctx *ctx;

typedef struct test_buf {
	nvrm_mem	*mem;
	uint64_t	va;
	void		*cpu;
	size_t		bytes;
} test_buf;

typedef struct submit_arg {
	nvrm_chan	*ch;
	const nvrm_gp_entry *e;
	unsigned	n;
	const nvrm_submit_opts *o;
	nvrm_submit_result r;
	volatile unsigned phase;
	int		rc;
} submit_arg;

static void
setup(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	char err[200];

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	nvrm_fake_chan_ops.copy_on_graphics = 1;
	nvrm_fake_chan_manual(0);
	nvrm_fake_chan_lag(0);
	nvrm_fake_chan_event_hook = NULL;
	nvrm_barrier_hook = NULL;
	nvrm_chan_slice_ns = NVRM_CHAN_SLICE_DEFAULT_NS;
	nvrm_chan_presleep_hook = NULL;
	nvrm_getpid_hook = NULL;
}

static nvrm_client *
open_client_flags(uint32_t flags)
{
	nvrm_open_opts o = { .flags = flags };
	nvrm_client *cl = NULL;
	char err[200];

	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err)), NVRM_OK);
	return (cl);
}

static nvrm_client *
open_client(void)
{
	return (open_client_flags(NVRM_OPEN_ALLOW_MAP));
}

static int
buf_init_flags(nvrm_client *cl, test_buf *b, size_t bytes, uint32_t map_flags)
{
	nvrm_va_params vp = { .bytes = bytes };
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = bytes };
	nvrm_gpu_map_params gp = { .flags = map_flags };
	int rc;

	memset(b, 0, sizeof(*b));
	rc = nvrm_va_reserve(cl, &vp, &b->va);
	if (rc != NVRM_OK)
		return (rc);
	rc = nvrm_mem_alloc(cl, &mp, &b->mem);
	if (rc != NVRM_OK)
		goto bad;
	gp.va = b->va;
	rc = nvrm_mem_map_gpu(b->mem, &gp);
	if (rc != NVRM_OK)
		goto bad;
	rc = nvrm_mem_map_cpu(b->mem, NVRM_CPU_READ | NVRM_CPU_WRITE, &b->cpu);
	if (rc != NVRM_OK)
		goto bad;
	memset(b->cpu, 0, bytes);
	b->bytes = bytes;
	return (NVRM_OK);
bad:
	if (b->mem != NULL)
		nvrm_mem_free(b->mem);
	(void)nvrm_va_release(cl, b->va);
	return (rc);
}

static int
buf_init(nvrm_client *cl, test_buf *b, size_t bytes)
{
	return (buf_init_flags(cl, b, bytes, 0));
}

static void
put_word(test_buf *b, unsigned pos, uint32_t word)
{
	((uint32_t *)b->cpu)[pos] = word;
}

static void
put_inc(test_buf *b, unsigned pos, unsigned subch, unsigned off,
    unsigned count)
{
	put_word(b, pos, nvrm_method_header(subch, off, count, NVRM_MTHD_OP_INC));
}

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

/* The frame of a copy of 64 bytes on a channel bound to a class: the bind, then
 * the copy; the entry that submits it. */
static nvrm_gp_entry
put_bound_copy(test_buf *pb, uint32_t cls, const test_buf *src,
    const test_buf *dst)
{
	unsigned pos;

	put_inc(pb, 0, 4, NVRM_MTHD_SET_OBJECT, 1);
	put_word(pb, 1, cls);
	pos = put_copy_frame(pb, 2, &(copy_frame){ .in = src->va,
	    .out = dst->va, .pitch_in = 64, .pitch_out = 64, .length = 64,
	    .lines = 1, .launch = LAUNCH_PIPELINED_PITCH });
	return ((nvrm_gp_entry){ .va = pb->va, .dwords = pos });
}
