/*
 * gen_store_const.c - NAK (our Mesa fork) writes the QMD of a small kernel, for the
 * golden QMD of the tests (regen.sh).  The kernel here only has to have the registers
 * of the probe's kernel (regen.sh checks that they agree): one thread loads a 64-bit
 * address and a 32-bit value from constant buffer 0 (offsets 0 and 8) and stores the
 * value to the address.  The probe's own kernel is PTX, compiled by nvptx-compile.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nir.h"
#include "nir_builder.h"
#include "nak.h"
#include "nv_device_info.h"
#include "util/ralloc.h"

/* The two tables the driver supplies; a compute kernel reads neither. */
const struct nak_constant_offset_info nak_const_offsets_base = { 0 };
const struct nak_constant_offset_info nak_const_offsets_turing_graphics = { 0 };

int main(int argc, char **argv)
{
	struct nv_device_info dev;
	unsigned sm = argc > 1 ? (unsigned)atoi(argv[1]) : 120;
	unsigned cls = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 0) : 0xcec0;

	memset(&dev, 0, sizeof(dev));
	dev.type = NV_DEVICE_TYPE_DIS;
	dev.sm = sm;
	dev.cls_compute = cls;
	dev.max_warps_per_mp = 48;
	dev.mp_per_tpc = 2;
	dev.max_smem_per_wg_kB = 99;
	dev.sm_smem_sizes_kB[0] = 0; dev.sm_smem_sizes_kB[1] = 8; dev.sm_smem_sizes_kB[2] = 16;
	dev.sm_smem_sizes_kB[3] = 32; dev.sm_smem_sizes_kB[4] = 64; dev.sm_smem_sizes_kB[5] = 100;
	dev.sm_smem_size_count = 6;
	struct nak_compiler *nak = nak_compiler_create(&dev);
	if (!nak) { fprintf(stderr, "nak_compiler_create failed\n"); return 1; }

	nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_COMPUTE,
	    nak_nir_options(nak), "store_const");
	b.shader->info.workgroup_size[0] = 1;
	b.shader->info.workgroup_size[1] = 1;
	b.shader->info.workgroup_size[2] = 1;
	nir_def *addr = nir_ldc_nv(&b, 1, 64, nir_imm_int(&b, 0), nir_imm_int(&b, 0),
	    .align_mul = 8, .align_offset = 0);
	nir_def *val = nir_ldc_nv(&b, 1, 32, nir_imm_int(&b, 0), nir_imm_int(&b, 0),
	    .align_mul = 4, .align_offset = 0, .base = 8);
	nir_store_global(&b, val, addr, .write_mask = 1, .align_mul = 4);

	nak_preprocess_nir(b.shader, nak);
	nak_postprocess_nir(b.shader, nak, 0, NULL, false);
	struct nak_shader_bin *bin = nak_compile_shader(b.shader, true, nak, 0, NULL, false);
	if (!bin) { fprintf(stderr, "nak_compile_shader failed\n"); return 1; }
	fprintf(stderr, "sm %u cls 0x%x: code_size %u num_gprs %u num_control_barriers %u slm %u crs %u\n",
	    sm, cls, bin->code_size, bin->info.num_gprs, bin->info.num_control_barriers,
	    bin->info.slm_size, bin->info.crs_size);
	if (bin->asm_str) fprintf(stderr, "%s\n", bin->asm_str);
	fwrite(bin->code, 1, bin->code_size, stdout);

	/*
	 * The launches whose QMD NAK writes: the shared memory, the block, the
	 * grid, the barriers and the constant buffers vary.  Constant buffer i
	 * has index i, 16 * (i + 1) bytes and the address 0x2000000 + 0x1000 * i.
	 */
	static const struct {
		uint32_t smem, block[3], grid[3], barriers, ncbufs;
	} cases[] = {
		{ 0, { 1, 1, 1 }, { 1, 1, 1 }, 0, 1 },
		{ 4096, { 32, 1, 1 }, { 3, 2, 1 }, 0, 1 },
		{ 99 * 1024, { 1024, 1, 1 }, { 1, 1, 1 }, 0, 1 },
		{ 1024, { 33, 1, 1 }, { 7, 1, 1 }, 2, 1 },
		{ 8192, { 16, 8, 2 }, { 5, 6, 7 }, 16, 2 },
		{ 0, { 64, 4, 2 }, { 1, 1, 1 }, 0, 3 },
	};
	uint32_t sz = nak_qmd_size_B(&dev);
	FILE *f = fopen("qmd.bin", "wb"), *c = fopen("cases.txt", "w");
	unsigned n, i;

	for (n = 0; n < sizeof(cases) / sizeof(cases[0]); n++) {
		struct nak_qmd_info qi;
		struct nak_shader_info info = bin->info;
		uint8_t qmd[NAK_MAX_QMD_SIZE_B];

		memset(&qi, 0, sizeof(qi));
		qi.addr = 0x1000000;
		qi.smem_size = cases[n].smem;
		for (i = 0; i < 3; i++) {
			qi.global_size[i] = cases[n].grid[i];
			info.cs.local_size[i] = cases[n].block[i];
		}
		info.num_control_barriers = cases[n].barriers;
		qi.num_cbufs = cases[n].ncbufs;
		for (i = 0; i < cases[n].ncbufs; i++) {
			qi.cbufs[i].index = i;
			qi.cbufs[i].size = 16 * (i + 1);
			qi.cbufs[i].addr = 0x2000000 + 0x1000 * i;
		}
		memset(qmd, 0, sizeof(qmd));
		nak_fill_qmd(&dev, &info, &qi, qmd, sz);
		fwrite(qmd, 1, sz, f);
		fprintf(c, "%u %u %u %u %u %u %u %u %u\n", cases[n].smem,
		    cases[n].block[0], cases[n].block[1], cases[n].block[2],
		    cases[n].grid[0], cases[n].grid[1], cases[n].grid[2],
		    cases[n].barriers, cases[n].ncbufs);
	}
	fclose(f);
	fclose(c);
	return 0;
}
