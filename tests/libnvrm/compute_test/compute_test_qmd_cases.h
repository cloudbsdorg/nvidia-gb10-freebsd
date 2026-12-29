/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test_qmd_cases.h - 2 test cases: qmd_golden, qmd_fields of compute_test.  Included by compute_test.c, in order; not a file of its own.
 */

#define CLASS_A		0xcdc0U	/* BLACKWELL_COMPUTE_A */
#define CLASS_B		0xcec0U	/* BLACKWELL_COMPUTE_B */
#define TARGET_OFF	0x40
#define SENTINEL	0xdeadbeefU
#define PAYLOAD		0xc0def00dU
#define WAIT_NS		(2ULL * 1000 * 1000 * 1000)
#define SHORT_NS	(50ULL * 1000 * 1000)

static nvrm_ctx *ctx;

typedef struct test_buf {
	nvrm_mem	*mem;
	uint64_t	va;
	void		*cpu;
	size_t		bytes;
} test_buf;

/* One fake GPU with a client, a compute channel, a compute context and the
 * three buffers of the probe's kernel: its code, its constants and the word
 * it writes. */
typedef struct rig {
	nvrm_client	*cl;
	nvrm_chan	*ch;
	nvrm_compute	*cx;
	test_buf	code, cbuf, data, pb;
} rig;

/* One object of the tests: a VA, system memory under it, mapped for the GPU
 * and the CPU, and zeroed.  Every step runs when the ones before it
 * succeeded. */
static int
buf_init(nvrm_client *cl, test_buf *b, size_t bytes)
{
	nvrm_va_params vp = { .bytes = bytes };
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = bytes };
	nvrm_gpu_map_params gp = { 0 };
	int rc;

	memset(b, 0, sizeof(*b));
	rc = nvrm_va_reserve(cl, &vp, &b->va);
	if (rc == NVRM_OK)
		rc = nvrm_mem_alloc(cl, &mp, &b->mem);
	gp.va = b->va;
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_gpu(b->mem, &gp);
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_cpu(b->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
		    &b->cpu);
	if (rc == NVRM_OK) {
		memset(b->cpu, 0, bytes);
		b->bytes = bytes;
		return (NVRM_OK);
	}
	if (b->mem != NULL)
		nvrm_mem_free(b->mem);
	if (b->va != 0)
		(void)nvrm_va_release(cl, b->va);
	memset(b, 0, sizeof(*b));
	return (rc);
}

static void
buf_release(nvrm_client *cl, test_buf *b)
{
	if (b->cpu != NULL)
		(void)nvrm_mem_unmap_cpu(b->mem);
	if (b->mem != NULL)
		nvrm_mem_free(b->mem);
	if (b->va != 0)
		(void)nvrm_va_release(cl, b->va);
	memset(b, 0, sizeof(*b));
}

static void
setup(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	char err[200];

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	nvrm_fake_chan_manual(0);
	nvrm_fake_chan_lag(0);
}

/* The same, with the profile the caller set in NVRM_FAKE_PROFILE. */
static void
setup_keep_profile(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	char err[200];

	setenv("NVRM_BACKEND", "fake", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	nvrm_fake_chan_manual(0);
	nvrm_fake_chan_lag(0);
}

static void
teardown(void)
{
	if (ctx != NULL)
		nvrm_close(ctx);
	ctx = NULL;
	nvrm_fake_mem_fail_clear();
	nvrm_fake_mem_va_place(0);
	nvrm_fake_chan_manual(0);
	nvrm_fake_chan_lag(0);
	calloc_calls = 0;
	calloc_fail_at = 0;
}

static nvrm_client *
open_client(void)
{
	nvrm_open_opts o = { .flags = NVRM_OPEN_ALLOW_MAP };
	nvrm_client *cl = NULL;
	char err[200];

	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err)), NVRM_OK);
	return (cl);
}

static nvrm_chan *
make_chan(nvrm_client *cl, uint32_t engines)
{
	nvrm_chan_params p = { .engines = engines };
	nvrm_chan *ch = NULL;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	return (ch);
}

/* The kernel of the probe: the program, one block of one thread, the
 * constant buffer with the address and the value. */
static nvrm_compute_desc
good_desc(const rig *r)
{
	nvrm_compute_desc k;

	memset(&k, 0, sizeof(k));
	k.code_va = r != NULL ? r->code.va : LK_QMD_CODE_VA;
	k.num_gprs = LK_GOLDEN_GPRS;
	k.barriers = 0;
	k.block[0] = k.block[1] = k.block[2] = 1;
	k.grid[0] = k.grid[1] = k.grid[2] = 1;
	k.ncbufs = 1;
	k.cbufs[0].index = 0;
	/* the golden QMD has 16 bytes; a launch of the rig reads the parameters */
	k.cbufs[0].size = r != NULL ?
	    (NVRM_CB0_PARAMS + LK_PARAM_BYTES + 15) & ~15U :
	    LK_GOLDEN_CBUF_BYTES;
	k.cbufs[0].va = r != NULL ? r->cbuf.va : LK_QMD_CBUF_VA;
	return (k);
}

/* The rig: the channel, the context and the three buffers, filled for the
 * probe's kernel.  Returns 0 when something could not be made. */
static int
rig_up(rig *r)
{
	uint64_t target;
	uint32_t sentinel = SENTINEL;

	memset(r, 0, sizeof(*r));
	r->cl = open_client();
	CHECK_EQ(nvrm_compute_open(r->cl, nvrm_device_get(ctx, 0), &r->cx),
	    NVRM_OK);
	if (r->cx != NULL)
		r->ch = r->cx->ch;
	CHECK_EQ(buf_init(r->cl, &r->code, 4096), NVRM_OK);
	CHECK_EQ(buf_init(r->cl, &r->cbuf, 4096), NVRM_OK);
	CHECK_EQ(buf_init(r->cl, &r->data, 4096), NVRM_OK);
	CHECK_EQ(buf_init(r->cl, &r->pb, 4096), NVRM_OK);
	if (r->cx == NULL || r->code.mem == NULL || r->cbuf.mem == NULL ||
	    r->data.mem == NULL || r->pb.mem == NULL)
		return (0);
	CHECK_EQ(nvrm_mem_write(r->code.mem, 0, nvrm_fake_store_const_code,
	    sizeof(nvrm_fake_store_const_code)),
	    NVRM_OK);
	target = r->data.va + TARGET_OFF;
	CHECK_EQ(nvrm_mem_write(r->cbuf.mem, NVRM_CB0_PARAMS + LK_PARAM_TARGET_OFF, &target,
	    sizeof(target)), NVRM_OK);
	CHECK_EQ(nvrm_mem_write(r->cbuf.mem, NVRM_CB0_PARAMS + LK_PARAM_VALUE_OFF, &(uint32_t){
	    PAYLOAD }, sizeof(uint32_t)), NVRM_OK);
	CHECK_EQ(nvrm_mem_write(r->data.mem, TARGET_OFF, &sentinel,
	    sizeof(sentinel)), NVRM_OK);
	return (1);
}

static void
rig_down(rig *r)
{
	nvrm_compute_close(r->cx);
	buf_release(r->cl, &r->pb);
	buf_release(r->cl, &r->data);
	buf_release(r->cl, &r->cbuf);
	buf_release(r->cl, &r->code);
	nvrm_client_close(r->cl);
	memset(r, 0, sizeof(*r));
}

/* The engine runs again, and runs what it was given while it did not. */
static void
drain(rig *r)
{
	nvrm_fake_chan_manual(0);
	(void)nvrm_fake_chan_step(r->ch, 1000);
}

static uint32_t
data_word(rig *r)
{
	uint32_t w = 0;

	CHECK_EQ(nvrm_mem_read(r->data.mem, TARGET_OFF, &w, sizeof(w)), NVRM_OK);
	return (w);
}

/* The golden QMD of a case of launch_kernel.h: its hex text as bytes. */
static void
golden_qmd(const lk_case *c, uint8_t out[NVRM_QMD_BYTES])
{
	unsigned i, v;

	CHECK_EQ(strlen(c->hex), 2 * NVRM_QMD_BYTES);
	for (i = 0; i < NVRM_QMD_BYTES; i++) {
		sscanf(c->hex + 2 * i, "%2x", &v);
		out[i] = (uint8_t)v;
	}
}

/* The description of a case: the code, the registers, the shape, and the
 * constant buffers (index i, 16 * (i + 1) bytes, 0x1000 apart). */
static nvrm_compute_desc
case_desc(const lk_case *c)
{
	nvrm_compute_desc d;
	unsigned i;

	memset(&d, 0, sizeof(d));
	d.code_va = LK_QMD_CODE_VA;
	d.num_gprs = LK_GOLDEN_GPRS;
	d.barriers = c->barriers;
	d.smem_bytes = c->smem;
	memcpy(d.block, c->block, sizeof(d.block));
	memcpy(d.grid, c->grid, sizeof(d.grid));
	d.ncbufs = c->ncbufs;
	for (i = 0; i < c->ncbufs; i++) {
		d.cbufs[i].index = i;
		d.cbufs[i].size = 16 * (i + 1);
		d.cbufs[i].va = LK_QMD_CBUF_VA + 0x1000ULL * i;
	}
	return (d);
}

/* ---- the QMD --------------------------------------------------------------- */

/* The QMD of every launch of the table is the one NAK writes for it: the
 * shared memory, the block, the grid, the barriers and the constant buffers
 * all vary. */
static void
test_qmd_golden(void)
{
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES + 16], golden[NVRM_QMD_BYTES];
	char err[160];
	unsigned i;

	for (i = 0; i < sizeof(lk_cases) / sizeof(lk_cases[0]); i++) {
		nvrm_compute_desc d = case_desc(&lk_cases[i]);

		golden_qmd(&lk_cases[i], golden);
		memset(qmd, 0xa5, sizeof(qmd));
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &d, qmd, sizeof(qmd),
		    err, sizeof(err)), NVRM_OK);
		if (memcmp(qmd, golden, sizeof(golden)) != 0) {
			printf("FAIL launch %u: the QMD differs from NAK's\n", i);
			t_fails++;
		}
		t_checks++;
		/* nothing beyond the QMD's own bytes is written */
		CHECK_EQ(qmd[NVRM_QMD_BYTES], 0xa5);
		/* the other class of the table has the same layout */
		memset(qmd, 0xa5, sizeof(qmd));
		CHECK_EQ(nvrm_compute_qmd_build(NVRM_FAKE_CLASS_COMPUTE, &d, qmd,
		    sizeof(qmd), NULL, 0), NVRM_OK);
		CHECK(memcmp(qmd, golden, sizeof(golden)) == 0);
		/* an exact-size buffer is enough */
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &d, qmd,
		    NVRM_QMD_BYTES, err, sizeof(err)), NVRM_OK);
	}
}

static uint64_t
qget(const uint8_t *qmd, nvrm_qmd_field f)
{
	uint32_t q[NVRM_QMD_DWORDS];

	memcpy(q, qmd, sizeof(q));
	return (nvrm_qmd_get(q, f));
}

/* Every field of a launch lands in its place. */
static void
test_qmd_fields(void)
{
	nvrm_compute_desc k = good_desc(NULL);
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
	unsigned i;

	k.code_va = 0x1234567808080ULL;
	k.num_gprs = 255;
	k.barriers = 16;
	k.block[0] = 64; k.block[1] = 4; k.block[2] = 2;
	k.grid[0] = 0xfffffffeU; k.grid[1] = 65535; k.grid[2] = 7;
	k.smem_bytes = 4097;
	k.ncbufs = NVRM_COMPUTE_MAX_CBUFS;
	for (i = 0; i < k.ncbufs; i++) {
		k.cbufs[i].index = NVRM_COMPUTE_MAX_CBUFS - 1 - i;
		k.cbufs[i].size = 16 * (i + 1);
		k.cbufs[i].va = 0x1fffff000000ULL + 64ULL * i;
	}
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd), NULL,
	    0), NVRM_OK);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_MAJOR_VERSION), 5);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_MINOR_VERSION), 0);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_API_VISIBLE_CALL_LIMIT), 1);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_QMD_TYPE), NVRM_QMD_TYPE_GRID_CTA);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_QMD_GROUP_ID), NVRM_QMD_GROUP_ID);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_PROGRAM_ADDRESS_LOWER),
	    (0x1234567808080ULL >> 4) & 0xffffffffULL);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_PROGRAM_ADDRESS_UPPER),
	    0x1234567808080ULL >> 36);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_THREADS_X), 64);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_THREADS_Y), 4);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_THREADS_Z), 2);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_GRID_WIDTH), 0xfffffffeU);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_GRID_HEIGHT), 65535);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_GRID_DEPTH), 7);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_REGISTER_COUNT), 255);
	CHECK_EQ(qget(qmd, NVRM_QMD_F_BARRIER_COUNT), 16);
	/* 4097 bytes round up to 4352 = 34 units of 128 */
	CHECK_EQ(qget(qmd, NVRM_QMD_F_SHARED_SIZE), 4352 / 128);
	for (i = 0; i < k.ncbufs; i++) {
		unsigned idx = k.cbufs[i].index;
		uint64_t a = k.cbufs[i].va >> 6;

		CHECK_EQ(qget(qmd, NVRM_QMD_CBUF_VALID(idx)), 1);
		CHECK_EQ(qget(qmd, NVRM_QMD_CBUF_SIZE(idx)), k.cbufs[i].size / 16);
		CHECK_EQ(qget(qmd, NVRM_QMD_CBUF_ADDR_LOWER(idx)),
		    a & 0xffffffffULL);
		CHECK_EQ(qget(qmd, NVRM_QMD_CBUF_ADDR_UPPER(idx)), a >> 32);
	}
}
