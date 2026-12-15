/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_saxpy_ptx.h - the saxpy kernel (out[i] = a * in[i] + b, one thread per
 * element) as PTX text, for the probes that launch it: cuda_launch_probe and
 * cuda_stream_vmm_probe.  The .target line says sm_120; a probe rewrites it to
 * the target of its run.
 */
#ifndef CUDA_SAXPY_PTX_H_
#define CUDA_SAXPY_PTX_H_

/* The byte offsets of the parameters in the packed parameter buffer of a
 * launch (the .param list below, each at its natural alignment): the output
 * pointer, the input pointer, a, b and the element count. */
#define SAXPY_PARAM_OUT	0
#define SAXPY_PARAM_IN	8
#define SAXPY_PARAM_A	16
#define SAXPY_PARAM_B	20
#define SAXPY_PARAM_N	24

static const char saxpy_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n\n"
    ".visible .entry saxpy(\n"
    "\t.param .u64 saxpy_param_0,\n\t.param .u64 saxpy_param_1,\n"
    "\t.param .f32 saxpy_param_2,\n\t.param .f32 saxpy_param_3,\n"
    "\t.param .u32 saxpy_param_4\n)\n{\n"
    "\t.reg .pred %p<2>;\n\t.reg .b32 %r<6>;\n\t.reg .f32 %f<5>;\n"
    "\t.reg .b64 %rd<8>;\n\n"
    "\tld.param.u64 %rd1, [saxpy_param_0];\n"
    "\tld.param.u64 %rd2, [saxpy_param_1];\n"
    "\tld.param.f32 %f1, [saxpy_param_2];\n"
    "\tld.param.f32 %f2, [saxpy_param_3];\n"
    "\tld.param.u32 %r1, [saxpy_param_4];\n"
    "\tmov.u32 %r2, %ctaid.x;\n\tmov.u32 %r3, %ntid.x;\n"
    "\tmov.u32 %r4, %tid.x;\n\tmad.lo.s32 %r5, %r2, %r3, %r4;\n"
    "\tsetp.ge.u32 %p1, %r5, %r1;\n\t@%p1 bra DONE;\n"
    "\tcvta.to.global.u64 %rd3, %rd2;\n\tcvta.to.global.u64 %rd4, %rd1;\n"
    "\tmul.wide.u32 %rd5, %r5, 4;\n"
    "\tadd.s64 %rd6, %rd3, %rd5;\n\tadd.s64 %rd7, %rd4, %rd5;\n"
    "\tld.global.f32 %f3, [%rd6];\n"
    "\tmad.rn.f32 %f4, %f1, %f3, %f2;\n"
    "\tst.global.f32 [%rd7], %f4;\n"
    "DONE:\n\tret;\n}\n";

#endif /* CUDA_SAXPY_PTX_H_ */
