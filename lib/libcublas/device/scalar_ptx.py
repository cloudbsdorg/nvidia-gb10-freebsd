#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Compile the native BLAS kernels with the scalar PTX subset."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile


def split_memory(match):
    op, space, lanes, width, operands = match.groups()
    vector = re.search(r"\{([^}]+)\}", operands)
    address = re.search(r"\[([%\w]+)(?:\+(-?\d+))?\]", operands, re.ASCII)
    if not vector or not address:
        raise ValueError("unsupported vector operands")
    registers = vector[1].split(", ")
    if len(registers) != int(lanes):
        raise ValueError("wrong vector length")
    parts = []
    for i, reg in enumerate(registers):
        delta = int(address[2] or 0) + i * (int(width) // 8)
        suffix = f"+{delta}" if delta or op == "ld" else ""
        ptr = f"[{address[1]}{suffix}]"
        args = f"{reg}, {ptr}" if op == "ld" else f"{ptr}, {reg}"
        parts.append(f"{op}.{space}.b{width} {args};")
    return ("\n\t" if op == "ld" else " ").join(parts)


def split_pair(match):
    width, low, high, src = match.groups()
    half = int(width) // 2
    tmp = f"%cb_high{width}"
    extract = "" if low == "_" else f"cvt.u{half}.u{width} {low}, {src};"
    if high == "_":
        return extract
    return (f"{{ .reg .b{width} {tmp}; {extract} "
            f"shr.u{width} {tmp}, {src}, {half}; "
            f"cvt.u{half}.u{width} {high}, {tmp}; }}")


def absolute(match):
    width, dest, src = match.groups()
    magnitude = (1 << (int(width) - 1)) - 1
    return f"and.b{width} {dest}, {src}, {magnitude:#x};"


# The conversion of the literal null to a shared address that clang writes for `array != NULL` where the array is a __shared__
# array (cublas_matinv.cu: the pivots of cb_lu_factor_matrix are tested against NULL): `mov.b64 %n, 0; cvta.to.shared.u64 %c, %n;`
# and %c used by `setp.eq` or `setp.ne` against `mov.b64 %a, <the name of the array>;`.  No address of shared memory leaves in it.
SHARED_NULL = re.compile(r"cvta\.to\.shared\.u64\s+(%\w+), (%\w+);", re.ASCII)
# The value that no shared address has: a comparison of the array with it says what the source says, that the array is not null (the
# converted null of the PTX has no meaning of its own, and 0 is a valid offset of a shared array).
NO_SHARED_ADDRESS = "0xffffffffffffffff"


def use_is_null_test(text, register, statement):
    """Is the use of the register in this statement an equality test against the address of a named variable?"""
    test = re.fullmatch(r"setp\.(?:eq|ne)\.b64\s+%\w+, (%\w+), (%\w+)", statement.strip(), re.ASCII)
    if not test or register not in test.groups():
        return False
    other = test[2] if test[1] == register else test[1]
    return len(re.findall(rf"\bmov\.b64\s+{re.escape(other)}(?![\w]), [A-Za-z_$][\w$]*;", text, re.ASCII)) == 1


def null_tests(text):
    """The text with each conversion of a literal null that is only tested against the address of a named variable replaced by the value
    that no shared address has; every other conversion is left for the guard to refuse.  A register is a name of one function: the
    text is taken a function at a time."""
    def convert(body, match):
        dest, source = match.groups()
        if len(re.findall(rf"\bmov\.b64\s+{re.escape(source)}(?![\w]), 0;", body, re.ASCII)) != 1:
            return match[0]
        for use in re.finditer(rf"{re.escape(dest)}(?![\w])", body, re.ASCII):
            if use.start() == match.start(1):
                continue
            start = body.rfind(";", 0, use.start()) + 1
            end = body.find(";", use.end())
            if not use_is_null_test(body, dest, body[start:end].strip().splitlines()[-1].strip()):
                return match[0]
        return f"mov.b64 {dest}, {NO_SHARED_ADDRESS};"

    parts = re.split(r"(?m)^(?=(?:\.visible |\.weak )?\.(?:entry|func)\b)", text)
    return "".join(SHARED_NULL.sub(lambda m, body=body: convert(body, m), body) for body in parts)


def scalarize(text):
    # Only the BLAS kernels are in scope. Their generic memory operands
    # point into device allocations. Reject stack or shared pointer escapes; a shared array tested against NULL is no escape.
    text = null_tests(text)
    if re.search(r"\bcvta\.(?:to\.)?(?:local|shared)\b|\b(ld|st)\.local\.|\.local\s",
                 text, re.ASCII):
        raise ValueError("mixed address spaces in BLAS kernel")
    text = re.sub(r"\b(ld|st)\.(b\d+|v\d+\.)", r"\1.global.\2", text)
    text = re.sub(r"\b(ld|st)\.(param|global|shared)\.v([24])\.b(16|32|64)\s+(\S[^;]*);",
                  split_memory, text, flags=re.ASCII)
    if re.search(r"\b(?:ld|st)\.[.\w]*v\d+\.", text, re.ASCII):
        raise ValueError("unsupported vector access")
    text = re.sub(r"mov\.b(32|64)\s+\{(_|%\w+), (_|%\w+)\}, (%\w+);",
                  split_pair, text)
    text = re.sub(r"mov\.b64\s+(%\w+), \{(%\w+), (%\w+)\};",
                  r"{ .reg .b64 %cb_hi; cvt.u64.u32 %cb_hi, \3; "
                  r"shl.b64 %cb_hi, %cb_hi, 32; cvt.u64.u32 \1, \2; "
                  r"or.b64 \1, \1, %cb_hi; }", text)
    # LLVM sometimes passes a wide register to a narrow signed conversion.
    text = re.sub(r"cvt\.s64\.s32\s+(%rd\d+), (%rd\d+);",
                  r"shl.b64 \1, \2, 32; shr.s64 \1, \1, 32;", text)
    text = re.sub(r"abs\.f(32|64)\s+(%\w+), (%\w+);", absolute, text)
    # Ordered self-comparison is false precisely for a NaN.
    text = re.sub(r"setp\.num\.(f32|f64)\s+(%\w+), (%\w+), \3;",
                  r"setp.eq.\1 \2, \3, \3;", text)
    text = re.sub(r"setp\.nan\.(f32|f64)\s+(%\w+), (%\w+), \3;",
                  r"setp.eq.\1 \2, \3, \3; not.pred \2, \2;", text)
    for unordered, inverse in (("neu", "eq"), ("geu", "lt")):
        text = re.sub(rf"setp\.{unordered}\.(f32|f64)\s+(%\w+), ([^;]+);",
                      rf"setp.{inverse}.\1 \2, \3; not.pred \2, \2;", text)
    # These selectors take one byte from the low word and three zero bytes.
    text = re.sub(r"prmt\.b32\s+(%\w+), (%\w+), 0, 0x777([0-3])U;",
                  lambda m: f"shr.u32 {m[1]}, {m[2]}, {8 * int(m[3])}; "
                            f"and.b32 {m[1]}, {m[1]}, 255;", text)
    text = re.sub(r"bfe\.u64\s+(%\w+), (%\w+), 4, 2;",
                  r"shr.u64 \1, \2, 4; and.b64 \1, \1, 3;", text)
    return re.sub(r"min\.u64\s+(%\w+), (%\w+), (\d+);",
                  r"{ .reg .pred %cb_lt; setp.lt.u64 %cb_lt, \2, \3; "
                  r"selp.b64 \1, \2, \3, %cb_lt; }", text)


def build(args):
    compiler, *flags = args
    output = flags.index("-o")
    target = flags[output + 1]
    del flags[output:output + 2]
    flags.remove("-c")
    flags.remove("--cuda-include-ptx=sm_120")
    # Unrolling pivot/elimination loops spills registers to unsupported
    # per-thread local storage on both native targets.
    if any(arg.endswith("cublas_lu_factor.cu") for arg in flags):
        flags.append("-fno-unroll-loops")
    # These helpers take addresses of by-value jobs. Inline them before
    # scalar replacement so no private stack copy survives.
    inline_jobs = ("cublas_lu_factor.cu", "cublas_lu_solve.cu",
                   "cublas_matinv.cu", "cublas_gels.cu", "cublas_qr.cu")
    if any(arg.endswith(inline_jobs) for arg in flags):
        inline_threshold = 10000
        flags.extend(("-mllvm", f"-inline-threshold={inline_threshold}"))
    flags.append("-DCB_SCALAR_PTX")
    with tempfile.TemporaryDirectory() as tmp:
        ptx = Path(tmp) / "kernel.ptx"
        fat = Path(tmp) / "kernel.fatbin"
        subprocess.run([compiler, *flags, "--cuda-device-only", "-S",
                        "-o", ptx], check=True)
        lowered = scalarize(ptx.read_text())
        ptx.write_text(lowered)
        images = []
        for sm in ("120", "121"):
            source = Path(tmp) / f"sm_{sm}.ptx"
            source.write_text(lowered.replace(".target sm_120", f".target sm_{sm}"))
            obj = Path(tmp) / f"sm_{sm}.o"
            subprocess.run(["ptxas", "-m64", "-O2", "--gpu-name", f"sm_{sm}",
                            "--output-file", obj, source], check=True)
            images.append(f"--image3=kind=elf,sm={sm},file={obj}")
        subprocess.run(["fatbinary", "-64", "--create", fat, *images,
                        f"--image3=kind=ptx,sm=120,file={ptx}"], check=True)
        subprocess.run([compiler, *flags, "--cuda-host-only", "-Xclang",
                        "-fcuda-include-gpubinary", "-Xclang", fat,
                        "-c", "-o", target], check=True)


if __name__ == "__main__":
    build(sys.argv[1:])
