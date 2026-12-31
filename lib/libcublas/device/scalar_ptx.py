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


class Statement:
    """One PTX instruction: where it is, its opcode and its operands, with the comments and the scope braces gone."""
    def __init__(self, start, end, opcode, operands):
        self.start, self.end, self.opcode, self.operands = start, end, opcode, operands
        self.registers = re.findall(r"%\w+", operands, re.ASCII)

    def names(self):
        return self.registers

    def destinations(self):
        """The registers the instruction defines: its first operand, or the registers of a leading vector `{%a, %b}`."""
        first = re.match(r"\s*(?:\{([^}]*)\}|([^,\s]+))", self.operands)
        group = ""
        if first:
            group = first[1] if first[1] is not None else first[2]
        return re.findall(r"%\w+", group, re.ASCII)


def blank_comments(text):
    """The text with every comment replaced by spaces, so that offsets stay the same."""
    def blank(match):
        return re.sub(r"[^\n]", " ", match[0])
    return re.sub(r"//[^\n]*|/\*.*?\*/", blank, text, flags=re.S)


def scope_separators(text):
    """The text with each scope brace (one after a semicolon, a brace, a closing parenthesis or a label, or at the start; not the
    brace of a vector operand) replaced by a semicolon of its own."""
    out = list(text)
    previous = ";"
    for at, ch in enumerate(text):
        if ch in "{}" and previous in ";{})":
            out[at] = ";"
            previous = ";"
        elif ch == ":" or not ch.isspace():
            previous = ";" if ch == ":" else ch
    return "".join(out)


def statements(text):
    """The statements of a function, with their offsets: split at the semicolons, without labels, predicates and comments."""
    clean = scope_separators(blank_comments(text))
    begin = 0
    end = clean.find(";")
    while end >= 0:
        chunk = clean[begin:end]
        body = re.sub(r"^\s*(?:\$?\w+:\s*)*(?:@!?%\w+\s+)?", "", chunk)
        parts = body.split(None, 1)
        if parts:
            yield Statement(begin + len(chunk) - len(body), end + 1, parts[0], parts[1].strip() if len(parts) > 1 else "")
        begin = end + 1
        end = clean.find(";", begin)


# The conversion of the literal null to a shared address that clang writes for `array != NULL` where the array is a __shared__
# array (cublas_matinv.cu: the pivots of cb_lu_factor_matrix are tested against NULL): `mov.b64 %n, 0; cvta.to.shared.u64 %c, %n;`
# and %c used by `setp.eq` or `setp.ne` against `mov.b64 %a, <the name of the array>;`.  No address of shared memory leaves in it.
# The value that no shared address has: a comparison of the array with it says what the source says, that the array is not null (the
# converted null of the PTX has no meaning of its own, and 0 is a valid offset of a shared array).
NO_SHARED_ADDRESS = "0xffffffffffffffff"
EQUALITY_TEST = re.compile(r"setp\.(?:eq|ne)\.b64")
COPY_OR_ADD = re.compile(r"add\.[su]64|mov\.(?:v[24]\.)?b64")
SHARED_ACCESS = re.compile(r"(?:ld|st)\.shared\.[\w.]+")


def mentions(stmts, register):
    return [s for s in stmts if register in s.registers]


def shared_access_confined(operands, tainted):
    """A shared load or store may hold the address only as the address operand, never as a value or a result."""
    outside = re.sub(r"\[[^\]]*\]", "", operands)
    return not tainted.intersection(re.findall(r"%\w+", outside, re.ASCII))


def follow_use(stmt, tainted, before_load):
    """Does one statement that touches a tainted register keep the address in shared space?  None when it does not, else the
    registers it taints (possibly none)."""
    if EQUALITY_TEST.fullmatch(stmt.opcode):
        return None if before_load else []
    if COPY_OR_ADD.fullmatch(stmt.opcode):
        return stmt.destinations()
    if SHARED_ACCESS.fullmatch(stmt.opcode):
        return [] if shared_access_confined(stmt.operands, tainted) else None
    return None


def taint_pass(stmts, load, register, tainted):
    """One pass over the statements: grow the set of registers that hold the address; None when a use escapes."""
    grown = False
    for stmt in stmts:
        if stmt is load or not tainted.intersection(stmt.registers):
            continue
        if register in stmt.destinations():
            return None
        targets = follow_use(stmt, tainted, stmt.start < load.start)
        if targets is None:
            return None
        new = set(targets) - tainted
        tainted |= new
        grown = grown or bool(new)
    return grown


def address_confined(stmts, load):
    """The register of the load `mov.b64 %a, <variable>;` holds an address that stays in shared space: it is defined only by that load,
    and what it feeds is an equality test, a copy or an addition (whose result is judged the same way), or the address operand of a
    `.shared` load or store.  Stored as a value, passed on, converted or used by a generic access, it is not confined."""
    register = load.destinations()[0]
    tainted = {register}
    grown = True
    while grown:
        grown = taint_pass(stmts, load, register, tainted)
        if grown is None:
            return False
    return True


def address_loads(stmts, register):
    """The statements that load the address of a named variable into the register."""
    pattern = rf"{re.escape(register)},\s*[A-Za-z_$][\w$]*"
    return [s for s in stmts if s.opcode == "mov.b64" and re.fullmatch(pattern, s.operands)]


def use_is_null_test(stmts, register, stmt):
    """Is this use of the register an equality test against the address of a named variable, loaded once and before the test, that
    stays in shared space?"""
    names = stmt.registers
    if not EQUALITY_TEST.fullmatch(stmt.opcode) or len(names) != 3 or register not in names[1:]:
        return False
    other = names[2] if names[1] == register else names[1]
    loads = address_loads(stmts, other)
    return len(loads) == 1 and loads[0].start < stmt.start and address_confined(stmts, loads[0])


def null_conversion(stmts, cvta):
    """The replacement of one `cvta.to.shared.u64 %c, %n;`, or None when the conversion is not a harmless null test."""
    found = re.fullmatch(r"(%\w+),\s*(%\w+)", cvta.operands)
    if not found:
        return None
    dest, source = found.groups()
    zeros = [s for s in stmts if s.opcode == "mov.b64" and re.fullmatch(rf"{re.escape(source)},\s*0", s.operands)]
    # the null register is named twice: by its one definition, before the conversion, and by the conversion
    if len(zeros) != 1 or len(mentions(stmts, source)) != 2 or zeros[0].start > cvta.start:
        return None
    uses = [s for s in mentions(stmts, dest) if s is not cvta]
    if not all(use_is_null_test(stmts, dest, use) for use in uses):
        return None
    return f"mov.b64 {dest}, {NO_SHARED_ADDRESS};"


def null_tests_of(body):
    """The body of one function with its harmless null conversions replaced."""
    stmts = list(statements(body))
    out, done = [], 0
    for cvta in (s for s in stmts if s.opcode == "cvta.to.shared.u64"):
        replacement = null_conversion(stmts, cvta)
        if replacement is not None:
            out.append(body[done:cvta.start] + replacement)
            done = cvta.end
    return "".join(out) + body[done:]


def null_tests(text):
    """The text with each conversion of a literal null that is only tested against the address of a named variable replaced by the value
    that no shared address has; every other conversion is left for the guard to refuse.  A register is a name of one function: the
    text is taken a function at a time."""
    parts = re.split(r"(?m)^(?=(?:\.visible |\.weak )?\.(?:entry|func)\b)", text)
    return "".join(null_tests_of(body) for body in parts)


def scalarize(text):
    # Only the BLAS kernels are in scope. Their generic memory operands
    # point into device allocations. Reject stack or shared pointer escapes; a shared array tested against NULL is no escape.
    text = null_tests(text)
    if re.search(r"\bcvta\.(?:to\.)?(?:local|shared)\b|\b(ld|st)\.local\.|\.local\s",
                 blank_comments(text), re.ASCII):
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


ARCH_FLAG = re.compile(r"--cuda-gpu-arch=sm_(\d+[af]?)$")
PTX_FLAG = re.compile(r"--cuda-include-ptx=sm_(\d+[af]?)$")


def split_targets(flags):
    """(the flags without the targets, the capabilities of the cubins, the capability of the PTX or None).

    The targets are the flags --cuda-gpu-arch=sm_N (one cubin each) and --cuda-include-ptx=sm_N (the PTX that a card with
    no cubin of its own compiles when the module loads, which has to be one of the cubins' capabilities: clang puts no PTX
    for another one, and a build that asks for it is refused)."""
    cubins = [m[1] for f in flags if (m := ARCH_FLAG.match(f))]
    ptx = [m[1] for f in flags if (m := PTX_FLAG.match(f))]
    rest = [f for f in flags if not (ARCH_FLAG.match(f) or PTX_FLAG.match(f))]
    check_targets(cubins, ptx)
    return rest, cubins, ptx[0] if ptx else None


def check_targets(cubins, ptx):
    if not cubins:
        raise ValueError("no --cuda-gpu-arch: the capabilities of the cubins are not named")
    if len(set(cubins)) != len(cubins):
        raise ValueError("a capability is named twice: " + " ".join(cubins))
    if len(ptx) > 1:
        raise ValueError("one --cuda-include-ptx only: the PTX is for one capability")
    if ptx and ptx[0] not in cubins:
        raise ValueError(f"the PTX of sm_{ptx[0]} is asked for and no cubin of it: add it to --cuda-gpu-arch")


def lowered_ptx(compiler, flags, sm, tmp):
    """The PTX that the device pass makes for the capability sm, in the scalar subset."""
    ptx = Path(tmp) / f"kernel_sm{sm}.ptx"
    subprocess.run([compiler, *flags, f"--cuda-gpu-arch=sm_{sm}", "--cuda-device-only", "-S", "-o", ptx], check=True)
    ptx.write_text(scalarize(ptx.read_text()))
    return ptx


def build(args):
    compiler, *flags = args
    output = flags.index("-o")
    target = flags[output + 1]
    del flags[output:output + 2]
    flags.remove("-c")
    flags, cubins, ptx_sm = split_targets(flags)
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
        fat = Path(tmp) / "kernel.fatbin"
        images = []
        ptx = None
        # Each capability is compiled from the source for that capability (the code that depends on it is its own), lowered, and
        # assembled for it.
        for sm in cubins:
            source = lowered_ptx(compiler, flags, sm, tmp)
            if sm == ptx_sm:
                ptx = source
            obj = Path(tmp) / f"sm_{sm}.o"
            subprocess.run(["ptxas", "-m64", "-O2", "--gpu-name", f"sm_{sm}",
                            "--output-file", obj, source], check=True)
            images.append(f"--image3=kind=elf,sm={sm},file={obj}")
        if ptx is not None:
            images.append(f"--image3=kind=ptx,sm={ptx_sm},file={ptx}")
        subprocess.run(["fatbinary", "-64", "--create", fat, *images], check=True)
        subprocess.run([compiler, *flags, f"--cuda-gpu-arch=sm_{cubins[0]}", "--cuda-host-only", "-Xclang",
                        "-fcuda-include-gpubinary", "-Xclang", fat,
                        "-c", "-o", target], check=True)


if __name__ == "__main__":
    build(sys.argv[1:])
