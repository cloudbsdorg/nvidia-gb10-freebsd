/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_PTX_LOWER_OPS_H
#define CUDA_NATIVE_PTX_LOWER_OPS_H

enum operation { MIX_ADD, MIX_SUB, LANE, TRANSPOSE, PACK, PACK_FP8, UNPACK_FP8,
    PACK_FP4, PACK_SCALE, UNPACK_SCALE, TF32,
    HALF_ARITH, HALF_MIN, HALF_MAX, HALF_NEG, HALF_ABS,
    ABS, CNOT, POPC, CLZ, BREV, COPYSIGN };
enum width { BYTE = 8, HALF = 16, WORD = 32, DOUBLE_WORD = 64 };
struct instruction {
	const char *opcode;
	enum operation op;
	enum width bits;
};

#define UNARY(name, operation, type, width) \
	{ .opcode = name "." type, .op = operation, .bits = width }
#define BOTH(name, op, type) \
	UNARY(name, op, type "32", WORD), \
	UNARY(name, op, type "64", DOUBLE_WORD)
#define HALF_FORMS(name, op) \
	UNARY(name, op, "f16", HALF), UNARY(name, op, "bf16", HALF), \
	UNARY(name, op, "f16x2", WORD), UNARY(name, op, "bf16x2", WORD)
static const struct instruction instructions[] = {
	UNARY("add.f32", MIX_ADD, "f16", WORD),
	UNARY("add.f32", MIX_ADD, "bf16", WORD),
	UNARY("sub.f32", MIX_SUB, "f16", WORD),
	UNARY("sub.f32", MIX_SUB, "bf16", WORD),
	UNARY("cvt.rn.satfinite.e2m1x2", PACK_FP4, "f32", BYTE),
	UNARY("cvt.rp.satfinite.ue8m0x2", PACK_SCALE, "f32", HALF),
	UNARY("cvt.rz.satfinite.ue8m0x2", PACK_SCALE, "f32", HALF),
	UNARY("cvt.rn.bf16x2", UNPACK_SCALE, "ue8m0x2", WORD),
	UNARY("cvt.rn.satfinite.e4m3x2", PACK_FP8, "f32", HALF),
	UNARY("cvt.rn.satfinite.e5m2x2", PACK_FP8, "f32", HALF),
	UNARY("cvt.rn.f16x2", UNPACK_FP8, "e4m3x2", WORD),
	UNARY("cvt.rn.f16x2", UNPACK_FP8, "e5m2x2", WORD),
	UNARY("cvt.rn.f16x2", PACK, "f32", WORD),
	UNARY("cvt.rn.bf16x2", PACK, "f32", WORD),
	UNARY("cvt.rna.tf32", TF32, "f32", WORD),
	HALF_FORMS("add", HALF_ARITH),
	HALF_FORMS("add.rn", HALF_ARITH),
	HALF_FORMS("sub", HALF_ARITH),
	HALF_FORMS("sub.rn", HALF_ARITH),
	HALF_FORMS("mul", HALF_ARITH),
	HALF_FORMS("mul.rn", HALF_ARITH),
	HALF_FORMS("min", HALF_MIN),
	HALF_FORMS("max", HALF_MAX),
	HALF_FORMS("neg", HALF_NEG),
	HALF_FORMS("abs", HALF_ABS),
	UNARY("movmatrix.sync.aligned.m8n8.trans", TRANSPOSE, "b16", WORD),
	UNARY("mov", LANE, "u32", WORD),
	UNARY("abs", ABS, "s16", HALF),
	BOTH("abs", ABS, "s"),
	UNARY("cnot", CNOT, "b32", WORD),
	BOTH("popc", POPC, "b"),
	BOTH("clz", CLZ, "b"),
	BOTH("brev", BREV, "b"),
	BOTH("copysign", COPYSIGN, "f")
};

#undef HALF_FORMS
#undef BOTH
#undef UNARY
#endif
