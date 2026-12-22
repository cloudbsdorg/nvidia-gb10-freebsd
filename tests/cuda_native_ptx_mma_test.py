# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Run the warp matrix lowering of the native compiler boundary on a whole warp.

The fragment layouts, element formats and scale selectors below are written
from the public PTX ISA (sections 9.7.16.3 and 9.7.16.5.6 to 9.7.16.5.11),
independently of lib/cuda-native/ptxas/ptx_lower_mma.c.
"""
import ctypes
from fractions import Fraction
import math
import os
import random
import re
import struct
import subprocess
import unittest

from ptx_lower_library import load_ptx_lower

WARP = 32
WORD = 32
M_ROWS, N_COLS = 16, 8
ALL_LANES = (1 << WARP) - 1


def setUpModule():
    global library, fmaf
    library = load_ptx_lower()
    fmaf = ctypes.CDLL(None).fmaf
    fmaf.argtypes = [ctypes.c_float] * 3
    fmaf.restype = ctypes.c_float


def lower(body, target='sm_121a'):
    prefix = '.version 8.8\n.target ' + target + '\n.entry k() {'
    data = (prefix + body + '}').encode()
    size = ctypes.c_size_t()
    output = library.ptx_lower(data, len(data), ctypes.byref(size))
    if not output:
        raise MemoryError
    try:
        return ctypes.string_at(output, size.value).decode()[len(prefix):-1]
    finally:
        ctypes.CDLL(None).free(ctypes.c_void_p(output))


def to_float(bits):
    return struct.unpack('<f', struct.pack('<I', bits & 0xffffffff))[0]


def to_bits(value):
    return struct.unpack('<I', struct.pack('<f', value))[0]


INTEGER_OPS = {
    'mov.u32': lambda a, b: a, 'mov.b32': lambda a, b: a,
    'and.b32': lambda a, b: a & b, 'or.b32': lambda a, b: a | b,
    'xor.b32': lambda a, b: a ^ b, 'shl.b32': lambda a, b: a << b if b < WORD else 0,
    'shr.u32': lambda a, b: a >> b if b < WORD else 0, 'add.u32': lambda a, b: a + b,
    'sub.u32': lambda a, b: a - b, 'mul.lo.u32': lambda a, b: a * b,
}


def run_warp(body, regs):
    """Execute straight-line lowered PTX on all lanes in lockstep."""
    lanes = [dict(regs[lane], **{'%tid.x': lane, '%tid.y': 0, '%tid.z': 0,
                                 '%ntid.x': WARP, '%ntid.y': 1, '%ntid.z': 1})
             for lane in range(WARP)]
    text = re.sub(r'/\*.*?\*/', '', lower(body)).replace('{', ';').replace('}', ';')
    for stmt in text.split(';'):
        fields = stmt.replace(',', ' ').split()
        if not fields or fields[0] == '.reg':
            continue
        op, dest, *args = fields
        if op == 'shfl.sync.idx.b32':
            source, index, clamp, members = args
            assert (int(clamp), int(members, 0)) == (WARP - 1, ALL_LANES), stmt
            values = [lane[source] for lane in lanes]
            for lane in lanes:
                lane[dest] = values[lane[index] & (WARP - 1)]
            continue
        for lane in lanes:
            val = [lane[a] if a.startswith('%') else int(a, 0) for a in args]
            if op == 'fma.rn.f32':
                result = to_bits(fmaf(*map(to_float, val)))
            elif op == 'mul.rn.f32':
                result = to_bits(ctypes.c_float(to_float(val[0]) * to_float(val[1])).value)
            elif op == 'cvt.rn.f32.u32':
                result = to_bits(ctypes.c_float(val[0]).value)
            elif op == 'shr.s32':
                a = val[0] - (1 << WORD) if val[0] >> (WORD - 1) else val[0]
                result = a >> val[1]
            else:
                result = INTEGER_OPS[op](val[0], val[-1])
            lane[dest] = result & 0xffffffff
    return lanes


# Element formats: exponent bits, mantissa bits, bias, signed, the first
# magnitude code that is infinity or NaN (None when every code is finite).
FORMATS = {
    'e4m3': (4, 3, 7, True, 0x7f), 'e5m2': (5, 2, 15, True, 0x7c),
    'e3m2': (3, 2, 3, True, None), 'e2m3': (2, 3, 1, True, None),
    'e2m1': (2, 1, 1, True, None), 'ue4m3': (4, 3, 7, False, 0x7f),
}


def decode(kind, code):
    if kind == 'bf16':
        return to_float(code << 16)
    if kind == 'tf32':
        return to_float(code & 0xffffe000)
    if kind == 'ue8m0':
        return math.nan if code == 0xff else math.ldexp(1.0, code - 127)
    exp_bits, man_bits, bias, signed, special = FORMATS[kind]
    mag = code & ((1 << (exp_bits + man_bits)) - 1)
    negative = signed and code >> (exp_bits + man_bits) & 1
    if special is not None and mag >= special:
        value = math.inf if kind == 'e5m2' and mag == special else math.nan
    else:
        e, m = mag >> man_bits, mag & ((1 << man_bits) - 1)
        value = math.ldexp((m + (1 << man_bits if e else 0)) / (1 << man_bits),
                           max(e, 1) - bias)
    return -value if negative else value


def width(kind):
    if kind in FORMATS:
        exp_bits, man_bits, _, signed, _ = FORMATS[kind]
        return exp_bits + man_bits + signed
    return {'bf16': 16, 'tf32': 32, 'ue8m0': 8}[kind]


# Layouts of 9.7.16.5: (row, col) of element i held by a lane.
def a_layout(shape, kind, lane, i):
    g, t = lane >> 2, lane % 4
    if shape == 'm16n8k4':
        return g + 8 * i, t
    if shape == 'm16n8k8' and kind == 'tf32':
        return g + 8 * (i & 1), t + 4 * (i >> 1)
    if shape == 'm16n8k8':
        return g + 8 * (i >= 2), t * 2 + (i & 1)
    if shape == 'm16n8k16':
        return g + 8 * (i in (2, 3, 6, 7)), t * 2 + (i & 1) + 8 * (i >= 4)
    if shape == 'm16n8k32':
        return g + 8 * (not (i < 4 or 8 <= i < 12)), t * 4 + (i & 3) + 16 * (i >= 8)
    return g + 8 * (not (i < 8 or 16 <= i < 24)), t * 8 + (i & 7) + 32 * (i >= 16)


def b_layout(shape, kind, lane, i):
    g, t = lane >> 2, lane % 4
    if shape == 'm16n8k4':
        return t, g
    if shape == 'm16n8k8' and kind == 'tf32':
        return t + 4 * i, g
    if shape == 'm16n8k8':
        return t * 2 + i, g
    if shape == 'm16n8k16':
        return t * 2 + (i & 1) + 8 * (i >= 2), g
    if shape == 'm16n8k32':
        return t * 4 + (i & 3) + 16 * (i >= 4), g
    return t * 8 + (i & 7) + 32 * (i >= 8), g


def c_layout(lane, i):
    return (lane >> 2) + 8 * (i >= 2), (lane % 4) * 2 + (i & 1)


K_OF = {'m16n8k4': 4, 'm16n8k8': 8, 'm16n8k16': 16, 'm16n8k32': 32, 'm16n8k64': 64}
A_REGS = {('m16n8k4', 'tf32'): 2, ('m16n8k8', 'tf32'): 4, ('m16n8k8', 'bf16'): 2,
          ('m16n8k16', 'bf16'): 4, ('m16n8k32', 8): 4, ('m16n8k64', 4): 4}


class Form:
    """One mma form: its opcode, element containers and scale selectors."""

    def __init__(self, shape, a, b, kind=None, scale=None, vec=None,
                 selectors=(0, 0, 0, 0)):
        self.shape, self.a, self.b, self.kind = shape, a, b, kind
        self.scale, self.vec, self.selectors = scale, vec, selectors
        self.k = K_OF[shape]
        self.container = (4 if shape == 'm16n8k64' else
                          8 if shape == 'm16n8k32' else width(a))
        key = (shape, a if a in ('bf16', 'tf32') else self.container)
        self.a_regs = A_REGS[key]
        self.b_regs = self.a_regs // 2
        self.per_reg = WORD // self.container
        parts = ['mma.sync.aligned', shape, 'row.col']
        if kind:
            parts.append('kind::' + kind)
        if scale:
            parts.append('block_scale' + (f'.scale_vec::{vec}X' if vec else ''))
        parts += ['f32', a, b, 'f32'] + ([scale] if scale else [])
        self.opcode = '.'.join(parts)

    def body(self):
        regs = lambda name, n: '{' + ','.join(f'%{name}{i}' for i in range(n)) + '}'
        text = (f'{self.opcode} {regs("d", 4)},{regs("a", self.a_regs)},'
                f'{regs("b", self.b_regs)},{regs("c", 4)}')
        if self.scale:
            ba, ta, bb, tb = self.selectors
            text += f',%sa,{{{ba},{ta}}},%sb,{{{bb},{tb}}}'
        return text + ';'

    def encode(self, kind, code):
        """Place a code in its container (9.7.16.5.14: e2m1 in a byte sits in bits 2 to 5)."""
        if self.container == 8 and kind == 'e2m1':
            return code << 2
        return code

    def fragments(self, a_codes, b_codes, c_values, sa=None, sb=None):
        lanes = []
        mask = (1 << self.container) - 1
        for lane in range(WARP):
            regs = {}
            for name, count, layout, codes, kind in (
                    ('a', self.a_regs, a_layout, a_codes, self.a),
                    ('b', self.b_regs, b_layout, b_codes, self.b)):
                for j in range(count):
                    word = 0
                    for e in range(self.per_reg):
                        r, c = layout(self.shape, kind, lane, j * self.per_reg + e)
                        word |= (self.encode(kind, codes[r][c]) & mask) << (e * self.container)
                    regs[f'%{name}{j}'] = word
            for i in range(4):
                r, c = c_layout(lane, i)
                regs[f'%c{i}'] = to_bits(c_values[r][c])
                regs[f'%d{i}'] = 0
            if self.scale:
                regs['%sa'], regs['%sb'] = sa[lane], sb[lane]
            lanes.append(regs)
        return lanes

    def scale_factors(self, sa, sb):
        """SF_A[row][chunk] and SF_B[chunk][col] selected per 9.7.16.3.

        Figure 46 draws rows upward: of the selected thread pair the upper
        thread holds rows 0 to 7 and the lower one rows 8 to 15."""
        ba, ta, bb, tb = self.selectors
        chunks = self.vec_count()
        sfa = [[None] * chunks for _ in range(M_ROWS)]
        sfb = [[None] * N_COLS for _ in range(chunks)]
        for row in range(M_ROWS):
            lane = 4 * (row % 8) + 2 * ta + (0 if row >= 8 else 1)
            for j in range(chunks):
                sfa[row][j] = decode(self.scale, sa[lane] >> (8 * (ba + j)) & 0xff)
        for col in range(N_COLS):
            lane = 4 * col + tb
            for j in range(chunks):
                sfb[j][col] = decode(self.scale, sb[lane] >> (8 * (bb + j)) & 0xff)
        return sfa, sfb

    def vec_count(self):
        if not self.scale:
            return 1
        return self.vec or (2 if self.kind == 'mxf4' else 1)

    def reference(self, a_codes, b_codes, c_values, sa=None, sb=None):
        chunks = self.vec_count()
        sfa, sfb = self.scale_factors(sa, sb) if self.scale else (None, None)
        out = []
        for r in range(M_ROWS):
            row = []
            for n in range(N_COLS):
                total = Fraction(c_values[r][n])
                special = []
                for k in range(self.k):
                    x, y = decode(self.a, a_codes[r][k]), decode(self.b, b_codes[k][n])
                    if self.scale:
                        j = k * chunks // self.k
                        x, y = x * sfa[r][j], y * sfb[j][n]
                    if math.isfinite(x) and math.isfinite(y):
                        total += Fraction(x) * Fraction(y)
                    else:
                        special.append(x * y)
                row.append(math.fsum(special) + float(total) if special else float(total))
            out.append(row)
        return out

    def run(self, a_codes, b_codes, c_values, sa=None, sb=None):
        lanes = run_warp(self.body(), self.fragments(a_codes, b_codes, c_values, sa, sb))
        out = [[None] * N_COLS for _ in range(M_ROWS)]
        for lane, regs in enumerate(lanes):
            for i in range(4):
                r, c = c_layout(lane, i)
                out[r][c] = to_float(regs[f'%d{i}'])
        return out


def codes_for(kind, rng, exponents, mantissa_bits):
    """Random finite codes whose products and sums stay exact in binary32."""
    if kind in ('bf16', 'tf32'):
        e = rng.choice(exponents) + 127
        man = rng.getrandbits(mantissa_bits) << (7 - mantissa_bits)
        bits16 = (rng.getrandbits(1) << 15) | (e << 7) | man
        return bits16 if kind == 'bf16' else bits16 << 16 | rng.getrandbits(13)
    exp_bits, man_bits, bias, signed, special = FORMATS[kind]
    while True:
        e = rng.choice(exponents) + bias
        if not 1 <= e < (1 << exp_bits):
            continue
        code = (e << man_bits) | (rng.getrandbits(min(mantissa_bits, man_bits))
                                  << (man_bits - min(mantissa_bits, man_bits)))
        if special is None or code < special:
            return code | (rng.getrandbits(1) << (exp_bits + man_bits) if signed else 0)


FP_KINDS = ('e4m3', 'e5m2', 'e3m2', 'e2m3', 'e2m1')
PLAIN_FORMS = [Form('m16n8k16', 'bf16', 'bf16'), Form('m16n8k8', 'bf16', 'bf16'),
               Form('m16n8k8', 'tf32', 'tf32'), Form('m16n8k4', 'tf32', 'tf32')]
FP8_FORMS = [Form('m16n8k32', a, b) for a in ('e4m3', 'e5m2') for b in ('e4m3', 'e5m2')]
F8F6F4_FORMS = [Form('m16n8k32', a, b, kind='f8f6f4') for a in FP_KINDS for b in FP_KINDS]


def scaled_forms():
    forms = []
    for vec, scale in ((None, 'ue8m0'), (2, 'ue8m0'), (4, 'ue8m0'), (4, 'ue4m3')):
        kind = 'mxf4' if vec is None else 'mxf4nvf4'
        for selectors in ((0, 0, 0, 0), (2, 1, 2, 3)) if vec != 4 else ((0, 0, 0, 0), (0, 1, 0, 2)):
            forms.append(Form('m16n8k64', 'e2m1', 'e2m1', kind=kind, scale=scale,
                              vec=vec, selectors=selectors))
    for selectors in ((0, 0, 0, 0), (3, 1, 1, 3)):
        forms.append(Form('m16n8k32', 'e4m3', 'e2m1', kind='mxf8f6f4', scale='ue8m0',
                          selectors=selectors))
    return forms


def random_case(form, rng):
    exponents = range(-1, 2)
    a = [[codes_for(form.a, rng, exponents, 2) for _ in range(form.k)] for _ in range(M_ROWS)]
    b = [[codes_for(form.b, rng, exponents, 2) for _ in range(N_COLS)] for _ in range(form.k)]
    c = [[float(rng.randint(-8, 8)) for _ in range(N_COLS)] for _ in range(M_ROWS)]
    sa = sb = None
    if form.scale == 'ue8m0':
        sa = [sum((127 + rng.randint(-2, 2)) << (8 * i) for i in range(4)) for _ in range(WARP)]
        sb = [sum((127 + rng.randint(-2, 2)) << (8 * i) for i in range(4)) for _ in range(WARP)]
    elif form.scale == 'ue4m3':
        # 0.5, 1, 1.5, 2 and 3 as UE4M3.
        picks = (0x30, 0x38, 0x3c, 0x40, 0x44)
        sa = [sum(rng.choice(picks) << (8 * i) for i in range(4)) for _ in range(WARP)]
        sb = [sum(rng.choice(picks) << (8 * i) for i in range(4)) for _ in range(WARP)]
    return a, b, c, sa, sb


def identity_scales(form):
    one = 0x38 if form.scale == 'ue4m3' else 127
    word = sum(one << (8 * i) for i in range(4))
    return [word] * WARP, [word] * WARP


class WarpMatrix(unittest.TestCase):
    def check(self, form, case):
        want = form.reference(*case)
        got = form.run(*case)
        for r in range(M_ROWS):
            for n in range(N_COLS):
                if math.isnan(want[r][n]):
                    self.assertTrue(math.isnan(got[r][n]), (form.opcode, r, n, got[r][n]))
                else:
                    self.assertEqual(got[r][n], want[r][n], (form.opcode, r, n))

    def test_lowered(self):
        for form in PLAIN_FORMS + FP8_FORMS + F8F6F4_FORMS + scaled_forms():
            with self.subTest(op=form.opcode):
                self.assertNotIn('mma', lower(form.body()))

    def test_random_products(self):
        rng = random.Random(2433)
        for form in PLAIN_FORMS + FP8_FORMS + scaled_forms():
            for _ in range(2):
                with self.subTest(op=form.opcode, selectors=form.selectors):
                    self.check(form, random_case(form, rng))
        for form in F8F6F4_FORMS:
            with self.subTest(op=form.opcode):
                self.check(form, random_case(form, rng))

    def test_every_code(self):
        """A one-hot B reads every A element back through the product."""
        forms = [Form('m16n8k32', a, 'e4m3', kind='f8f6f4') for a in FP_KINDS]
        forms += [Form('m16n8k64', 'e2m1', 'e2m1', kind='mxf4', scale='ue8m0'),
                  Form('m16n8k16', 'bf16', 'bf16'), Form('m16n8k8', 'tf32', 'tf32')]
        rng = random.Random(121)
        for form in forms:
            one = {'e4m3': 0x38, 'e2m1': 0x2, 'bf16': 0x3f80, 'tf32': 0x3f800000}[form.b]
            special = FORMATS.get(form.a, (0, 0, 0, 0, None))[4]
            if form.a in ('bf16', 'tf32'):
                pool = [rng.getrandbits(width(form.a)) for _ in range(512)]
                pool = [p for p in pool if math.isfinite(decode(form.a, p))]
            else:
                pool = [c for c in range(1 << width(form.a))
                        if special is None or c & ((1 << (width(form.a) - 1)) - 1) < special]
            sa, sb = identity_scales(form) if form.scale else (None, None)
            for start in range(0, len(pool), M_ROWS * N_COLS):
                chunk = pool[start:start + M_ROWS * N_COLS]
                chunk += [0] * (M_ROWS * N_COLS - len(chunk))
                cols = rng.sample(range(form.k), N_COLS)
                a = [[0] * form.k for _ in range(M_ROWS)]
                for r in range(M_ROWS):
                    for n in range(N_COLS):
                        a[r][cols[n]] = chunk[r * N_COLS + n]
                b = [[one if k == cols[n] else 0 for n in range(N_COLS)] for k in range(form.k)]
                c = [[0.0] * N_COLS for _ in range(M_ROWS)]
                with self.subTest(op=form.opcode, start=start):
                    self.check(form, (a, b, c, sa, sb))

    def test_specials(self):
        """Infinity and NaN codes and the extreme UE8M0 scales reach the sum."""
        cases = [(Form('m16n8k32', 'e4m3', 'e4m3'), 0x7f, None),
                 (Form('m16n8k32', 'e5m2', 'e5m2'), 0x7c, None),
                 (Form('m16n8k32', 'e5m2', 'e5m2'), 0xfc, None),
                 (Form('m16n8k32', 'e5m2', 'e4m3'), 0x7d, None),
                 (Form('m16n8k16', 'bf16', 'bf16'), 0xff80, None),
                 (Form('m16n8k64', 'e2m1', 'e2m1', kind='mxf4', scale='ue8m0'), 0x2, 0xff),
                 (Form('m16n8k64', 'e2m1', 'e2m1', kind='mxf4', scale='ue8m0'), 0x2, 0x00),
                 (Form('m16n8k64', 'e2m1', 'e2m1', kind='mxf4nvf4', scale='ue4m3', vec=4), 0x2, 0x7f)]
        for form, code, scale in cases:
            one = {'e4m3': 0x38, 'e5m2': 0x3c, 'e2m1': 0x2, 'bf16': 0x3f80}[form.b]
            a = [[code if (r, k) == (3, 5) else 0 for k in range(form.k)] for r in range(M_ROWS)]
            b = [[one] * N_COLS for _ in range(form.k)]
            c = [[1.0] * N_COLS for _ in range(M_ROWS)]
            sa = sb = None
            if form.scale:
                sa, sb = identity_scales(form)
                sa = [scale | (scale << 8) | (scale << 16) | (scale << 24)] * WARP
            with self.subTest(op=form.opcode, code=code, scale=scale):
                self.check(form, (a, b, c, sa, sb))

    def test_passthrough(self):
        good = Form('m16n8k32', 'e4m3', 'e4m3').body()
        scaled = Form('m16n8k64', 'e2m1', 'e2m1', kind='mxf4', scale='ue8m0').body()
        bad = [
            'mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%d0,%d1,%d2,%d3},{%a0,%a1,%a2,%a3},{%b0,%b1},{%c0,%c1,%c2,%c3};',
            'mma.sync.aligned.m16n8k32.row.col.s32.s8.s8.s32 {%d0,%d1,%d2,%d3},{%a0,%a1,%a2,%a3},{%b0,%b1},{%c0,%c1,%c2,%c3};',
            'mma.sync.aligned.m16n8k32.row.col.f16.e4m3.e4m3.f16 {%d0,%d1},{%a0,%a1,%a2,%a3},{%b0,%b1},{%c0,%c1};',
            'mma.sync.aligned.m16n8k16.row.col.f32.e4m3.e4m3.f32 {%d0,%d1,%d2,%d3},{%a0,%a1},{%b0},{%c0,%c1,%c2,%c3};',
            '@%p ' + good, good.replace(';', ''), good.replace('{%b0,%b1}', '{%b0}'),
            good.replace('%a0', '%__cn_x'), good.replace('%c3', '0'),
            good.replace('.row.col', '.col.row'), good.replace('.aligned', ''),
            good.replace('k32', 'k64'), good.replace('e4m3.e4m3', 'e4m3.e2m1'),
            scaled.replace('{0,0}', '{1,0}'), scaled.replace('{0,0}', '{%r,0}'),
            scaled.replace(',%sb', ',%__cn_s'),
            scaled.replace('mxf4', 'mxf4nvf4').replace('ue8m0', 'ue4m3'),
            scaled.replace('block_scale', 'block_scale.scale_vec::4X'),
            scaled.replace('{0,0}', '{0,2}'), scaled.replace('{0,0}', '{0,4}'),
            scaled.replace('{0,0}', '{4,0}'),
            Form('m16n8k64', 'e2m1', 'e2m1', kind='mxf4nvf4', scale='ue4m3', vec=2).body(),
            Form('m16n8k32', 'e4m3', 'e2m1', kind='mxf8f6f4', scale='ue8m0', vec=2).body(),
        ]
        for body in bad:
            with self.subTest(body=body):
                self.assertEqual(lower(body), body)

    def test_lines(self):
        body = Form('m16n8k8', 'tf32', 'tf32').body().replace(',{%b', ',\n{%b')
        self.assertEqual(lower(body).count('\n'), body.count('\n'))

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native(self):
        forms = PLAIN_FORMS + FP8_FORMS + [Form('m16n8k32', 'e2m1', 'e3m2', kind='f8f6f4')]
        forms += scaled_forms()[::2]
        for form in forms:
            decl = ''.join(f'.reg .b32 %{n}<{c}>;' for n, c in (
                ('a', form.a_regs), ('b', form.b_regs), ('c', 4)))
            loads = ''.join(f'ld.global.b32 %{n}{i},[%rd+{4 * (i + o)}];' for n, c, o in (
                ('a', form.a_regs, 0), ('b', form.b_regs, 4), ('c', 4, 8)) for i in range(c))
            kernel = f""".version 8.8
.target sm_121a
.address_size 64
.visible .entry probe(.param .u64 ptr) {{
.reg .b64 %rd; .reg .f32 %d<4>; .reg .b32 %sa; .reg .b32 %sb; {decl}
ld.param.u64 %rd,[ptr]; {loads} ld.global.b32 %sa,[%rd+48]; ld.global.b32 %sb,[%rd+52];
{lower(form.body())}
st.global.f32 [%rd],%d0; st.global.f32 [%rd+4],%d1; st.global.f32 [%rd+8],%d2;
st.global.f32 [%rd+12],%d3; ret; }}"""
            with self.subTest(op=form.opcode):
                result = subprocess.run([os.environ['CUDA_NATIVE_PTX_COMPILER'], '--sm', '121'],
                                        input=kernel.encode(), capture_output=True, timeout=600)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(b'entry probe ', result.stdout)


if __name__ == '__main__':
    unittest.main()
