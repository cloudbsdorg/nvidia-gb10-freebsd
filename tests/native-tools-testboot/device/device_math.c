/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "device_math.h"

/* Binary encodings of exact input and reference values. */
#define ONE 0x3f800000u
#define TWO 0x40000000u
#define THREE 0x40400000u
#define NEG_ONE 0xbf800000u
#define HALF_PAIR 0x3c003c00u
#define HALF_TWOS 0x40004000u
#define HALF_NEG 0xbc00bc00u

int
device_load(const char *ptx, CUcontext *ctx, CUmodule *module, CUfunction *fn)
{
	CUdevice dev;
	char target[DEVICE_TARGET_TEXT];
	const char *loaded = device_ptx_text(ptx, target, sizeof(target));

	if (loaded == NULL)
		return (1);
	CHECK(cuInit(0));
	CHECK(cuDeviceGet(&dev, 0));
	CHECK(cuCtxCreate(ctx, 0, dev));
	CHECK(cuModuleLoadData(module, loaded));
	CHECK(cuModuleGetFunction(fn, *module, "probe"));
	return (0);
}

int
device_launch(CUfunction fn, unsigned threads, void **params)
{
	CHECK(cuLaunchKernel(fn, 1, 1, 1, threads, 1, 1, 0, NULL, params, NULL));
	CHECK(cuCtxSynchronize());
	return (0);
}

int
device_unload(CUmodule module, CUcontext ctx)
{
	CHECK(cuModuleUnload(module));
	CHECK(cuCtxDestroy(ctx));
	return (0);
}

struct exercise {
	const char *name, *code;
	uint32_t a, b, expected;
};

#define CASE(label, text, x, y, answer) \
	{ .name = label, .code = text, .a = x, .b = y, .expected = answer }

static const struct exercise cases[] = {
	CASE("sign", "copysign.f32 %d,%a,%b;", NEG_ONE, TWO, TWO | (1u << 31)),
	CASE("add", "add.f16x2 %d,%a,%b;", HALF_PAIR, HALF_PAIR, HALF_TWOS),
	CASE("sub", "sub.f16x2 %d,%a,%b;", HALF_TWOS, HALF_PAIR, HALF_PAIR),
	CASE("mul", "mul.rn.f16x2 %d,%a,%b;", HALF_PAIR, HALF_TWOS, HALF_TWOS),
	CASE("neg", "neg.f16x2 %d,%a;", HALF_PAIR, 0, HALF_NEG),
	CASE("abs", "abs.f16x2 %d,%a;", HALF_NEG, 0, HALF_PAIR),
	CASE("min", "min.f16x2 %d,%a,%b;", HALF_TWOS, HALF_PAIR, HALF_PAIR),
	CASE("max", "max.f16x2 %d,%a,%b;", HALF_PAIR, HALF_TWOS, HALF_TWOS),
	CASE("mxadd", "add.f32.f16 %d,%h,%b;", HALF_PAIR, TWO, THREE),
	CASE("mxsub", "sub.f32.f16 %d,%h,%b;", HALF_PAIR, TWO, NEG_ONE),
	CASE("mxfma", "fma.f32.f16 %d,%h,%h,%b;", HALF_PAIR, TWO, THREE),
	CASE("shift", "mov.u32 %d,1;shf.r.wrap.b32 %d,%a,%b,%d;", 2, 0, 1),
	CASE("permute", "mov.u32 %d,0x3210;prmt.b32 %d,%a,%b,%d;", ONE, TWO, ONE),
	CASE("pack", "cvt.rn.f16x2.f32 %d,%a,%b;", ONE, ONE, HALF_PAIR),
	CASE("fp8", "cvt.rn.satfinite.e4m3x2.f32 %h,%a,%b;"
	    "cvt.rn.f16x2.e4m3x2 %d,%h;", ONE, ONE, HALF_PAIR),
	CASE("fp4", "cvt.rn.satfinite.e2m1x2.f32 %q,%a,%b;"
	    "cvt.u32.u8 %d,%q;", ONE, ONE, 0x22),
	CASE("tf32", "cvt.rna.tf32.f32 %d,%a;", ONE + 1, 0, ONE),
	CASE("hints", "griddepcontrol.wait;prefetch.global.L1 [%rd];"
	    "applypriority.global.L2::evict_normal [%rd],128;"
	    "mov.b32 %d,%a;griddepcontrol.launch_dependents;", ONE, TWO, ONE),
	CASE("transpose", "movmatrix.sync.aligned.m8n8.trans.b16 %d,%a;",
	    HALF_PAIR, 0, HALF_PAIR),
	CASE("store", "mov.u64 %addr,tiles;cvt.u32.u64 %s,%addr;stmatrix.sync.aligned.m8n8.x1.shared.b16 [%s],{%a};"
	    "bar.sync 0;ld.shared.b32 %d,[%addr];", HALF_PAIR, 0, HALF_PAIR),
};

/*
 * The exercises that exist for one generation only: on a card whose target is below the first one they are skipped by name (device_requires)
 * and not failed.  Matched by the start of the name; the first row that fits is the one.  Everything else runs on every target the compiler
 * knows, and the compiler refuses an instruction form the target lacks with a message that names it.
 */
enum { SM_AMPERE = 80, SM_ADA = 89, SM_HOPPER = 90, SM_VOLTA = 70, SM_BLACKWELL_10 = 100, SM_BLACKWELL_12 = 120 };

static const struct {
	const char *prefix;
	int min_sm;
	const char *why;
} generations[] = {
	{ "hints", SM_HOPPER, "griddepcontrol is a Hopper instruction" },
	{ "pack", SM_AMPERE, "cvt to f16x2 and bf16x2 from f32 is an Ampere form" },
	{ "fp8", SM_ADA, "cvt to e4m3x2 and e5m2x2 is an Ada form" },
	{ "fp4", SM_BLACKWELL_10, "cvt to e2m1x2 is a form of compute capability 10 and 12" },
	{ "scalar_redux", SM_AMPERE, "redux.sync is an Ampere instruction" },
	{ "mma_bf16", SM_AMPERE, "mma with BF16 operands is an Ampere form" },
	{ "mma_tf32", SM_AMPERE, "mma with TF32 operands is an Ampere form" },
	{ "mma_fp8", SM_ADA, "mma with FP8 operands is an Ada form" },
	{ "mma_", SM_BLACKWELL_12, "the f8f6f4, FP4 and block scaled mma kinds are forms of compute capability 12" },
	{ "sys", SM_VOLTA, "atom.sys and ld.acquire.sys need the memory model of Volta" },
};

/* Skip the exercise by name when it is not one of this card's generation (the program ends with DEVICE_SKIPPED). */
static void
require_generation(const char *name)
{
	device_requires(name, DEVICE_BASE_SM, "the text is written for the targets of the chip tables from sm_75 up");
	for (size_t i = 0; i < sizeof(generations) / sizeof(*generations); i++)
		if (strncmp(name, generations[i].prefix, strlen(generations[i].prefix)) == 0) {
			device_requires(name, generations[i].min_sm, generations[i].why);
			return;
		}
}

int
main(int argc, char **argv)
{
	enum { WARP_THREADS = 32, BUFFER_BYTES = 128, PTX_BYTES = 2048 };
	char text[PTX_BYTES];
	const struct exercise *test = NULL;
	CUcontext ctx;
	CUmodule module;
	CUfunction fn;
	CUdeviceptr ptr;
	void *params[] = { &ptr };
	uint32_t data[BUFFER_BYTES / sizeof(uint32_t)] = { 0 };

	if (argc == 3 && strcmp(argv[2], "--ptx") == 0)
		return ((scalar_dump(argv[1]) != 0 && coherence_dump(argv[1]) != 0));
	if (argc != 2)
		return (1);
	if (strcmp(argv[1], "scalar_selftest") != 0)
		require_generation(argv[1]);
	for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++)
		if (strcmp(argv[1], cases[i].name) == 0)
			test = &cases[i];
	if (!test) {
		int status = scalar_exercise(argv[1]);

		if (status < 0)
			status = warp_exercise(argv[1]);
		if (status < 0)
			status = coherence_exercise(argv[1]);

		if (status < 0) {
			fprintf(stderr, "device_math: unknown exercise %s; the names are:\n",
			    argv[1]);
			for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++)
				fprintf(stderr, "%s\n", cases[i].name);
			warp_names(stderr);
			scalar_names(stderr);
			coherence_names(stderr);
		}
		return (status != 0);
	}
	data[0] = test->a;
	data[1] = test->b;
	int length = snprintf(text, sizeof(text), "%s%s%s",
	    ".version 8.8\n.target sm_120a\n.address_size 64\n"
	    ".visible .entry probe(.param .u64 ptr) {\n"
	    ".reg .b64 %rd; .reg .b64 %addr; .reg .b32 %a; .reg .b32 %b; .reg .b32 %d; .reg .b32 %s; .reg .b16 %h; .reg .b8 %q;\n"
	    ".reg .pred %skip; .shared .align 16 .b8 tiles[128];\n"
	    "ld.param.u64 %rd,[ptr];ld.global.b32 %a,[%rd];"
	    "ld.global.b32 %b,[%rd+4];ld.global.b16 %h,[%rd];\n",
	    test->code,
	    "\nmov.u32 %s,%tid.x;setp.ne.u32 %skip,%s,0;@%skip bra done;"
	    "st.global.b32 [%rd+8],%d;done: ret;}\n");
	if (length < 0 || (size_t)length >= sizeof(text))
		return (1);
	if (device_load(text, &ctx, &module, &fn) != 0)
		return (1);
	CHECK(cuMemAlloc(&ptr, sizeof(data)));
	CHECK(cuMemcpyHtoD(ptr, data, sizeof(data)));
	if (device_launch(fn, WARP_THREADS, params) != 0)
		return (1);
	CHECK(cuMemcpyDtoH(data, ptr, sizeof(data)));
	CHECK(cuMemFree(ptr));
	if (device_unload(module, ctx) != 0)
		return (1);
	printf("%s expected %#x received %#x\n", test->name, test->expected, data[2]);
	return (data[2] != test->expected);
}
