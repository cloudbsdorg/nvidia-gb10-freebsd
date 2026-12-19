/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Binary encodings of exact input and reference values. */
#define ONE 0x3f800000u
#define TWO 0x40000000u
#define THREE 0x40400000u
#define NEG_ONE 0xbf800000u
#define HALF_PAIR 0x3c003c00u
#define HALF_TWOS 0x40004000u
#define HALF_NEG 0xbc00bc00u
#define CHECK(call) do { \
	CUresult err = (call); \
	const char *name = "unknown"; \
	cuGetErrorName(err, &name); \
	printf("%s: %s\n", #call, name); \
	if (err != CUDA_SUCCESS) return (1); \
} while (0)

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

int
main(int argc, char **argv)
{
	enum { WARP_THREADS = 32, BUFFER_BYTES = 128, PTX_BYTES = 2048 };
	char text[PTX_BYTES];
	const struct exercise *test = NULL;
	CUdevice dev;
	CUcontext ctx;
	CUmodule module;
	CUfunction fn;
	CUdeviceptr ptr;
	void *params[] = { &ptr };
	uint32_t data[BUFFER_BYTES / sizeof(uint32_t)] = { 0 };

	if (argc != 2)
		return (1);
	for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++)
		if (strcmp(argv[1], cases[i].name) == 0)
			test = &cases[i];
	if (!test)
		return (1);
	data[0] = test->a;
	data[1] = test->b;
	int length = snprintf(text, sizeof(text), "%s%s%s",
	    ".version 8.8\n.target sm_120\n.address_size 64\n"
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
	CHECK(cuInit(0));
	CHECK(cuDeviceGet(&dev, 0));
	CHECK(cuCtxCreate(&ctx, 0, dev));
	CHECK(cuModuleLoadData(&module, text));
	CHECK(cuModuleGetFunction(&fn, module, "probe"));
	CHECK(cuMemAlloc(&ptr, sizeof(data)));
	CHECK(cuMemcpyHtoD(ptr, data, sizeof(data)));
	CHECK(cuLaunchKernel(fn, 1, 1, 1, WARP_THREADS, 1, 1, 0, NULL, params, NULL));
	CHECK(cuCtxSynchronize());
	CHECK(cuMemcpyDtoH(data, ptr, sizeof(data)));
	CHECK(cuMemFree(ptr));
	CHECK(cuModuleUnload(module));
	CHECK(cuCtxDestroy(ctx));
	printf("%s expected %#x received %#x\n", test->name, test->expected, data[2]);
	return (data[2] != test->expected);
}
