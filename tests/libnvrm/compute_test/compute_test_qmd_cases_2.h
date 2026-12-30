/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * compute_test_qmd_cases_2.h - 5 test cases: qmd_smem, wire, bad_text, ... of compute_test.  Included by compute_test.c, in order; not a file of its own.
 */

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
	CHECK(nvrm_cs_class_find(nvrm_cs_class_lowest()) != NULL);
	/* the last row serves two classes, exactly: not the ones between them */
	CHECK_EQ(nvrm_cs_class_lowest(), 0xc5c0U);	/* the list is ascending: the first */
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
		CHECK_STR(list, "0xc5c0, 0xc6c0, 0xc7c0, 0xc9c0, 0xcbc0, 0xcdc0, 0xcec0");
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
	n = row->launch_words(LK_CLASS, NVRM_SUBCH_COMPUTE, 0x1234500ULL, 0, NULL, w);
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
	    NVRM_CS_LAUNCH_NEW_CODE, NULL, w);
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
	"RANGE|lmem_bytes|lmem_bytes=524289",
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
	CHECK(strstr(err, "knows the classes 0xc5c0, 0xc6c0, 0xc7c0, 0xc9c0, 0xcbc0, 0xcdc0, 0xcec0") != NULL);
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
