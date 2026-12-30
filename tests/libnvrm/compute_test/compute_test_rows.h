/* SPDX-License-Identifier: BSD-2-Clause
 * Independent MW(hi:lo) decoder from Mesa's MIT NVIDIA class headers.
 * Read the actual first slot after the fake channel has signalled completion.
 */
#include "nvrm_chip.h"
#include "nvrm_compute_priv.h"
#include <class/clc5c0.h>
#include <class/clc6c0.h>
#include <class/clc7c0.h>
#include <class/clc9c0.h>
#include <class/clcbc0.h>

static uint64_t
wire_bits(const uint32_t *q, unsigned hi, unsigned lo)
{
	uint64_t v = 0;

	for (unsigned i = hi + 1; i > lo; i--)
		v = v * 2 + ((q[(i - 1) / 32] >> ((i - 1) % 32)) & 1U);
	return (v);
}

/* One field of a descriptor: its bits (hi, lo) in the raster layouts 2.2 and
 * 3.0 (clc3c0, clc6c0, clc7c0 and clc9c0qmd.h) and in the layout 4.0
 * (clcbc0qmd.h), whose header calls the raster size the grid size. */
struct wire_field {
	const char *name;
	unsigned short hi, lo, hi4, lo4;
};

static const struct wire_field wire_fields[] = {
	{ "QMD_VERSION", 583, 576, 583, 576 },
	{ "API_VISIBLE_CALL_LIMIT", 378, 378, 568, 568 },
	{ "CTA_RASTER_WIDTH", 415, 384, 1055, 1024 },
	{ "CTA_RASTER_HEIGHT", 431, 416, 1071, 1056 },
	{ "CTA_RASTER_DEPTH", 463, 448, 1103, 1088 },
	{ "SHARED_MEMORY_SIZE", 561, 544, 601, 584 },
	{ "MIN_SM_CONFIG_SHARED_MEM_SIZE", 568, 562, 613, 608 },
	{ "MAX_SM_CONFIG_SHARED_MEM_SIZE", 575, 569, 619, 614 },
	{ "TARGET_SM_CONFIG_SHARED_MEM_SIZE", 663, 657, 625, 620 },
	{ "CTA_THREAD_DIMENSION0", 607, 592, 1167, 1152 },
	{ "CTA_THREAD_DIMENSION1", 623, 608, 1183, 1168 },
	{ "CTA_THREAD_DIMENSION2", 639, 624, 1199, 1184 },
	{ "REGISTER_COUNT", 656, 648, 1208, 1200 },
	{ "PROGRAM_ADDRESS", 1584, 1536, 1272, 1216 },
	{ "CONSTANT_BUFFER_VALID(0)", 640, 640, 416, 416 },
	{ "CONSTANT_BUFFER_ADDR(0)", 1072, 1024, 1586, 1536 },
	{ "CONSTANT_BUFFER_SIZE(0)", 1087, 1075, 1599, 1587 },
};

/* The largest shared memory of an SM, in units of 4 KiB and one more:
 * 64, 164, 100 and 228 KiB. */
static uint64_t
wire_shared_max(uint32_t cls)
{
	return (cls == TURING_COMPUTE_A ? 17 : cls == AMPERE_COMPUTE_A ? 42 :
	    cls == HOPPER_COMPUTE_A ? 58 : 26);
}

static void
check_qmd(const uint32_t *q, uint32_t cls, uint64_t code, uint64_t cb)
{
	int tu = cls == TURING_COMPUTE_A, hopper = cls == HOPPER_COMPUTE_A;
	/* Fake device: 48 warps, two per block, 1 KiB each. Round the
	 * resident footprint up to the next power-of-two configuration. */
	unsigned target_kib = 8;
	while (target_kib < 48 / 2)
		target_kib *= 2;
	const uint64_t want[] = {
	    hopper ? 0x40 : tu ? 0x22 : 0x30, 1, 7, 5, 3, 1024,
	    tu ? 9 /* 32 KiB, the least of Turing */ : 3 /* 8 KiB */,
	    wire_shared_max(cls), target_kib / 4 + 1,
	    8, 4, 2, LK_NUM_GPRS, code, 1,
	    hopper ? cb >> 6 : cb, 3 /* 48 bytes in units of 16 */
	};
	unsigned hi = hopper ? 1215 : tu ? 959 : 767;

	_Static_assert(sizeof(want) / sizeof(want[0]) ==
	    sizeof(wire_fields) / sizeof(wire_fields[0]), "one value per field");
	for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
		const struct wire_field *f = &wire_fields[i];
		uint64_t got = hopper ? wire_bits(q, f->hi4, f->lo4) :
		    wire_bits(q, f->hi, f->lo);

		if (got != want[i])
			printf("class %#x: %s is wrong\n", cls, f->name);
		CHECK_EQ(got, want[i]);
	}
	CHECK_EQ(wire_bits(q, hi, hi - 4), 16); /* BARRIER_COUNT */
	CHECK_EQ(cb % 64, 0);
	if (!hopper)
		CHECK_EQ(wire_bits(q, 134, 134), 1); /* SM_GLOBAL_CACHING_ENABLE */
}

static void
check_slot(rig *r, uint32_t cls, uint64_t code)
{
	uint32_t q[NVRM_CS_QMD_MAX_DWORDS], pb[NVRM_CS_MAX_WORDS];
	uint64_t cb = r->cx->va + SLOT_CBUF_OFF;
	int hopper = cls == HOPPER_COMPUTE_A;

	CHECK_EQ(nvrm_mem_read(r->cx->mem, SLOT_QMD_OFF, q, sizeof(q)), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(r->cx->mem, SLOT_PB_OFF, pb, sizeof(pb)), NVRM_OK);
	CHECK_EQ(r->cx->row->qmd_bytes, hopper ? 384 : 256);
	check_qmd(q, cls, code, cb);
	CHECK_EQ(pb[1], cls);
	CHECK_EQ(((uint64_t)pb[3] << 32) | pb[4], hopper ? 1ULL << 32 : 0xfe000000U);
	CHECK_EQ(((uint64_t)pb[6] << 32) | pb[7], 0xff000000U);
	CHECK_EQ((pb[8] & 0x1fff) * 4, 0x21c);
	CHECK_EQ((pb[8] >> 16) & 0x1fff, 0x1011);
	CHECK_EQ((pb[9] & 0x1fff) * 4, 0x298);
	CHECK_EQ((uint64_t)pb[11] << 8, r->cx->va);
	CHECK_EQ((pb[12] & 0x1fff) * 4, cls == TURING_COMPUTE_A ? 0x2bc : 0x2c0);
	CHECK_EQ((pb[12] >> 16) & 0x1fff, 3);
}

static void
launch_row(uint32_t cls)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	kparams kp;
	rig r;

	setup();
	nvrm_fake_chan_compute_class(cls);
	CHECK(rig_up(&r));
	if (r.cx != NULL) {
		kp.target = r.data.va + TARGET_OFF;
		kp.value = PAYLOAD;
		lp = launch_params(&kp);
		lp.grid[0] = 7;
		lp.grid[1] = 5;
		lp.grid[2] = 3;
		lp.block[0] = 8;
		lp.block[1] = 4;
		lp.block[2] = 2;
		lp.shared_bytes = 1000;
		CHECK_EQ(nvrm_compute_kernel_create(r.cx, &p, &k), NVRM_OK);
		CHECK_EQ(nvrm_compute_launch(r.cx, k, &lp), NVRM_OK);
		CHECK_EQ(nvrm_compute_wait(r.cx, WAIT_NS), NVRM_OK);
		CHECK_EQ(data_word(&r), PAYLOAD);
		if (k != NULL)
			check_slot(&r, cls, k->va);
		nvrm_compute_kernel_destroy(k);
	}
	rig_down(&r);
	nvrm_fake_chan_compute_class(0);
	teardown();
}

static void
check_windows(uint32_t cls)
{
	nvrm_compute_desc d = good_desc(NULL);
	uint32_t q[NVRM_CS_QMD_MAX_DWORDS];
	int hopper = cls == HOPPER_COMPUTE_A;
	char err[160];

	d.code_va = 0xfe000000U;
	CHECK_EQ(nvrm_compute_qmd_build(cls, &d, q, sizeof(q), err, sizeof(err)),
	    hopper ? NVRM_OK : NVRM_E_RANGE);
	d.code_va = 1ULL << 32;
	CHECK_EQ(nvrm_compute_qmd_build(cls, &d, q, sizeof(q), err, sizeof(err)),
	    hopper ? NVRM_E_RANGE : NVRM_OK);
	d.code_va = LK_QMD_CODE_VA;
	d.cbufs[0].va = 0xff000000U;
	CHECK_EQ(nvrm_compute_qmd_build(cls, &d, q, sizeof(q), err, sizeof(err)),
	    NVRM_E_RANGE);
	CHECK(strstr(err, "windows") != NULL);
}

/* Choose exact configurations so rounding cannot hide a wrong limit. */
static void
check_residency(uint32_t cls, unsigned warps, unsigned threads, unsigned kib)
{
	nvrm_compute_desc d = good_desc(NULL);
	uint32_t q[NVRM_CS_QMD_MAX_DWORDS];
	unsigned blocks = warps / (threads / 32);
	unsigned lo = cls == HOPPER_COMPUTE_A ? 620 :
	    cls == CLASS_A || cls == CLASS_B ? 1175 : 657;

	d.block[0] = threads;
	d.smem_bytes = kib * 1024;
	CHECK_EQ(nvrm_compute_qmd_build(cls, &d, q, sizeof(q), NULL, 0), NVRM_OK);
	CHECK_EQ(wire_bits(q, lo + (cls == TURING_COMPUTE_A ? 6 : 5), lo),
	    blocks * kib / 4 + 1);
}

static void
check_small_limit(void)
{
	nvrm_compute_desc d = good_desc(NULL);
	uint32_t q[NVRM_CS_QMD_MAX_DWORDS];
	char err[160];

	d.smem_bytes = 64 * 1024;
	CHECK_EQ(nvrm_compute_qmd_build(TURING_COMPUTE_A, &d, q, sizeof(q),
	    err, sizeof(err)), NVRM_OK);
	CHECK_EQ(wire_bits(q, 561, 544), d.smem_bytes);
	d.smem_bytes++;
	CHECK_EQ(nvrm_compute_qmd_build(TURING_COMPUTE_A, &d, q, sizeof(q),
	    err, sizeof(err)), NVRM_E_RANGE);
	CHECK(strstr(err, "smem_bytes") != NULL);
}

/* An unserved chip must not hide the built-in rows from any lookup. */
static void
check_missing_row(void)
{
	static const nvrm_chip empty = { .dir = "empty" };
	char list[64];

	CHECK_EQ(nvrm_chip_register(&empty), 0);
	CHECK(nvrm_cs_family(0) == NULL);
	CHECK(nvrm_cs_class_find(CLASS_A) != NULL);
	CHECK_EQ(nvrm_cs_class_lowest(), TURING_COMPUTE_A);
	CHECK_EQ(nvrm_cs_class_highest(), CLASS_B);
	nvrm_cs_class_list(list, sizeof(list));
	CHECK(strstr(list, "0xc5c0") != NULL);
	nvrm_chip_unregister_all();
}

static void
test_compute_rows(void)
{
	unsigned n;
	const nvrm_chip *const *chips = nvrm_chip_list(&n);

	for (unsigned i = 0; i < n; i++) {
		CHECK(chips[i]->cs != NULL);
		for (unsigned j = 0; j < chips[i]->nfamilies; j++)
			CHECK(nvrm_cs_class_find(chips[i]->families[j].cls_compute)
			    == chips[i]->cs);
	}
	check_missing_row();
	check_small_limit();
	check_residency(TURING_COMPUTE_A, 32, 512, 16);
	check_residency(AMPERE_COMPUTE_A, 64, 1024, 50);
	check_residency(AMPERE_COMPUTE_B, 48, 768, 8);
	check_residency(ADA_COMPUTE_A, 48, 768, 8);
	check_residency(HOPPER_COMPUTE_A, 64, 1024, 50);
	check_residency(CLASS_A, 64, 1024, 8);
	check_residency(CLASS_B, 48, 768, 8);
	check_windows(TURING_COMPUTE_A);
	check_windows(AMPERE_COMPUTE_A);
	check_windows(AMPERE_COMPUTE_B);
	check_windows(ADA_COMPUTE_A);
	check_windows(HOPPER_COMPUTE_A);
	launch_row(TURING_COMPUTE_A);
	launch_row(AMPERE_COMPUTE_A);
	launch_row(AMPERE_COMPUTE_B);
	launch_row(ADA_COMPUTE_A);
	launch_row(HOPPER_COMPUTE_A);
}
