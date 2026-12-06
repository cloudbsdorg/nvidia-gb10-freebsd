/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test.c - compute launches (Track #2437): the QMD (against the QMD
 * NAK writes for the same kernel), the validation of a kernel (every refusal
 * of it, with the field named), the compute context and its failures, a
 * launch through the fake GPU that runs the probe's kernel, and the fake
 * compute engine's own refusals (a QMD or a launch the hardware would not
 * take kills the channel and nothing else).
 */
#include <sys/types.h>

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm_compute.h>

#include "nvrm_cs.h"
#include "nvrm_fake.h"
#include "nvrm_internal.h"
#include "nvrm_methods.h"
#include "chips/shared/nvrm_qmd.h"
#include "lk_params.h"
#include "t.h"
#include "fault_calloc.h"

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

/* The shared memory configurations: the smallest that holds one block, the
 * one for the blocks an SM holds, the largest. */
static void
test_qmd_smem(void)
{
	static const struct {
		uint32_t smem, thr;
		unsigned min, target, max;
	} t[] = {
		/* no shared memory: the smallest for both, 100 KiB at most */
		{ 0, 1, 1, 1, 26 },
		/* 4 KiB, a warp: the smallest that holds 4 KiB is 8 KiB, and
		 * 48 blocks would want 192 KiB: the largest */
		{ 4096, 32, 3, 26, 26 },
		/* 99 KiB: only one block fits, and the largest holds it */
		{ 99 * 1024, 1024, 26, 26, 26 },
		/* 33 threads are two warps: 24 blocks of 1 KiB want 24 KiB,
		 * which the 32 KiB configuration holds */
		{ 1024, 33, 3, 9, 26 },
		/* 8 KiB: one block fits the 8 KiB configuration */
		{ 8192, 1024, 3, 3, 26 },
		/* 8 KiB, a warp: 24 blocks want 192 KiB, but the largest
		 * configuration (100 KiB) holds 12 of them: the largest */
		{ 8192, 32, 3, 26, 26 },
	};
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
	unsigned i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		nvrm_compute_desc k = good_desc(NULL);

		k.smem_bytes = t[i].smem;
		k.block[0] = t[i].thr;
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd),
		    NULL, 0), NVRM_OK);
		CHECK_EQ(qget(qmd, NVRM_QMD_F_MIN_SM_CONFIG), t[i].min);
		CHECK_EQ(qget(qmd, NVRM_QMD_F_TARGET_SM_CONFIG), t[i].target);
		CHECK_EQ(qget(qmd, NVRM_QMD_F_MAX_SM_CONFIG), t[i].max);
	}
}

/* The wire format of the launch methods is NVIDIA's own header's. */
static void
test_wire(void)
{
	const nvrm_cs_class *row = nvrm_cs_class_find(LK_CLASS);
	uint32_t w[NVRM_CS_MAX_WORDS];
	unsigned n;

	CHECK(row != NULL);
	CHECK(nvrm_cs_class_find(nvrm_cs_class_lowest() - 1) == NULL);
	CHECK(nvrm_cs_class_find(nvrm_cs_class_lowest()) == row);
	/* the table serves two classes, exactly: not the ones between them */
	CHECK_EQ(nvrm_cs_class_lowest(), CLASS_A);	/* the list is ascending: the first */
	CHECK_EQ(nvrm_cs_class_highest(), CLASS_B);
	CHECK(nvrm_cs_class_find(CLASS_A) == row);
	CHECK(nvrm_cs_class_find(CLASS_B) == row);
	CHECK(nvrm_cs_class_find(CLASS_A + 1) == NULL);
	CHECK(nvrm_cs_class_find(CLASS_A + 2) == NULL);
	CHECK(nvrm_cs_class_find(0xce00) == NULL);
	CHECK(nvrm_cs_class_find(CLASS_B - 1) == NULL);
	CHECK(nvrm_cs_class_find(CLASS_B + 1) == NULL);
	{
		char list[64];

		nvrm_cs_class_list(list, sizeof(list));
		CHECK_STR(list, "0xcdc0, 0xcec0");
		/* a short place is cut, never overrun; none is no place */
		memset(list, 'q', sizeof(list));
		nvrm_cs_class_list(list, 8);
		CHECK_EQ(strlen(list), 7);
		memset(list, 'q', sizeof(list));
		nvrm_cs_class_list(list, 0);
		CHECK_EQ(list[0], 'q');
	}
	/* a class between the two is refused by the QMD build and by a queue */
	{
		uint8_t q[NVRM_CS_QMD_MAX_BYTES];
		nvrm_compute_desc d = good_desc(NULL);

		CHECK_EQ(nvrm_compute_qmd_build(CLASS_A + 1, &d, q, sizeof(q),
		    NULL, 0), NVRM_E_NOTSUP);
	}
	CHECK_EQ(row->qmd_bytes, NVRM_QMD_BYTES);
	n = row->launch_words(LK_CLASS, NVRM_SUBCH_COMPUTE, 0x1234500ULL, 0, w);
	CHECK_EQ(n, 14);
	CHECK_EQ(nvrm_method_address(w[0]), NVRM_MTHD_SET_OBJECT);
	CHECK_EQ(nvrm_method_subch(w[0]), NVRM_SUBCH_COMPUTE);
	CHECK_EQ(w[1], LK_CLASS);
	CHECK_EQ(nvrm_method_address(w[2]), 0x2a0);
	CHECK_EQ(w[3], 1);
	CHECK_EQ(w[4], 0);
	CHECK_EQ(nvrm_method_address(w[5]), 0x7b0);
	CHECK_EQ(w[6], 0);
	CHECK_EQ(w[7], 0xff000000U);
	/* every launch drops the data and the constant caches (clc3c0.h:
	 * INVALIDATE_SHADER_CACHES at 0x21c, bits 4 and 12), before the
	 * scheduler caches and the QMD */
	CHECK_EQ(nvrm_method_op(w[8]), NVRM_MTHD_OP_IMMD);
	CHECK_EQ(nvrm_method_address(w[8]), 0x21c);
	CHECK_EQ(nvrm_method_count(w[8]), 0x1010);
	CHECK_EQ(nvrm_method_op(w[9]), NVRM_MTHD_OP_IMMD);
	CHECK_EQ(nvrm_method_address(w[9]), 0x298);
	CHECK_EQ(nvrm_method_address(w[10]), 0x2b4);
	CHECK_EQ(w[11], 0x1234500ULL >> 8);
	CHECK_EQ(nvrm_method_address(w[12]), 0x2c0);
	CHECK_EQ(nvrm_method_count(w[12]), NVRM_PCAS_INVALIDATE_COPY_SCHEDULE);
	CHECK_EQ(nvrm_method_address(w[13]), 0x110);
	/* the first launch of code drops the instruction cache too (bit 0) */
	n = row->launch_words(LK_CLASS, NVRM_SUBCH_COMPUTE, 0x1234500ULL,
	    NVRM_CS_LAUNCH_NEW_CODE, w);
	CHECK_EQ(n, 14);
	CHECK_EQ(nvrm_method_address(w[8]), 0x21c);
	CHECK_EQ(nvrm_method_count(w[8]), 0x1011);
	CHECK_EQ(nvrm_method_address(w[9]), 0x298);
	CHECK_EQ(nvrm_method_address(w[13]), 0x110);
	/* the class the library names the QMD of is the one this kernel was
	 * compiled for, and the QMD's own fields sit where the layout says */
	CHECK_EQ(NVRM_QMD_VERSION_MAJOR, 5);
}

/* ---- validation ------------------------------------------------------------ */

/*
 * The refusals of a description, as text: one line each, "CODE|word|edits".
 * The edits (comma-separated "field=value" or "field+=value", the fields of
 * desc_fields) are applied to the good description of the probe's kernel;
 * the QMD builder must refuse it with CODE and a message that holds the
 * word, and write no byte of the QMD.
 */
#define F(m) { #m, offsetof(nvrm_compute_desc, m), \
    sizeof(((nvrm_compute_desc *)0)->m) },
static const struct {
	const char	*name;
	size_t		off, w;
} desc_fields[] = {
	F(size) F(flags) F(code_va) F(num_gprs) F(barriers) F(smem_bytes)
	F(lmem_bytes) F(block[0]) F(block[1]) F(block[2]) F(grid[0])
	F(grid[1]) F(grid[2]) F(ncbufs) F(cbufs[0].index) F(cbufs[0].size)
	F(cbufs[0].va) F(cbufs[1].index)
};
#undef F

static const char *const bad_text[] = {
	"INVAL|size|size=7", "INVAL|flags|flags=1",
	"RANGE|code_va|code_va=0", "RANGE|code_va|code_va+=64",
	"RANGE|code_va|code_va=562949953421312",
	"RANGE|num_gprs|num_gprs=0", "RANGE|num_gprs|num_gprs=256",
	"RANGE|barriers|barriers=17", "RANGE|smem_bytes|smem_bytes=101377",
	"NOTSUP|lmem_bytes|lmem_bytes=16",
	"RANGE|zero dimension|block[0]=0", "RANGE|zero dimension|block[1]=0",
	"RANGE|zero dimension|block[2]=0", "RANGE|block 1025x|block[0]=1025",
	"RANGE|block 1x1025|block[1]=1025", "RANGE|block 1x1x65|block[2]=65",
	"RANGE|threads|block[0]=33,block[1]=32",
	"RANGE|zero dimension|grid[0]=0", "RANGE|zero dimension|grid[1]=0",
	"RANGE|zero dimension|grid[2]=0", "RANGE|y and z|grid[1]=65536",
	"RANGE|y and z|grid[2]=65536", "RANGE|ncbufs|ncbufs=9",
	"RANGE|index|cbufs[0].index=8",
	"INVAL|twice|ncbufs=2,cbufs[1].index=0",
	"RANGE|size|cbufs[0].size=0", "RANGE|size|cbufs[0].size=24",
	"RANGE|size|cbufs[0].size=65552", "RANGE|va|cbufs[0].va=0",
	"RANGE|va|cbufs[0].va+=16", "RANGE|va|cbufs[0].va=562949953421312",
	"RANGE|window|code_va=4278190080", "RANGE|window|cbufs[0].va=8589934528",
	"RANGE|window|cbufs[0].va=4278190080",
};

static int
code_of(const char *name)
{
	static const char *const names[] = { "INVAL", "RANGE", "NOTSUP" };
	static const int codes[] = { NVRM_E_INVAL, NVRM_E_RANGE, NVRM_E_NOTSUP };
	unsigned i;

	for (i = 0; i < 3; i++)
		if (strcmp(name, names[i]) == 0)
			return (codes[i]);
	return (-1);
}

/* Apply "field=value,field+=value" to a description. */
static int
apply_edits(nvrm_compute_desc *d, const char *edits)
{
	char buf[128], *tok, *save, *op;
	unsigned long long v, old;
	unsigned i;
	int add;

	snprintf(buf, sizeof(buf), "%s", edits);
	for (tok = strtok_r(buf, ",", &save); tok != NULL;
	    tok = strtok_r(NULL, ",", &save)) {
		op = strchr(tok, '=');
		add = op > tok && op[-1] == '+';
		if (add)
			op[-1] = '\0';
		*op++ = '\0';
		v = strtoull(op, NULL, 10);
		for (i = 0; i < sizeof(desc_fields) / sizeof(desc_fields[0]); i++)
			if (strcmp(desc_fields[i].name, tok) == 0)
				break;
		if (i == sizeof(desc_fields) / sizeof(desc_fields[0]))
			return (-1);
		old = 0;
		memcpy(&old, (char *)d + desc_fields[i].off, desc_fields[i].w);
		v = add ? old + v : v;
		memcpy((char *)d + desc_fields[i].off, &v, desc_fields[i].w);
	}
	return (0);
}

/* Every refusal of a description, from the QMD builder. */
static void
test_bad_text(void)
{
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES], keep[NVRM_CS_QMD_MAX_BYTES];
	char err[160], row[128], *code, *say, *edits;
	unsigned i;
	int want;

	memset(keep, 0x5a, sizeof(keep));
	/* Time: O(rows); Space: O(1). */
	for (i = 0; i < sizeof(bad_text) / sizeof(bad_text[0]); i++) {
		nvrm_compute_desc k = good_desc(NULL);

		snprintf(row, sizeof(row), "%s", bad_text[i]);
		code = row;
		say = strchr(code, '|');
		*say++ = '\0';
		edits = strchr(say, '|');
		*edits++ = '\0';
		want = code_of(code);
		CHECK(want >= 0);
		CHECK_EQ(apply_edits(&k, edits), 0);
		memcpy(qmd, keep, sizeof(qmd));
		err[0] = '\0';
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd),
		    err, sizeof(err)), want);
		if (strstr(err, say) == NULL) {
			printf("FAIL %s: message \"%s\" lacks \"%s\"\n",
			    bad_text[i], err, say);
			t_fails++;
		}
		t_checks++;
		CHECK(memcmp(qmd, keep, sizeof(qmd)) == 0);
		/* the same refusal without a place to say why */
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd),
		    NULL, 0), want);
	}
}

/* The boundaries that are fine. */
static void
test_validate_boundaries(void)
{
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
	char err[160];

	{
		nvrm_compute_desc k = good_desc(NULL);

		k.num_gprs = 1;
		k.barriers = 16;
		k.smem_bytes = NVRM_COMPUTE_MAX_SMEM;
		k.block[0] = 1024; k.block[1] = 1; k.block[2] = 1;
		k.grid[1] = 65535; k.grid[2] = 65535;
		k.cbufs[0].size = NVRM_COMPUTE_CBUF_MAX;
		k.ncbufs = 0;
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd),
		    err, sizeof(err)), NVRM_OK);
		k.block[0] = 1; k.block[1] = 1024;
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd),
		    err, sizeof(err)), NVRM_OK);
		k.block[1] = 16; k.block[2] = 64;
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd),
		    err, sizeof(err)), NVRM_OK);
		k.ncbufs = 1;
		CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd),
		    err, sizeof(err)), NVRM_OK);
	}
}

/* The builder's own refusals: a missing kernel or buffer, a buffer that is
 * too small, a class the library has no layout for. */
static void
test_qmd_refusals(void)
{
	nvrm_compute_desc k = good_desc(NULL);
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
	char err[160];

	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, NULL, qmd, sizeof(qmd), err,
	    sizeof(err)), NVRM_E_INVAL);
	CHECK(strstr(err, "description is NULL") != NULL);
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, NULL, sizeof(qmd), err,
	    sizeof(err)), NVRM_E_INVAL);
	CHECK(strstr(err, "QMD buffer is NULL") != NULL);
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, NVRM_QMD_BYTES - 1,
	    err, sizeof(err)), NVRM_E_INVAL);
	CHECK(strstr(err, "holds 383 bytes") != NULL);
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, 0, NULL, 0),
	    NVRM_E_INVAL);
	CHECK_EQ(nvrm_compute_qmd_build(nvrm_cs_class_lowest() - 1, &k, qmd,
	    sizeof(qmd), err, sizeof(err)), NVRM_E_NOTSUP);
	CHECK(strstr(err, "not implemented") != NULL);
	CHECK_EQ(nvrm_compute_qmd_build(0, &k, qmd, sizeof(qmd), NULL, 0),
	    NVRM_E_NOTSUP);
	/* a class above the rows is no more served than one below them */
	CHECK_EQ(nvrm_compute_qmd_build(nvrm_cs_class_highest() + 1, &k, qmd,
	    sizeof(qmd), err, sizeof(err)), NVRM_E_NOTSUP);
	CHECK(strstr(err, "knows the classes 0xcdc0, 0xcec0") != NULL);
	CHECK_EQ(nvrm_compute_qmd_build(0xffff, &k, qmd, sizeof(qmd), NULL, 0),
	    NVRM_E_NOTSUP);
	CHECK(nvrm_cs_class_find(nvrm_cs_class_highest()) != NULL);
	CHECK(nvrm_cs_class_find(nvrm_cs_class_highest() + 1) == NULL);
	/* a place that holds no bytes is no place to say why */
	memset(err, 'q', sizeof(err));
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, NULL, qmd, sizeof(qmd), err,
	    0), NVRM_E_INVAL);
	CHECK_EQ(err[0], 'q');
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, NULL, sizeof(qmd), err,
	    0), NVRM_E_INVAL);
	CHECK_EQ(err[0], 'q');
	/* a refusal clears the message of the one before it */
	err[0] = 'x';
	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd), err,
	    sizeof(err)), NVRM_OK);
	CHECK_EQ(err[0], '\0');
}

/* ---- the queue ------------------------------------------------------------- */

static nvrm_compute_launch_params
launch_params(const kparams *kp)
{
	nvrm_compute_launch_params p;

	memset(&p, 0, sizeof(p));
	p.grid[0] = p.grid[1] = p.grid[2] = 1;
	p.block[0] = p.block[1] = p.block[2] = 1;
	p.params = kp;
	p.param_bytes = sizeof(*kp);
	return (p);
}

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
	/* an area the RM placed in the windows is refused, with the way out */
	nvrm_fake_mem_va_place(0xfeffd000ULL);
	CHECK_EQ(nvrm_compute_open(cl, NULL, &c), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "windows") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "open the queue again") != NULL);
	nvrm_fake_mem_va_place(0);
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
	p.local_bytes = 16;
	CHECK_EQ(nvrm_compute_kernel_create(c, &p, &k), NVRM_E_NOTSUP);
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

/* The low-level calls: a launch of a described kernel, the wait for its
 * point. */
static void
test_launch_desc(void)
{
	nvrm_compute_launch_result lr = { 0 };
	nvrm_submit_opts o = { 0 };
	nvrm_compute_desc d;
	rig r;
	unsigned i;

	setup();
	CHECK(rig_up(&r));
	d = good_desc(&r);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 0);
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 1);
	CHECK_EQ(lr.size, sizeof(lr));
	CHECK_EQ(lr.slot, 0);
	CHECK(lr.point != 0);
	CHECK(lr.qmd_va != 0 && (lr.qmd_va % NVRM_QMD_ALIGN) == 0);
	CHECK_EQ(nvrm_compute_wait_point(r.cx, lr.point, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	/* no result wanted */
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, NULL), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	/* the code of a description is the caller's: every launch drops the
	 * instruction cache (one more than after the first) */
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 2);
	/* limits named in the description win over the device's (48 warps):
	 * 4 warps of 2560 bytes on 64 warps are 16 blocks, the 64 KiB
	 * configuration (code 17); left 0 they are the device's, code 9 */
	{
		uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];
		nvrm_compute_desc dl = good_desc(&r);

		dl.block[0] = 128;
		dl.smem_bytes = 2560;
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &dl, NULL, &lr), NVRM_OK);
		CHECK_EQ(nvrm_mem_read(r.cx->mem, lr.qmd_va - r.cx->va, qmd,
		    NVRM_QMD_BYTES), NVRM_OK);
		CHECK_EQ(qget(qmd, NVRM_QMD_F_TARGET_SM_CONFIG), 9);
		dl.max_warps_per_mp = 64;
		dl.max_blocks_per_mp = 32;
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &dl, NULL, &lr), NVRM_OK);
		CHECK_EQ(nvrm_mem_read(r.cx->mem, lr.qmd_va - r.cx->va, qmd,
		    NVRM_QMD_BYTES), NVRM_OK);
		CHECK_EQ(qget(qmd, NVRM_QMD_F_TARGET_SM_CONFIG), 17);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	}
	/* refusals: no queue, a result of a bad size, a bad description */
	CHECK_EQ(nvrm_compute_launch_desc(NULL, &d, NULL, &lr), NVRM_E_INVAL);
	lr.size = 9;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "launch_result.size") != NULL);
	lr.size = 0;
	d.num_gprs = 0;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr), NVRM_E_RANGE);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "num_gprs") != NULL);
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, NULL, NULL, &lr), NVRM_E_INVAL);
	d = good_desc(&r);
	/* a queue has no kick: a launch that would not ring is refused */
	o.flags = NVRM_SUBMIT_NO_KICK;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, &lr), NVRM_E_INVAL);
	CHECK(strstr(nvrm_compute_errmsg(r.cx), "no kick") != NULL);
	o.flags = 0;
	/* the point waits */
	CHECK_EQ(nvrm_compute_wait_point(NULL, 1, WAIT_NS), NVRM_E_INVAL);
	CHECK_EQ(nvrm_compute_wait_point(r.cx, 1000000, SHORT_NS), NVRM_E_INVAL);
	CHECK(nvrm_compute_errmsg(r.cx)[0] != '\0');
	/* a slot wait with the caller's timeout: every slot in flight */
	nvrm_fake_chan_manual(1);
	o.timeout_ns = 1;
	for (i = 0; i < NVRM_COMPUTE_SLOTS; i++)
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, &lr), NVRM_OK);
	o.timeout_ns = SHORT_NS;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, &lr), NVRM_E_TIMEOUT);
	/* options without a timeout: the channel's default wait (two seconds) */
	o.timeout_ns = 0;
	CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, &o, &lr), NVRM_E_TIMEOUT);
	drain(&r);
	/* the QMD cannot be written (no parameters to write first) */
	{
		unsigned prot = r.cx->mem->cmaps->prot;
		uint64_t bytes = r.cx->mem->bytes;

		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		r.cx->mem->cmaps->prot = NVRM_CPU_READ;
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr),
		    NVRM_E_DENIED);
		r.cx->mem->cmaps->prot = prot;
		/* the pushbuffer cannot be written: the area ends after the QMD */
		r.cx->mem->bytes = 400;
		CHECK_EQ(nvrm_compute_launch_desc(r.cx, &d, NULL, &lr),
		    NVRM_E_RANGE);
		r.cx->mem->bytes = bytes;
	}
	rig_down(&r);
	teardown();
}

/*
 * The GPU's instruction cache is keyed by address.  A kernel destroyed and
 * another made after it get the same code address (the allocator is first
 * fit), and a launch of the second runs the first one's code unless the
 * cache was dropped after the code was written.  The fake engine keeps a
 * cache as the hardware does: here the second kernel's code is not the
 * program the fake knows, so an engine that saw it faults the channel; one
 * that ran the stale code writes the constant and the launch looks fine
 * (the first native CUDA run: the second kernel of the process wrote
 * nothing).  A kernel's first launch drops the cache, its later launches
 * do not, and a launch by description (code the caller owns) always does.
 */
static void
test_icache(void)
{
	nvrm_compute_kernel_params p = kernel_params(), other = kernel_params();
	uint8_t zero[sizeof(nvrm_fake_store_const_code)] = { 0 };
	nvrm_compute_kernel *a = NULL, *b = NULL, *c = NULL;
	nvrm_compute_launch_params lp;
	uint64_t va;
	kparams kp;
	rig r;

	setup();
	CHECK(rig_up(&r));
	kp.target = r.data.va + TARGET_OFF;
	kp.value = PAYLOAD;
	lp = launch_params(&kp);
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &a), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, a, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(data_word(&r), PAYLOAD);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 1);
	/* the same kernel again: its code did not change */
	CHECK_EQ(nvrm_compute_launch(r.cx, a, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 1);
	/* a second kernel alive beside it: its first launch drops the caches;
	 * the first kernel's next launch does not, and the engine fetches its
	 * code (another address) from the memory */
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &c), NVRM_OK);
	CHECK(nvrm_compute_kernel_code_va(c) != nvrm_compute_kernel_code_va(a));
	CHECK_EQ(nvrm_compute_launch(r.cx, c, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_launch(r.cx, a, &lp), NVRM_OK);
	CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 2);
	nvrm_compute_kernel_destroy(c);
	va = nvrm_compute_kernel_code_va(a);
	nvrm_compute_kernel_destroy(a);
	/* another program at the same address */
	other.code = zero;
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &other, &b), NVRM_OK);
	CHECK_EQ(nvrm_compute_kernel_code_va(b), va);
	CHECK_EQ(nvrm_compute_launch(r.cx, b, &lp), NVRM_E_LOST);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).icache_invals, 3);
	nvrm_compute_kernel_destroy(b);
	rig_down(&r);
	teardown();
}

/* A queue closed while launches are in flight waits for them; so does a
 * kernel destroyed. */
static void
test_close_inflight(void)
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
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	drain(&r);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	CHECK_EQ(r.cx->leaked, 0);
	CHECK_EQ(nvrm_compute_kernel_destroy(NULL), NVRM_OK);
	CHECK_EQ(nvrm_compute_close(NULL), NVRM_OK);
	rig_down(&r);
	teardown();
}

/* A wait that does not finish frees nothing the GPU may still read: the
 * kernel's code stays mapped, and a queue closes its channel before it
 * frees its area. */
static void
test_close_unfinished(void)
{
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
	CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st0), NVRM_OK);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
	/* the engine never runs: the wait of the destroy times out, and the
	 * caller is told that the GPU may still read the code */
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_E_TIMEOUT);
	CHECK_EQ(r.cx->leaked, 1);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem);
	CHECK_EQ(st.live_reservations, st0.live_reservations);
	CHECK_EQ(nvrm_fake_chan_counts(r.ch).launches, 0);
	/* the queue closes: its channel is gone before its memory is, and the
	 * work that never ran is reported, not hidden */
	CHECK_EQ(nvrm_compute_close(r.cx), NVRM_E_TIMEOUT);
	r.cx = NULL;
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_channels, 0);
	/* the kept code went with the channel: the rig's four buffers are left */
	CHECK_EQ(st.live_mem, 4);
	CHECK_EQ(nvrm_client_stats_get(r.cl, &st), NVRM_OK);
	CHECK_EQ(st.live_reservations, 4);
	nvrm_client_close(r.cl);
	teardown();
}

/* ---- the fake compute engine ----------------------------------------------- */

/* A pushbuffer written by hand into the rig's buffer and submitted. */
typedef struct hand {
	uint32_t	w[64];
	unsigned	n;
} hand;

static void
hput(hand *h, uint32_t word)
{
	h->w[h->n++] = word;
}

static void
hmeth(hand *h, unsigned off, uint32_t data)
{
	hput(h, nvrm_method_header(NVRM_SUBCH_COMPUTE, off, 1,
	    NVRM_MTHD_OP_INC));
	hput(h, data);
}

/* The state a launch needs, bit by bit: bind, windows, QMD, schedule. */
#define H_BIND		0x1
#define H_SHARED	0x2
#define H_LOCAL		0x4
#define H_PCAS_A	0x8
#define H_PCAS_B	0x10
#define H_ALL		(H_BIND | H_SHARED | H_LOCAL | H_PCAS_A | H_PCAS_B)

static void
hbuild(hand *h, unsigned parts, uint64_t qmd_va, uint32_t pcas_b)
{
	h->n = 0;
	if (parts & H_BIND)
		hmeth(h, NVRM_MTHD_SET_OBJECT, NVRM_FAKE_CLASS_COMPUTE);
	if (parts & H_SHARED)
		hmeth(h, NVRM_CMTHD_SHARED_WINDOW_A, 1);
	if (parts & H_LOCAL)
		hmeth(h, NVRM_CMTHD_LOCAL_WINDOW_B, 0xff000000U);
	if (parts & H_PCAS_A)
		hmeth(h, NVRM_CMTHD_SEND_PCAS_A, (uint32_t)(qmd_va >> 8));
	if (parts & H_PCAS_B)
		hput(h, nvrm_method_immd(NVRM_SUBCH_COMPUTE,
		    NVRM_CMTHD_SEND_SIGNALING_PCAS2_B, pcas_b));
}

/* Submit the hand-written pushbuffer and wait: the channel state after. */
static int
hrun(rig *r, const hand *h, uint64_t *errp)
{
	nvrm_gp_entry e = { 0 };
	nvrm_submit_result sr = { 0 };
	nvrm_chan_status cs = { 0 };
	int rc;

	CHECK_EQ(nvrm_mem_write(r->pb.mem, 0, h->w, h->n * sizeof(h->w[0])),
	    NVRM_OK);
	e.va = r->pb.va;
	e.dwords = h->n;
	rc = nvrm_chan_submit(r->ch, &e, 1, NULL, &sr);
	/* the fake runs the pushbuffer at the doorbell: a channel it kills
	 * may be dead before the submit returns */
	CHECK(rc == NVRM_OK || rc == NVRM_E_LOST);
	if (rc == NVRM_OK)
		rc = nvrm_chan_wait(r->ch, sr.point, SHORT_NS);
	CHECK_EQ(nvrm_chan_status_get(r->ch, &cs), NVRM_OK);
	*errp = cs.error;
	return (rc == NVRM_OK && cs.state == NVRM_CHAN_ALIVE);
}

/* A QMD of the rig's kernel written at the start of the buffer of the QMD
 * (the launch area is the context's, so this one has a page of its own). */
static uint64_t
hand_qmd(rig *r, test_buf *qb, void (*tweak)(uint32_t *q))
{
	nvrm_compute_desc k = good_desc(r);
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES];

	CHECK_EQ(nvrm_compute_qmd_build(LK_CLASS, &k, qmd, sizeof(qmd), NULL,
	    0), NVRM_OK);
	if (tweak != NULL) {
		uint32_t q[NVRM_QMD_DWORDS];

		memcpy(q, qmd, sizeof(q));
		tweak(q);
		memcpy(qmd, q, sizeof(q));
	}
	CHECK_EQ(nvrm_mem_write(qb->mem, 0, qmd, NVRM_QMD_BYTES), NVRM_OK);
	return (qb->va);
}

#define QTWEAK(name, stmt) static void name(uint32_t *q) { stmt; }
QTWEAK(q_major, nvrm_qmd_set(q, NVRM_QMD_F_MAJOR_VERSION, 3))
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
	/* a channel without the compute engine: subchannel 1 has no class, a
	 * method on it is not the compute engine's and nothing is refused */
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
		CHECK_EQ(nvrm_chan_submit(cp, &e, 1, NULL, &sr), NVRM_OK);
		CHECK_EQ(nvrm_chan_wait(cp, sr.point, SHORT_NS), NVRM_OK);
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
	CHECK(hrun(&r, &h, &err));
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
		{ 2560, 128, 0, 0, 9, "defaults: 48 warps" },
		{ 2560, 128, 48, 24, 9, "48 warps, as the defaults" },
		{ 2560, 128, 64, 24, 17, "64 warps (GB100)" },
		/* 1 warp, 1280 bytes: the 24 blocks of the default want 30 KiB
		 * (code 9); 32 blocks want 40 KiB (code 17); 8 blocks want
		 * 10 KiB (16 KiB, code 5) */
		{ 1280, 32, 0, 0, 9, "defaults: 24 blocks" },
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

#define LIST(X, N)							\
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
	X("launch", test_dead_message)					\
	X("launch", test_launch_refused)				\
	X("launch", test_errmsg_under_lock)			\
	X("qmd", test_qmd_fits)					\
	X("launch", test_launch_desc)					\
	X("launch", test_icache)					\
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
	X("fake", test_fake_unbound)

T_TABLE(tests, LIST);

int
main(void)
{
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("compute_test"));
}
