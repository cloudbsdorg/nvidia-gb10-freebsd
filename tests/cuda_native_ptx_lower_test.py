# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Evaluate the scalar PTX emitted at the native compiler boundary."""
import ctypes
import os
import random
import re
import struct
import subprocess
import unittest

from ptx_lower_library import load_ptx_lower

BYTE_BITS = 8
WORD = 32
DOUBLE = 64
HALF = 16
# PTX ISA 9.7.16.5.6-8, register fragment types and inner dimensions.
FLOAT_MMA_SHAPES = (('tf32', 4), ('tf32', 8), ('bf16', 16))


def setUpModule():
    global library
    library = load_ptx_lower()


def lower(body, target="sm_80"):
    prefix = '.version 8.8\n.target ' + target + '\n.entry k() {'
    return lower_module(prefix + body + '}')[len(prefix):-1]


def lower_module(source):
    data = source.encode()
    size = ctypes.c_size_t()
    output = library.ptx_lower(data, len(data), ctypes.byref(size))
    if not output:
        raise MemoryError
    try:
        return ctypes.string_at(output, size.value).decode()
    finally:
        ctypes.CDLL(None).free(ctypes.c_void_p(output))


FLOAT_ONE = 0x3f800000  # IEEE binary32 1.0


def signed_word(value):
    return ctypes.c_int32(value).value


def mask(bits):
    return (1 << bits) - 1


def evaluate(body, **inputs):
    return evaluate_registers(body, **inputs)['%d']


def shuffle(args, warp, regs, stmt):
    source, index, clamp, members = args
    if isinstance(warp, dict):
        warp_values = warp[source]
    else:
        if source not in ('%a', '%d'):
            raise ValueError(stmt)
        warp_values = warp
    if int(clamp) != len(warp_values) - 1 or int(members, 0) != mask(len(warp_values)):
        raise ValueError(stmt)
    return warp_values[regs[index]]


def video_ops(lanes):
    common = ('add', 'absdiff', 'min', 'max', 'avrg')
    return common + ('sub',) if lanes == 2 else common


def counter_result(body, memory, limit):
    import operator
    regs = {'%d': limit}
    program = lower(body)
    # Model one losing CAS even when the initial memory equals zero.
    interfere = True
    lines = re.sub(r'\w+:', '', program.replace('{', '').replace('}', '')).split(';')
    start = next(i for i, line in enumerate(program.split(';')) if ':' in line)
    pc = 0
    budget = len(lines) * 4  # Two losses, one success and setup.
    while pc < len(lines):
        budget -= 1
        if not budget:
            raise AssertionError('counter did not converge')
        fields = lines[pc].replace(',', ' ').split()
        pc += 1
        if not fields or fields[0] == '.reg':
            continue
        if fields[0].startswith('@'):
            if not regs[fields.pop(0)[1:]]:
                continue
        if fields[0] == 'bra':
            pc = start
            continue
        op, dst, *args = fields
        if op == 'atom.global.cas.b32':
            address, expected, desired = args
            assert address == '[%rd]'
            old = memory
            if interfere:
                old = memory ^ 1 if memory == regs[expected] else memory
                interfere = False
            elif old == regs[expected]:
                memory = regs[desired]
            regs[dst] = old
        elif op.startswith('setp.'):
            values = [regs[x] if x.startswith('%') else int(x) for x in args]
            regs[dst] = getattr(operator, op.split('.')[1])(*values)
        else:
            regs[dst] = integer_result(op, args, regs)
    return regs['%d'], memory


def integer_result(op, args, regs):
    name, kind, *suffix = op.split('.')
    bits = int((suffix[0] if kind == 'lo' else kind)[1:])
    values = [regs[a] if a.startswith('%') else int(a, 0) for a in args]
    a = values[0] & mask(bits)
    if kind.startswith('s') and a >> (bits - 1):
        a -= 1 << bits
    b = values[-1]
    result = {
        'cvt': lambda: a, 'mov': lambda: a, 'and': lambda: a & b, 'or': lambda: a | b,
        'xor': lambda: a ^ b, 'not': lambda: ~a, 'add': lambda: a + b,
        'mul': lambda: a * b,
        'sub': lambda: a - b, 'shr': lambda: a >> b, 'shl': lambda: a << min(b, bits),
    }[name]()
    return result & mask(bits)


def evaluate_registers(body, warp=None, stores=None, **inputs):
    regs = {'%' + key: val for key, val in inputs.items()}
    for stmt in re.sub(r'/\*.*?\*/', '', lower(body)).replace('{', '').replace('}', '').split(';'):
        fields = stmt.replace(',', ' ').split()
        if not fields or fields[0] == '.reg':
            continue
        op, dest, *args = fields
        if op == 'mov.b32' and isinstance(regs.get(args[0]), float):
            regs[dest] = regs[args[0]]
            continue
        if op == 'fma.rn.f32':
            import struct
            a, b, c = args
            x, y = struct.unpack('<ff', struct.pack('<II', regs[a], regs[b]))
            fused = ctypes.CDLL(None).fmaf
            fused.argtypes = [ctypes.c_float] * len(args)
            fused.restype = ctypes.c_float
            if isinstance(regs[c], float):
                regs[dest] = fused(x, y, regs[c])
            else:
                z, = struct.unpack('<f', struct.pack('<I', regs[c]))
                regs[dest], = struct.unpack('<I', struct.pack('<f', fused(x, y, z)))
            continue
        if op in ('add.rn.f32', 'sub.rn.f32', 'mul.rn.f32'):
            import struct
            x, = struct.unpack('<f', struct.pack('<I', regs[args[0]]))
            y = regs[args[1]]
            if isinstance(y, float):
                regs[dest] = x + y if op.startswith('add') else x - y
            else:
                y, = struct.unpack('<f', struct.pack('<I', y))
                result = {'add': x + y, 'sub': x - y, 'mul': x * y}[op.split('.')[0]]
                rounded = ctypes.c_float(result).value
                regs[dest], = struct.unpack('<I', struct.pack('<f', rounded))
            continue
        if op.startswith(('setp.eq.', 'setp.ne.', 'setp.lt.', 'setp.gt.')):
            import operator
            _, comparison, kind = op.split('.')
            left, right = [regs[x] if x.startswith('%') else int(x, 0) for x in args]
            regs[dest] = getattr(operator, comparison)(left, right)
            continue
        if op == 'cvt.rn.f32.u32':
            import struct
            rounded = ctypes.c_float(float(regs[args[0]] & mask(WORD))).value
            regs[dest], = struct.unpack('<I', struct.pack('<f', rounded))
            continue
        if op == 'st.shared.b32':
            stores.append((regs[dest[1:-1]], regs[args[0]]))
            continue
        if op == 'shfl.sync.idx.b32':
            regs[dest] = shuffle(args, warp, regs, stmt)
            continue
        regs[dest] = integer_result(op, args, regs)
    return regs


def matrix_lane(body, warp, inputs, lane, names, a, bt):
    lanes, group, pair = 32, 4, 2
    regs = evaluate_registers(body, warp=warp, **inputs,
                              **{'tid.x': lane, 'tid.y': 0, 'tid.z': 0,
                                 'ntid.x': lanes, 'ntid.y': 1})
    for i, name in enumerate(names):
        row = lane // group + len(bt) * (i // pair)
        col = pair * (lane % group) + i % pair
        yield regs[name], sum(x * y for x, y in zip(a[row], bt[col]))


class Integer(unittest.TestCase):
    def test_bit_ops(self):
        rng = random.Random(0)
        for width in (WORD, DOUBLE):
            for value in [0, 1, mask(width), 1 << (width - 1),
                          *(rng.getrandbits(width) for _ in range(64))]:
                expected = {'popc': bin(value).count('1'),
                            'clz': width - value.bit_length(),
                            'brev': int(format(value, f'0{width}b')[::-1], 2)}
                for op, want in expected.items():
                    with self.subTest(op=op, width=width, value=value):
                        self.assertEqual(evaluate(f'{op}.b{width} %d,%d;', d=value), want)

    def test_abs(self):
        for width in (HALF, WORD, DOUBLE):
            limit = 1 << (width - 1)
            for x in (-limit, -1, 0, 1, limit - 1):
                with self.subTest(width=width, x=x):
                    self.assertEqual(evaluate(f'abs.s{width} %d,%d;', d=x), abs(x))

    def test_copysign(self):
        for width in (WORD, DOUBLE):
            sign = 1 << (width - 1)
            for src in (0, sign, mask(width)):
                for dest in (0, sign, mask(width), sign - 1):
                    self.assertEqual(evaluate(f'copysign.f{width} %d,%s,%d;',
                                              d=dest, s=src),
                                     (src & sign) | (dest & (sign - 1)))

    def compile_body(self, body, target="80", sm="120", version="8.0"):
        kernel = f""".version {version}
.target sm_{target}
.address_size 64
.visible .entry probe(.param .u64 ptr) {{
.reg .b64 %rd; .reg .b32 %d; .reg .b32 %a; .reg .b32 %b; .reg .b16 %h;
ld.param.u64 %rd,[ptr]; ld.global.b32 %a,[%rd];
ld.global.b32 %b,[%rd+4]; ld.global.b32 %d,[%rd+8];
{lower(body, "sm_" + target)}
st.global.b32 [%rd],%d; ret; }}"""
        result = subprocess.run([os.environ['CUDA_NATIVE_PTX_COMPILER'],
                                 '--sm', sm], input=kernel.encode(),
                                capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b'entry probe ', result.stdout)
        return result.stdout

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_lane(self):
        for name in ('laneid', 'lanemask_lt', 'lanemask_eq',
                     'lanemask_le', 'lanemask_ge', 'lanemask_gt'):
            for sm in ('120', '121'):
                with self.subTest(name=name, sm=sm):
                    self.compile_body(f'mov.u32 %d,%{name};', sm=sm)

    def test_lane(self):
        warp_size = 32
        for x, y, z in ((1, 1, 1), (7, 5, 3), (32, 2, 1), (19, 3, 2)):
            for rank in range(x * y * z):
                lane = rank % warp_size
                inputs = {'tid.x': rank % x, 'tid.y': rank // x % y,
                          'tid.z': rank // (x * y), 'ntid.x': x, 'ntid.y': y}
                for name, want in [('laneid', lane), ('lanemask_eq', 1 << lane),
                                   ('lanemask_lt', mask(lane)),
                                   ('lanemask_le', mask(lane + 1)),
                                   ('lanemask_ge', mask(warp_size) ^ mask(lane)),
                                   ('lanemask_gt', mask(warp_size) ^ mask(lane + 1))]:
                    with self.subTest(name=name, lane=lane):
                        self.assertEqual(evaluate(f'mov.u32 %d,%{name};', **inputs), want)
        for name in ('lanemask_le', 'lanemask_ge', 'lanemask_gt'):
            for body in (f'mov.u64 %d,%{name};', f'mov.u32 %d,%{name}x;'):
                self.assertEqual(lower(body), body)
        for body in ['mov.u64 %d,%laneid;', 'mov.u32 %d,%laneid2;',
                     'mov.u32 %d,%warpid;', 'mov.u32 %d,%lanemask_lt,1;']:
            self.assertEqual(lower(body), body)

    def test_float_mma(self):
        import struct
        lanes, group, rows, columns, pair = 32, 4, 16, 8, 2
        rng = random.Random(0)

        def matrix(height):
            return [[rng.randrange(-rows, rows) / group for _ in range(depth)]
                    for _ in range(height)]

        def words(data, start):
            def bits(x):
                return struct.unpack('<I', struct.pack('<f', x))[0]
            if kind == 'tf32':
                return [bits(x) for row in data for x in row[start:start + group]]
            return [(bits(row[k]) >> HALF) | (bits(row[k + 1]) & (mask(HALF) << HALF))
                    for row in data for k in range(start, start + block_size, pair)]

        for kind, depth in FLOAT_MMA_SHAPES:
            block_size = group if kind == 'tf32' else group * pair
            a, bt = matrix(rows), matrix(columns)
            warp = {}
            for block, start in enumerate(range(0, depth, block_size)):
                warp[f'%a{block * pair}'] = words(a[:columns], start)
                warp[f'%a{block * pair + 1}'] = words(a[columns:], start)
                warp[f'%b{block}'] = words(bt, start)
            left = '{%a0,%a1}' if depth == group else '{%a0,%a1,%a2,%a3}'
            right = '{%b0}' if depth == group else '{%b0,%b1}'
            names = ['%a0', '%b0', '%d', '%e']
            dest = '{' + ','.join(names) + '}'
            op = f'mma.sync.aligned.m16n8k{depth}.row.col.f32.{kind}.{kind}.f32'
            body = f'{op} {dest},{left},{right},{{%c0,%c1,%c2,%c3}};'
            with self.subTest(kind=kind, depth=depth):
                self.assertNotEqual(lower(body), body)
                for lane in range(lanes):
                    inputs = {f'c{i}': float(lane - i) for i in range(len(names))}
                    results = matrix_lane(body, warp, inputs, lane, names, a, bt)
                    for i, (actual, dot) in enumerate(results):
                        self.assertEqual(actual, inputs[f'c{i}'] + dot)
            for old, new in [(left, '{%a0}'), (right, '{%b0,%b1,%b2}'),
                             ('%c3', '%__cn_c0'), ('%e', '%d'), (';', ''),
                             ('row.col', 'row.row'), (f'{kind}.{kind}', f'{kind}.f32'),
                             (op, '@%p ' + op), (op + ' ', op)]:
                bad = body.replace(old, new)
                self.assertEqual(lower(bad), bad)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_float_mma(self):
        group = 4
        for sm in ('120', '121'):
            for kind, depth in FLOAT_MMA_SHAPES:
                single_block = depth == group
                left = '{%a,%b}' if single_block else '{%a,%b,%d,%e}'
                right = '{%d}' if single_block else '{%d,%e}'
                op = f'mma.sync.aligned.m16n8k{depth}.row.col.f32.{kind}.{kind}.f32'
                dest = '{%d,%b,%a,%e}'
                body = f'.reg .b32 %e; mov.b32 %e,%a; {op} {dest},{left},{right},{dest};'
                self.compile_body(body + 'add.u32 %d,%d,%b; add.u32 %d,%d,%a; add.u32 %d,%d,%e;',
                                  target=sm, sm=sm, version='8.6')

    def test_half_mma(self):
        import struct
        lanes, rows, columns, depth, pair = 32, 16, 8, 8, 2
        rng = random.Random(0)

        def matrix(height):
            return [[rng.randrange(-lanes, lanes) / (lanes * pair) for _ in range(depth)]
                    for _ in range(height)]

        def packed(values):
            return struct.unpack('<I', struct.pack('<ee', *values))[0]

        def words(data):
            return [packed(row[k:k + pair]) for row in data for k in range(0, depth, pair)]

        a, bt = matrix(rows), matrix(columns)
        warp = {'%a0': words(a[:columns]), '%a1': words(a[columns:]), '%b0': words(bt)}
        for kind, fmt in [('f16', 'ee'), ('f32', 'f')]:
            names = ['%c0', '%c1', '%c2', '%c3']
            if kind == 'f16':
                names = ['%a0', '%a0', '%b0', '%b0']
            dest = '{' + ','.join(names[::len(fmt)]) + '}'
            op = f'mma.sync.aligned.m16n8k8.row.col.{kind}.f16.f16.{kind}'
            body = f'{op} {dest},{{%a0,%a1}},{{%b0}},{dest};'
            with self.subTest(kind=kind):
                self.assertNotEqual(lower(body), body)
                for lane in range(lanes):
                    if kind == 'f16':
                        inputs = {name[1:]: warp[name][lane] for name in names[::pair]}
                    else:
                        inputs = {name[1:]: struct.unpack('<I', struct.pack('<f', lane - i))[0]
                                  for i, name in enumerate(names)}
                    results = list(matrix_lane(body, warp, inputs, lane, names, a, bt))
                    for i in range(0, len(names), len(fmt)):
                        word = inputs[names[i][1:]]
                        initial = struct.unpack('<' + fmt, struct.pack('<I', word))
                        expected = [v + results[i + j][1] for j, v in enumerate(initial)]
                        self.assertEqual(struct.pack('<I', results[i][0]),
                                         struct.pack('<' + fmt, *expected))
            for bad in [body.replace(dest, '{%d}', 1), body.replace('%a0,%a1', '%a0'),
                        body.replace('{%b0}', '{%__cn_i}'), '@%p ' + body,
                        body.replace(op, op[:-3] + ('f32' if kind == 'f16' else 'f16')),
                        body[:-len(dest) - 1] + '{%d};']:
                self.assertEqual(lower(bad), bad)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_half_mma(self):
        for sm in ('120', '121'):
            for kind, dest in [('f16', '{%d,%b}'), ('f32', '{%d,%b,%a,%e}')]:
                op = f'mma.sync.aligned.m16n8k8.row.col.{kind}.f16.f16.{kind}'
                body = f'.reg .b32 %e; mov.b32 %e,%a; {op} {dest},{{%a,%b}},{{%d}},{dest};'
                self.compile_body(body + 'add.u32 %d,%d,%b;', target=sm, sm=sm, version='8.6')

    def test_signed_mma(self):
        lanes, group, depth, columns, pair = 32, 4, 16, 8, 2
        rng = random.Random(0)
        byte_bits = WORD // group
        sign_bit = 1 << (byte_bits - 1)

        def matrix(rows):
            return [[rng.randrange(-sign_bit, sign_bit) for _ in range(depth)] for _ in range(rows)]
        def pack(rows):
            return [int.from_bytes(bytes(x & mask(byte_bits) for x in row[k:k+group]), 'little')
                    for row in rows for k in range(0, depth, group)]
        for height in (8, 16):
            a, bt = matrix(height), matrix(columns)
            warp = {'%a': pack(a[:columns]), '%b': pack(bt), '%e': pack(a[columns:])}
            names = ['%d', '%b', '%a', '%e'][:height // group]
            dest = '{' + ','.join(names) + '}'
            left = '{%a}' if height == columns else '{%a,%e}'
            op = f'mma.sync.aligned.m{height}n8k16.row.col.s32.s8.s8.s32'
            body = f'{op} {dest},{left},{{%b}},{dest};'
            with self.subTest(height=height):
                self.assertNotEqual(lower(body), body)
                for lane in range(lanes):
                    inputs = {key[1:]: words[lane] for key, words in warp.items() if words}
                    inputs['d'] = mask(WORD) if lane % pair else 1 << (WORD - 1)
                    results = matrix_lane(body, warp, inputs, lane, names, a, bt)
                    for i, (actual, dot) in enumerate(results):
                        self.assertEqual(actual, (inputs[names[i][1:]] + dot) & mask(WORD))
            for bad in (body.replace('{%b}', '{%__cn_b}'),
                        body.rsplit(',', 1)[0] + ',%__cn_c0};',
                        body.replace('.s32 ', '.s32'), body[:-1] + ',%d;'):
                self.assertEqual(lower(bad), bad)
            for old, new in [('row.col', 'col.row'), ('s8.s8', 's8.u8'),
                             ('%d', '%b'), ('%d', '%__cn_tmp'), ('%a', '%__cn_x'),
                             ('{%b}', '{%b,%a}'), ('{%b}', '%b'), (';', ''),
                             (op, '@%p ' + op), (left, '{%a,%e,%b}'), ('},', '} ')]:
                bad = body.replace(old, new)
                self.assertEqual(lower(bad), bad)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_signed_mma(self):
        for sm in ('120', '121'):
            for shape, left, dest in [('m8n8k16', '{%a}', '{%d,%b}'),
                                      ('m16n8k16', '{%a,%d}', '{%d,%b,%a,%e}')]:
                op = f'mma.sync.aligned.{shape}.row.col.s32.s8.s8.s32'
                body = f'.reg .b32 %e; mov.b32 %e,%a; {op} {dest},{left},{{%b}},{dest};'
                self.compile_body(body + 'add.u32 %d,%d,%b; add.u32 %d,%d,%a; add.u32 %d,%d,%e;',
                                  target=sm, sm=sm, version='8.6')

    def test_fp8_mma(self):
        import struct
        lanes, group, depth, columns, rows, pair, byte = 32, 4, 32, 8, 16, 2, 8
        sign = 1 << (byte - 1)
        spec = {'e4m3': (3, 7, 0x7e), 'e5m2': (2, 15, 0x7b)}
        rng = random.Random(0)
        fused = ctypes.CDLL(None).fmaf
        fused.argtypes = [ctypes.c_float] * 3
        fused.restype = ctypes.c_float

        def decode(kind, code):
            fraction, bias, maximum = spec[kind]
            exp, tail = divmod(code & (sign - 1), 1 << fraction)
            value = (bool(exp) + tail / (1 << fraction)) * 2.0 ** (max(exp, 1) - bias)
            return -value if code & sign else value

        def matrix(kind, height):
            top = spec[kind][2]
            return [[rng.randrange(top + 1) | rng.choice((0, sign)) for _ in range(depth)]
                    for _ in range(height)]

        def words(data, start):
            return [int.from_bytes(bytes(row[start + k * group + i] for i in range(group)), 'little')
                    for row in data for k in range(group)]
        for prefix in ('', 'kind::f8f6f4.'):
            for left_kind, right_kind in (('e4m3', 'e4m3'), ('e4m3', 'e5m2'),
                                          ('e5m2', 'e4m3'), ('e5m2', 'e5m2')):
                a, bt = matrix(left_kind, rows), matrix(right_kind, columns)
                warp = {}
                for block, start in enumerate(range(0, depth, depth // pair)):
                    warp[f'%a{block * pair}'] = words(a[:columns], start)
                    warp[f'%a{block * pair + 1}'] = words(a[columns:], start)
                    warp[f'%b{block}'] = words(bt, start)
                names = ['%a0', '%b0', '%d', '%e']
                dest = '{' + ','.join(names) + '}'
                op = (f'mma.sync.aligned.m16n8k32.row.col.{prefix}f32.'
                      f'{left_kind}.{right_kind}.f32')
                body = f'{op} {dest},{{%a0,%a1,%a2,%a3}},{{%b0,%b1}},{{%c0,%c1,%c2,%c3}};'
                with self.subTest(prefix=prefix, left=left_kind, right=right_kind):
                    self.assertNotEqual(lower(body), body)
                    for lane in range(lanes):
                        inputs = {f'c{i}': float(lane - i) for i in range(len(names))}
                        regs = evaluate_registers(
                            body, warp=warp, **inputs,
                            **{'tid.x': lane, 'tid.y': 0, 'tid.z': 0, 'ntid.x': lanes, 'ntid.y': 1})
                        for i, name in enumerate(names):
                            row = lane // group + columns * (i // pair)
                            col = pair * (lane % group) + i % pair
                            expected = ctypes.c_float(inputs[f'c{i}']).value
                            # The ISA leaves the order open; the lowering adds
                            # one quad of k slots at a time (ptx_lower_mma.c).
                            for k in [j * (depth // pair) + quad * group + e
                                      for quad in range(group) for j in range(pair)
                                      for e in range(group)]:
                                expected = fused(decode(left_kind, a[row][k]),
                                                 decode(right_kind, bt[col][k]), expected)
                            self.assertEqual(regs[name], expected)
        op = 'mma.sync.aligned.m16n8k32.row.col.f32.e4m3.e5m2.f32'
        body = f'{op} {{%a0,%b0,%d,%e}},{{%a0,%a1,%a2,%a3}},{{%b0,%b1}},{{%c0,%c1,%c2,%c3}};'
        for old, new in [('{%a0,%a1,%a2,%a3}', '{%a0,%a1}'), ('{%b0,%b1}', '{%b0}'),
                         ('{%b0,%b1}', '{%b0,%b1,%b2}'), ('%c3', '%__cn_c0'),
                         ('{%a0,%b0', '{%__cn_x,%b0'), ('e4m3.e5m2', 'e4m3.f32'),
                         ('e4m3.e5m2', 'e4m3.e4m3.s8'), ('row.col', 'col.row'),
                         ('.f32.e4m3', '.f16.e4m3'), ('m16n8k32', 'm16n8k16'),
                         ('row.col.', 'row.col.kind::f8f6f4.sparse.'), (';', ''),
                         (op, '@%p ' + op), (op + ' ', op)]:
            bad = body.replace(old, new)
            self.assertEqual(lower(bad), bad)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_fp8_mma(self):
        for sm in ('120', '121'):
            for prefix in ('', 'kind::f8f6f4.'):
                for kinds in ('e4m3.e4m3', 'e4m3.e5m2', 'e5m2.e4m3', 'e5m2.e5m2'):
                    op = f'mma.sync.aligned.m16n8k32.row.col.{prefix}f32.{kinds}.f32'
                    dest = '{%d,%b,%a,%e}'
                    body = (f'.reg .b32 %e; mov.b32 %e,%a; {op} {dest},{{%a,%b,%d,%e}},'
                            f'{{%d,%e}},{dest};')
                    with self.subTest(sm=sm, op=op):
                        self.compile_body(body + 'add.u32 %d,%d,%b; add.u32 %d,%d,%a;',
                                          target=sm, sm=sm, version='8.6')

    def test_stmatrix(self):
        side, lanes, word_bytes = 8, WORD, WORD // 8
        prefix = 'stmatrix.sync.aligned.m8n8'
        rng = random.Random(0)
        # Each block of eight lanes supplies independent row bases.
        addresses = [i * side * word_bytes for i in rng.sample(range(lanes), lanes)]
        sources = {name: [rng.getrandbits(WORD) for _ in range(lanes)]
                   for name in ('%a', '%b', '%c', '%d')}
        for count in (1, 2, 4):
            names = list(sources)[:count]
            for layout in ('', '.trans'):
                op = f'{prefix}.x{count}{layout}.shared.b16'
                body = f'{op} [%ptr],{{{",".join(names)}}};'
                with self.subTest(op=op):
                    self.assertNotEqual(lower(body), body)
                    stores, expected = [], []
                    for lane in range(lanes):
                        evaluate(body, warp={**sources, '%ptr': addresses},
                                 stores=stores, ptr=addresses[lane],
                                 **{'tid.x': lane, 'tid.y': 0, 'tid.z': 0,
                                    'ntid.x': lanes, 'ntid.y': 1},
                                 **{k[1:]: v[lane] for k, v in sources.items()})
                    for index, name in enumerate(names):
                        elements = [(word >> shift) & mask(HALF)
                                    for word in sources[name] for shift in (0, HALF)]
                        rows = [elements[i:i+side] for i in range(0, len(elements), side)]
                        for row, values in enumerate(zip(*rows) if layout else rows):
                            base = addresses[index * side + row]
                            for col, (lo, hi) in enumerate(zip(values[::2], values[1::2])):
                                expected.append((base + col * word_bytes, lo | (hi << HALF)))
                    self.assertCountEqual(stores, expected)
        good = f'{prefix}.x1.shared.b16 [%ptr],{{%a}};'
        for old, new in [('x1', 'x3'), ('x1', 'x2'), ('shared', 'global'),
                         ('b16', 'b8'), ('%ptr', '%ptr+4'), ('%ptr', '%__cn_n'),
                         ('%a', '%__cn_x'), ('{%a}', '%a'), (';', ''),
                         (prefix, '@%p ' + prefix)]:
            bad = good.replace(old, new)
            self.assertEqual(lower(bad), bad)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_stmatrix(self):
        for count in (1, 2, 4):
            for layout in ('', '.trans'):
                regs = ','.join(['%b'] * count)
                self.compile_body(f'stmatrix.sync.aligned.m8n8.x{count}{layout}.shared.b16 [%a],{{{regs}}};')

    def test_movmatrix(self):
        opcode = 'movmatrix.sync.aligned.m8n8.trans.b16'
        side = 8
        lanes = side * side // 2
        matrix = [[random.Random(row * side + col).getrandbits(HALF)
                   for col in range(side)] for row in range(side)]

        def fragments(rows):
            return [lo | (hi << HALF) for row in rows
                    for lo, hi in zip(row[::2], row[1::2])]

        words = fragments(matrix)
        for lane, expected in enumerate(fragments(list(zip(*matrix)))):
            coords = {'tid.x': lane, 'tid.y': 0, 'tid.z': 0,
                      'ntid.x': lanes, 'ntid.y': 1}
            for src in ('%a', '%d'):
                with self.subTest(lane=lane, src=src):
                    body = f'{opcode} %d,{src};'
                    self.assertNotEqual(lower(body), body)
                    self.assertEqual(evaluate(body, warp=words, **coords,
                                              **{src[1:]: words[lane]}), expected)
        for body in [f'{opcode} %d;', f'{opcode} %d,%a,%b;',
                     f'{opcode} %__cn_n,%a;', f'{opcode} %d,%__cn_t;',
                     f'{opcode} %d,0;', f'@%p {opcode} %d,%a;',
                     'movmatrix.sync.m8n8.trans.b16 %d,%a;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_movmatrix(self):
        for src in ('%a', '%d'):
            self.compile_body(f'movmatrix.sync.aligned.m8n8.trans.b16 %d,{src};')

    def test_half_sign(self):
        for kind in ('f16', 'bf16', 'f16x2', 'bf16x2'):
            bits = WORD if kind.endswith('x2') else HALF
            signs = sum(1 << i for i in range(HALF - 1, bits, HALF))
            for value in (0, signs, mask(bits), mask(HALF), 1 << (HALF - 1)):
                for op, want in [('neg', value ^ signs), ('abs', value & ~signs)]:
                    with self.subTest(kind=kind, op=op, value=value):
                        self.assertEqual(evaluate(f'{op}.{kind} %d,%d;', d=value), want)
        for body in ['neg.f16x4 %d,%s;', 'abs.b16 %d,%s;', 'neg.bf16x2 %d;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_half(self):
        for op in ('neg', 'abs'):
            for kind in ('f16', 'bf16', 'f16x2', 'bf16x2'):
                with self.subTest(op=op, kind=kind):
                    if kind.endswith('x2'):
                        self.compile_body(f'{op}.{kind} %d,%a;')
                    else:
                        self.compile_body('ld.global.b16 %h,[%rd];'
                                          f'{op}.{kind} %h,%h;'
                                          'st.global.b16 [%rd+4],%h;')

    def test_half_arithmetic(self):
        import math
        import operator
        import struct
        rng = random.Random(0)
        sign = 1 << (HALF - 1)
        canonical_nan = sign - 1
        bf_fraction = 7
        bf_bias = 127
        bf_min_exp = 1 - bf_bias

        def decode(bits):
            if kind == 'f16':
                return struct.unpack('<e', struct.pack('<H', bits))[0]
            return struct.unpack('<f', struct.pack('<I', bits << HALF))[0]

        def encode(value):
            if math.isnan(value):
                return canonical_nan
            polarity = sign if math.copysign(1, value) < 0 else 0
            if value == 0:
                return polarity
            if math.isinf(value):
                return polarity | infinity
            if kind == 'f16':
                try:
                    return int.from_bytes(struct.pack('<e', value), 'little')
                except OverflowError:
                    return polarity | infinity
            # Round in units of the bfloat spacing at this exponent.
            exponent = max(bf_min_exp, math.frexp(abs(value))[1] - 1)
            units = round(math.ldexp(abs(value), bf_fraction - exponent))
            code = ((exponent - bf_min_exp) << bf_fraction) + units
            return polarity | min(code, infinity)

        for kind, infinity, one, tie in [('f16', 0x7c00, 0x3c00, 0x1000),
                                         ('bf16', 0x7f80, 0x3f80, 0x3b80)]:
            cases = [(0, sign), (sign, sign), (infinity, infinity), (infinity, 0),
                     (1, 1), (one, tie), (one + 1, tie), (infinity - 1, infinity - 1),
                     (infinity + 1, one), (1, one - 1)]
            cases.extend((rng.getrandbits(HALF), rng.getrandbits(HALF)) for _ in range(64))
            for op, compute in [('add', operator.add), ('sub', operator.sub), ('mul', operator.mul)]:
                with self.subTest(kind=kind, op=op):
                    for a, b in cases:
                        lo = encode(compute(decode(a), decode(b)))
                        hi = encode(compute(decode(b), decode(a)))
                        self.assertEqual(evaluate(f'{op}.{kind} %d,%d,%b;', d=a, b=b), lo)
                        self.assertEqual(evaluate(f'{op}.rn.{kind}x2 %d,%a,%d;',
                                                  a=a | (b << HALF), d=b | (a << HALF)),
                                         lo | (hi << HALF))
        for body in ['mul.sat.f16 %d,%a,%b;', 'sub.bf16 %d,%a;', 'add.f16 %d,%a,1;',
                     'mul.bf16x2 %d,%a,%__cn_v;', 'add.f16 %__cn_lane,%a,%b;',
                     'sub.bf16 %d,%__cn_factor,%b;', 'sub.f16 %d,%a,%b,%c;',
                     '@%p add.f16x2 %d,%a,%b;', 'add.rz.f16 %d,%a,%b;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_half_arithmetic(self):
        for op in ('add', 'sub', 'mul'):
            for kind in ('f16', 'bf16'):
                for rounding in ('', '.rn'):
                    with self.subTest(op=op, kind=kind, rounding=rounding):
                        self.compile_body(f'{op}{rounding}.{kind}x2 %d,%a,%d;')
                        self.compile_body('.reg .b16 %j; ld.global.b16 %h,[%rd];'
                                          'ld.global.b16 %j,[%rd+2];'
                                          f'{op}{rounding}.{kind} %h,%h,%j;'
                                          'st.global.b16 [%rd+4],%h;')

    def test_extrema(self):
        sign = 1 << (HALF - 1)
        canonical_nan = sign - 1
        for kind, infinity in [('f16', 0x7c00), ('bf16', 0x7f80)]:
            ordered = [sign | infinity, sign | (infinity - 1), sign | 1,
                       sign, 0, 1, infinity - 1, infinity]
            cases = ordered + [infinity + 1, mask(HALF)]
            for a in cases:
                for b in cases:
                    numbers = [x for x in ordered if x in (a, b)]
                    for op, want in [('min', numbers[0] if numbers else canonical_nan),
                                     ('max', numbers[-1] if numbers else canonical_nan)]:
                        self.assertEqual(evaluate(f'{op}.{kind} %d,%d,%b;', d=a, b=b), want)
                        high = want if a == b else (sign if op == 'min' else 0)
                        upper_a, upper_b = (a, b) if a == b else (sign, 0)
                        self.assertEqual(evaluate(f'{op}.{kind}x2 %d,%a,%d;',
                                                  a=a | (upper_a << HALF),
                                                  d=b | (upper_b << HALF)),
                                         want | (high << HALF))
        for body in ['min.ftz.f16 %d,%a,%b;', 'max.NaN.bf16 %d,%a,%b;',
                     'min.f16 %d,%a;', 'max.bf16 %__cn_m,%a,%b;', 'max.f16 %d,%a,%__cn_r;',
                     'min.f16x2 %d,%a,1;', 'max.bf16 %d,%a,%b,%d;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_extrema(self):
        for op in ('min', 'max'):
            for kind in ('f16', 'bf16'):
                with self.subTest(op=op, kind=kind):
                    self.compile_body(f'{op}.{kind}x2 %d,%a,%b;')
                    self.compile_body('.reg .b16 %j; ld.global.b16 %h,[%rd];'
                                      'ld.global.b16 %j,[%rd+2];'
                                      f'{op}.{kind} %h,%h,%j;'
                                      'st.global.b16 [%rd+4],%h;')

    def test_pack(self):
        import struct
        rng = random.Random(0)
        infinity = 0x7f800000
        sign = 1 << (WORD - 1)
        half_infinity = 0x7c00
        canonical_nan = 0x7fff

        def reference(x, kind):
            if (x & (sign - 1)) > infinity:
                return canonical_nan
            if kind == 'bf16':
                high, low = divmod(x, 1 << HALF)
                tie = 1 << (HALF - 1)
                return high + (low > tie or (low == tie and high % 2))
            value, = struct.unpack('>f', struct.pack('>I', x))
            try:
                return int.from_bytes(struct.pack('>e', value), 'big')
            except OverflowError:
                return ((x & sign) >> HALF) | half_infinity

        boundaries = [0, 1, 0x33000000, 0x33800000, 0x387fe000, 0x38800000,
                      0x3f801000, 0x3f803000, 0x3f808000, 0x3f818000,
                      0x477ff000, infinity, mask(WORD)]
        values = [(x + delta) & mask(WORD) for x in boundaries for delta in (-1, 0, 1)]
        values += [x | sign for x in values] + [rng.getrandbits(WORD) for _ in range(256)]
        for kind in ('f16', 'bf16'):
            body = f'cvt.rn.{kind}x2.f32 %d,%a,%d;'
            for a, b in zip(values, reversed(values)):
                want = (reference(a, kind) << HALF) | reference(b, kind)
                self.assertEqual(evaluate(body, a=a, d=b), want, (kind, hex(a), hex(b)))
        for body in ['cvt.rz.f16x2.f32 %d,%a,%b;', 'cvt.rn.bf16x2.f32 %d,%a;',
                     'cvt.rn.f16x2.f32 %d,%a,%__cn_y;',
                     'cvt.rn.f16x2.f32 %d,%a,0;', 'cvt.rn.bf16x2.f32 %d,%a,%b,%d;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_pack(self):
        for kind in ('f16', 'bf16'):
            with self.subTest(kind=kind):
                self.compile_body(f'cvt.rn.{kind}x2.f32 %d,%a,%b;')

    def test_fp4(self):
        import struct
        pack = 'cvt.rn.satfinite.e2m1x2.f32 %d,%a,%b;'
        levels = [0, .5, 1, 1.5, 2, 3, 4, 6]
        nibble = 4
        sign = 1 << (WORD - 1)
        for i, (left, right) in enumerate(zip(levels, levels[1:])):
            tie, = struct.unpack('<I', struct.pack('<f', (left + right) / 2))
            for x, want in [(tie - 1, i), (tie, i + (i & 1)), (tie + 1, i + 1)]:
                self.assertEqual(evaluate(pack, a=x, b=x | sign),
                                 (want << nibble) | (1 << (nibble - 1)) | want)
        infinity = 0x7f800000
        for x, want in [(0, 0x08), (infinity, 0x7f), (infinity + 1, 0x77)]:
            self.assertEqual(evaluate(pack, a=x, b=x | sign), want)
        for bad in [pack.replace('.rn', '.rz'), pack.replace('.satfinite', ''),
                    pack.replace(',%b', ''), pack.replace('%a', '%__cn_s'), '@%p ' + pack]:
            self.assertEqual(lower(bad), bad)

    def test_scale_pair(self):
        byte, fraction, bf_fraction = 8, 23, 7
        minimum = 1 << (fraction - 1)
        nan = mask(byte)
        infinity = nan << fraction
        sign = 1 << (WORD - 1)
        unpack = 'cvt.rn.bf16x2.ue8m0x2 %d,%a;'

        def bf(code):
            if code == nan:
                return 0x7fff
            return code << bf_fraction if code else 1 << (bf_fraction - 1)

        for code in range(nan + 1):
            other = nan - code
            self.assertEqual(evaluate(unpack, a=(code << byte) | other),
                             (bf(code) << HALF) | bf(other))
        for mode in ('rp', 'rz'):
            pack = f'cvt.{mode}.satfinite.ue8m0x2.f32 %d,%a,%b;'
            for code in range(nan):
                value = code << fraction if code else minimum
                for delta in (-1, 0, 1):
                    expected = code + (delta > 0 if mode == 'rp' else -(delta < 0))
                    expected = min(nan - 1, max(0, expected))
                    self.assertEqual(evaluate(pack, a=value + delta, b=sign | (value + delta)),
                                     (expected << byte) | expected)
            self.assertEqual(evaluate(pack, a=0, b=infinity), nan - 1)
            self.assertEqual(evaluate(pack, a=infinity + 1, b=sign | infinity), 0xfffe)
            for bad in [pack.replace(mode, 'rn'), pack.replace(',%b', ''),
                        pack.replace('%b', '1'), unpack.replace('%a', '%__cn_r'),
                        unpack.replace('%a', '%a,%b'), '@%p ' + unpack]:
                self.assertEqual(lower(bad), bad)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_block_formats(self):
        for sm in ('120', '121'):
            target = sm + 'f'
            self.compile_body('.reg .b8 %q;cvt.rn.satfinite.e2m1x2.f32 %q,%a,%b;'
                              'cvt.u32.u8 %d,%q;', target, sm, '8.8')
            for mode in ('rp', 'rz'):
                self.compile_body(f'cvt.{mode}.satfinite.ue8m0x2.f32 %h,%a,%b;'
                                  'cvt.rn.bf16x2.ue8m0x2 %d,%h;', target, sm, '8.8')

    def test_fp8(self):
        import struct
        byte = 8
        sign = 1 << (byte - 1)
        nan = sign - 1
        half_nan = mask(HALF - 1)

        def bits(fmt, value):
            return int.from_bytes(struct.pack('>' + fmt, value), 'big')

        formats = {
            'e4m3': dict(fraction=3, bias=7, maximum=0x7e),
            'e5m2': dict(fraction=2, bias=15, maximum=0x7b),
        }
        for kind, spec in formats.items():
            fraction, bias = spec['fraction'], spec['bias']
            maximum = spec['maximum']
            pack = f'cvt.rn.satfinite.{kind}x2.f32 %d,%a,%b;'
            unpack = f'cvt.rn.f16x2.{kind}x2 %d,%a;'

            def decode(code):
                exp, tail = divmod(code, 1 << fraction)
                return (bool(exp) + tail / (1 << fraction)) * 2.0 ** (max(exp, 1) - bias)

            def half(code):
                mag = code & (sign - 1)
                if mag > maximum:
                    if kind == 'e5m2' and mag == maximum + 1:
                        return bits('e', -float('inf') if code & sign else float('inf'))
                    return half_nan
                return bits('e', (-1 if code & sign else 1) * decode(mag))

            for code in range(1 << byte):
                other = mask(byte) - code
                self.assertEqual(evaluate(unpack, a=(code << byte) | other),
                                 (half(code) << HALF) | half(other))
            for code in range(maximum):
                midpoint = bits('f', (decode(code) + decode(code + 1)) / 2)
                for delta, rounded in [(-1, code), (0, code + (code & 1)), (1, code + 1)]:
                    raw = midpoint + delta
                    self.assertEqual(evaluate(pack, a=raw, b=raw | (1 << (WORD - 1))),
                                     (rounded << byte) | sign | rounded)
            for value, expected in [(0., 0), (1e30, maximum), (float('inf'), maximum),
                                    (float('nan'), nan)]:
                low = expected if expected == nan else sign | expected
                self.assertEqual(evaluate(pack, a=bits('f', value), b=bits('f', -value)),
                                 (expected << byte) | low)
            for bad in [pack.replace('.satfinite', ''), pack.replace(',%b', ''),
                        unpack.replace('%a', '%__cn_x'), unpack.replace('%a', '0'),
                        unpack.replace('.rn', '.rz'), '@%p ' + pack]:
                self.assertEqual(lower(bad), bad)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_fp8(self):
        for kind in ('e4m3', 'e5m2'):
            with self.subTest(kind=kind):
                self.compile_body(f'cvt.rn.satfinite.{kind}x2.f32 %h,%a,%b;'
                                  f'cvt.rn.f16x2.{kind}x2 %d,%h;')

    def test_mixed_fma(self):
        import math
        # The bfloat product is half a binary32 subnormal unit. Rounding
        # before adding the accumulator would lose it and leave one unit.
        unit = float.fromhex('0x1p-149')
        bf_tiny = 0x1a00  # 2^-75
        half_inf, bf_inf = 0x7c00, 0x7f80
        for kind, a, b, c, want in [
                ('f16', 0x3e00, 0xc000, 1.0, -2.0),
                ('f16', 1, 1, 0.0, 2.0**-48),
                ('f16', half_inf, 0, 1.0, math.nan),
                ('bf16', bf_tiny, bf_tiny, unit, unit + unit),
                ('bf16', bf_inf, 0xbf80, 1.0, -math.inf),
                ('bf16', 0x8000, 0x3f80, -0.0, -0.0)]:
            for rounding in ('', '.rn'):
                body = f'fma{rounding}.f32.{kind} %d,%h,%k,%d;'
                with self.subTest(body=body, a=a, b=b):
                    self.assertEqual(lower(body).count('fma.rn.f32 '), 1)
                    got = evaluate(body, h=a, k=b, d=c)
                    self.assertEqual(got.hex(), want.hex())
        for body in ['fma.f32.f16 %d,%h,%k;', 'fma.f32.bf16 %d,%h,0,%c;',
                     'fma.f32.f16 %d,%h,%k,%__cn_r;', 'fma.f32.f16 %d,%h,%k,%c,%a;',
                     'fma.rz.f32.f16 %d,%h,%k,%c;', '@%p fma.f32.bf16 %d,%h,%k,%c;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_mixed_fma(self):
        for kind in ('f16', 'bf16'):
            with self.subTest(kind=kind):
                self.compile_body('.reg .b16 %k; ld.global.b16 %h,[%rd];'
                                  'ld.global.b16 %k,[%rd+2];'
                                  f'fma.f32.{kind} %d,%h,%k,%d;')

    def test_mixed(self):
        import struct
        import math
        rng = random.Random(0)
        half_inf, bf_inf = 0x7c00, 0x7f80
        half_normal = 1 << 10  # First normal binary16 encoding.
        for kind, infinity in [('f16', half_inf), ('bf16', bf_inf)]:
            for op in ('add', 'sub'):
                body = f'{op}.f32.{kind} %d,%h,%d;'
                with self.subTest(body=body):
                    for mag in [0, 1, half_normal - 1, half_normal, infinity - 1, infinity,
                                infinity + 1, mask(HALF - 1),
                                *(rng.randrange(infinity) for _ in range(100))]:
                        for sign in (0, 1 << (HALF - 1)):
                            h = mag | sign
                            if kind == 'f16':
                                x, = struct.unpack('<e', struct.pack('<H', h))
                            else:
                                x, = struct.unpack('<f', struct.pack('<I', h << HALF))
                            for y in (0.0, -0.0, 1.5):
                                result = evaluate(body, h=h, d=y)
                                want = x + y if op == 'add' else x - y
                                if math.isnan(want):
                                    self.assertTrue(math.isnan(result))
                                else:
                                    self.assertEqual(struct.pack('<f', result),
                                                     struct.pack('<f', want))
        for body in ['add.f32.f16 %d,%h;', 'sub.f32.bf16 %d,%h,0;',
                     'add.f32.f16 %d,%h,%b,%a;', 'sub.f32.f16 %d,%__cn_x,%d;',
                     'add.sat.f32.bf16 %d,%h,%b;', '@%p sub.f32.f16 %d,%h,%b;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_mixed(self):
        for kind in ('f16', 'bf16'):
            for op in ('add', 'sub'):
                with self.subTest(kind=kind, op=op):
                    self.compile_body(f'ld.global.b16 %h,[%rd];{op}.f32.{kind} %d,%h,%d;')

    def test_tf32(self):
        fraction = 23
        retained = 10
        discarded = fraction - retained
        infinity = 0x7f800000
        canonical_nan = 0x7fffffff
        halfway = 1 << (discarded - 1)
        for sign in (0, 1 << (WORD - 1)):
            for base in (0, 1 << fraction, 0x3f800000, infinity - (1 << discarded), infinity):
                for tail in (0, 1, halfway - 1, halfway, halfway + 1, mask(discarded)):
                    value = base | tail
                    rounded = base + ((tail >= halfway) << discarded)
                    want = canonical_nan if value > infinity else sign | rounded
                    self.assertEqual(evaluate('cvt.rna.tf32.f32 %d,%d;', d=sign | value), want)
        for body in ['cvt.rn.tf32.f32 %d,%a;', 'cvt.rna.tf32.f32 %d,1;',
                     'cvt.rna.tf32.f32 %d,%a,%b;', 'cvt.rna.tf32.f32 %__cn_t,%a;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_tf32(self):
        converted = self.compile_body('cvt.rna.tf32.f32 %d,%a;')
        self.assertNotEqual(converted, self.compile_body('mov.b32 %d,%a;'))

    def test_funnel(self):
        lo, hi = 0x12345678, 0x90abcdef
        pair = (hi << WORD) | lo
        for mode in ('clamp', 'wrap'):
            for shift in (0, 1, WORD - 1, WORD, WORD + 1, mask(WORD)):
                n = min(shift, WORD) if mode == 'clamp' else shift % WORD
                for side, want in [('l', (pair << n) >> WORD), ('r', pair >> n)]:
                    body = f'shf.{side}.{mode}.b32 %d,%a,%b,%d;'
                    self.assertEqual(evaluate(body, a=lo, b=hi, d=shift), want & mask(WORD))
        for body in ['shf.r.wrap.b32 %d,%a,%b;', 'shf.l.clamp.b64 %d,%a,%b,%c;',
                     'shf.r.wrap.b32 %d,%a,%b,%__cn_y;',
                     'shf.r.clamp.b32 %d,%a,%__cn_t,%d;',
                     'shf.l.wrap.b32 %__cn_n,%a,%b,%d;']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_funnel(self):
        for mode in ('clamp', 'wrap'):
            for side in ('l', 'r'):
                with self.subTest(mode=mode, side=side):
                    self.compile_body(f'shf.{side}.{mode}.b32 %d,%a,%b,%d;')

    def test_vector(self):
        for count in (2, 4):
            for kind in ('b32', 'b64', 'f32'):
                stride = int(kind[1:]) // 8
                regs = ','.join(f'%r{i}' for i in range(count))
                for op in ('ld', 'st'):
                    args = f'{{{regs}}},[%ptr]' if op == 'ld' else f'[%ptr],{{{regs}}}'
                    body = lower(f'{op}.global.v{count}.{kind} {args};')
                    self.assertEqual(body.count(f'{op}.global.{kind} '), count)
                    for i in range(count):
                        addr = f'[%ptr+{i * stride}]' if i else '[%ptr]'
                        operands = f'%r{i},{addr}' if op == 'ld' else f'{addr},%r{i}'
                        self.assertIn(f'{op}.global.{kind} {operands};', body)
        for body in ['ld.global.v2.b32 {%x},[%a];', 'ld.global.v2.b64 {%a,%b},[%a];',
                     'ld.global.v2.f32 {%x,%x},[%p];', 'st.global.v4.b32 [%p],{%x,%y};',
                     'ld.global.v2.b32 {%x,%y},[1];', 'st.global.v2.b32 [%a],{%x,%y}']:
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_vector(self):
        for count in (2, 4):
            for kind in ('b32', 'b64', 'f32'):
                regs = ','.join(f'%v{i}' for i in range(count))
                with self.subTest(count=count, kind=kind):
                    self.compile_body(f'.reg .{kind} %v<{count}>;'
                                      f'ld.global.v{count}.{kind} {{{regs}}},[%rd];'
                                      f'st.global.v{count}.{kind} [%rd],{{{regs}}};')

    def test_hints(self):
        for name in ('prefetch.global.L1', 'prefetch.global.L2',
                     'prefetch.local.L1', 'prefetch.local.L2',
                     'prefetch.L1', 'prefetch.L2', 'prefetchu.L1'):
            self.assertEqual(lower(f'{name} [%rd];ret;'), 'ret;')
        self.assertEqual(lower('applypriority.global.L2::evict_normal [%rd],128;ret;'), 'ret;')
        for body in ('prefetchu.L2 [%rd];', 'prefetch.shared.L1 [%rd];',
                     'prefetch.global.L2 [0];', 'prefetch.L1 [%rd]',
                     'prefetch.L1 [%rd,%r];', 'prefetch.L1 %rd;',
                     'applypriority.global.L2::evict_normal [%rd],64;',
                     'applypriority.global.L2::evict_normal [%rd],1280;',
                     'applypriority.global.L2::evict_normal [%rd];',
                     '@%p prefetch.L1 [%rd];'):
            self.assertEqual(lower(body), body)

    def test_serial_grid_controls(self):
        for target in ('sm_121', 'sm_120', 'sm_103', 'sm_100', 'sm_90'):
            for action in ('wait', 'launch_dependents'):
                op = 'griddepcontrol.' + action
                for gap in ('/* barrier */', ' // comment\n', ' /* a */ /* b */ '):
                    with self.subTest(target=target, op=op, gap=gap):
                        body = f'L: {op}{gap};ret;'
                        self.assertEqual(lower(body, target), 'L: ' + '\n' * gap.count('\n') + 'ret;')
                for tail in ('/* unclosed;', '/;', '/* closed */ %r;',
                             '// no terminator;', '/* closed */', '.bad;'):
                    body = op + tail
                    self.assertEqual(lower(body, target), body)

    def test_grid_module_scope(self):
        for target in ('sm_103', 'sm_100', 'sm_90'):
            for action in ('wait', 'launch_dependents'):
                with self.subTest(target=target, action=action):
                    op = f'griddepcontrol.{action};'
                    prefix = f'.version 8.8\n.target {target}\n.entry k() {{ret;}}\n'
                    # Invalid instructions outside a function need a diagnostic.
                    self.assertEqual(lower_module(prefix + op), prefix + op)
                    func = '.func f() { { ' + op + ' } ret; }'
                    self.assertEqual(lower_module(prefix + func),
                                     prefix + '.func f() { {  } ret; }')

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_grid_diagnostic(self):
        for sm in ('103', '100', '90'):
            for action in ('wait', 'launch_dependents'):
                with self.subTest(sm=sm, action=action):
                    module = (f'.version 8.8\n.target sm_{sm}\n.entry k() {{ret;}}\n'
                              f'griddepcontrol.{action};\n')
                    result = subprocess.run(
                        [os.environ['CUDA_NATIVE_PTX_COMPILER'], '--sm', sm],
                        input=lower_module(module).encode(), capture_output=True)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(b'griddepcontrol', result.stderr)
                    self.assertEqual(result.stdout, b'')

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_serial_grid(self):
        add = 'add.u32 %d,%a,%b;'
        body = 'griddepcontrol.wait;' + add + 'griddepcontrol.launch_dependents;'
        for sm in ('103', '100', '90'):
            with self.subTest(sm=sm):
                self.assertEqual(self.compile_body(body, sm, sm, '8.8'),
                                 self.compile_body(add, sm, sm, '8.8'))

    def test_grid(self):
        for action in ('wait', 'launch_dependents'):
            self.assertEqual(lower(f'griddepcontrol.{action};ret;'), 'ret;')
        for body in ('griddepcontrol.wait %r;', 'griddepcontrol.launch;',
                     'griddepcontrol.wait', 'griddepcontrol.waiting;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_hints(self):
        self.compile_body('griddepcontrol.wait;prefetch.global.L1 [%rd];'
                          'applypriority.global.L2::evict_normal [%rd],128;'
                          'griddepcontrol.launch_dependents;')

    def test_permutation(self):
        source = bytes.fromhex('0182ff007f819533')
        low, high = (int.from_bytes(part, 'little') for part in (source[:4], source[4:]))
        modes = {
            'f4e': ('0123', '1234', '2345', '3456'),
            'b4e': ('0765', '1076', '2107', '3210'),
            'rc8': ('0000', '1111', '2222', '3333'),
            'ecl': ('0123', '1123', '2223', '3333'),
            'ecr': ('0000', '0111', '0122', '0123'),
            'rc16': ('0101', '2323', '0101', '2323'),
        }
        for mode, selectors in modes.items():
            for index, order in enumerate(selectors):
                want = bytes(source[int(i)] for i in order)
                self.assertEqual(evaluate(f'prmt.b32.{mode} %d,%a,%b,%d;',
                                          a=low, b=high, d=index | 0xff00),
                                 int.from_bytes(want, 'little'))
        rng = random.Random(0)
        for selector in [0, 0xffff, 0x3210, 0x7654, 0xfedc, 0xba98,
                         *(rng.getrandbits(WORD) for _ in range(64))]:
            expected = bytearray()
            for i in range(4):
                part = selector >> (4 * i)
                byte = source[part & 7]
                expected.append((255 if byte >= 128 else 0) if part & 8 else byte)
            self.assertEqual(evaluate('prmt.b32 %d,%a,%b,%d;', a=low, b=high, d=selector),
                             int.from_bytes(expected, 'little'))
        for body in ('prmt.b32 %d,%a,%b;', 'prmt.b32.f4 %d,%a,%b,%d;',
                     'prmt.b32 %d,%__cn_x,%b,%d;', 'prmt.b64 %d,%a,%b,%d;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_permutation(self):
        for suffix in ('', '.f4e', '.b4e', '.rc8', '.ecl', '.ecr', '.rc16'):
            with self.subTest(mode=suffix):
                self.compile_body(f'prmt.b32{suffix} %d,%a,%b,%d;')

    def test_exit(self):
        self.assertEqual(lower('exit;'), 'ret;')
        self.assertEqual(lower('{exit;}'), '{ret;}')
        self.assertEqual(lower('exit;} .func helper() { exit;'), 'ret;} .func helper() { exit;')
        for body in ('exit %r;', 'exit', 'exitx;', '@%p exit;', '// exit;\n'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_exit(self):
        for sm in ('120', '121'):
            self.compile_body('exit;', sm=sm)
            self.compile_body('exit /* done */;', sm=sm)

    def test_exit_comments(self):
        self.assertEqual(lower('exit /* } */;'), 'ret;')
        self.assertEqual(lower('exit // comment\n;'), 'ret;\n')
        for body in ('exit /;', 'exit /**/ %r;', 'exit /*;', 'exit //;',
                     'exit /*a*/x;', '} .func helper() { exit /**/;'):
            self.assertEqual(lower(body), body)

    def test_uniform_load(self):
        for kind in ('b32', 's32', 'u32', 'f32', 'b64', 's64', 'u64', 'f64'):
            body = f'ldu.global.{kind} %d,[%rd];'
            self.assertEqual(lower(body), body.replace('ldu.', 'ld.'))
        for body in ('ldu.shared.u32 %d,[%rd];', 'ldu.global.bad %d,[%rd];',
                     'ldu.global.u32 %d,%rd;', 'ldu.global.u32 %d,[%rd;',
                     'ldu.global.u32 %d,[%rd+4];', '@%p ldu.global.u32 %d,[%rd];'):
            self.assertEqual(lower(body), body)

    def test_counter(self):
        for op in ('inc', 'dec'):
            body = f'atom.global.{op}.u32 %d,[%rd],%d;'
            for limit in (0, 1, WORD, mask(WORD)):
                for old in (0, 1, WORD, WORD + 1, mask(WORD)):
                    if op == 'inc':
                        want = 0 if old >= limit else old + 1
                    else:
                        want = limit if old == 0 or old > limit else old - 1
                    with self.subTest(op=op, old=old, limit=limit):
                        self.assertEqual(counter_result(body, old, limit), (old, want))
        for body in ('__cn_retry_1: atom.global.inc.u32 %d,[%rd],%a;',
                     'atom.global.inc.s32 %d,[%rd],%a;', 'atom.global.dec.u32 %d,%rd,%a;',
                     'atom.global.inc.u32 %d,[%rd],%a,%b;', 'atom.inc.u32 %d,[%rd],%a;',
                     'atom.global.dec.u32 %d,[%rd],%__cn_x;', 'atom.global.inc.u32 %d,[%rd,%a;',
                     'atom.global.inc.u32 %d,[%rd] %a;', '@%p atom.global.inc.u32 %d,[%rd],%a;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_counters_and_loads(self):
        for sm in ('120', '121'):
            for kind in ('b32', 's32', 'u32', 'f32', 'b64', 's64', 'u64', 'f64'):
                with self.subTest(sm=sm, kind=kind):
                    body = (f'.reg .b64 %v; ldu.global.{kind} %v,[%rd]; cvt.u32.u64 %d,%v;'
                            if kind.endswith('64') else f'ldu.global.{kind} %d,[%rd];')
                    self.compile_body(body, sm=sm)
            for op in ('inc', 'dec'):
                with self.subTest(sm=sm, op=op):
                    self.compile_body(f'atom.global.{op}.u32 %d,[%rd],%a;' * 2, sm=sm)

    def test_product24(self):
        width = 24
        top = 1 << (width - 1)
        for kind in ('s32', 'u32'):
            bounds = (-top, -1, 0, 1, top - 1) if kind == 's32' else (0, 1, top, mask(width))
            for a in bounds:
                for b in bounds:
                    for mode in ('lo', 'hi'):
                        shift = 0 if mode == 'lo' else width * 2 - WORD
                        product = (a * b) >> shift
                        for op in ('mul24', 'mad24'):
                            args = '%d,%a,%b' + (',%d' if op == 'mad24' else '')
                            body = f'{op}.{mode}.{kind} {args};'
                            want = product + (mask(WORD) if op == 'mad24' else 0)
                            with self.subTest(body=body, a=a, b=b):
                                self.assertEqual(evaluate(body, a=a & mask(WORD), b=b & mask(WORD),
                                                          d=mask(WORD)), want & mask(WORD))
        for body in ('mul24.lo.s32 %d,%a;', 'mad24.hi.u32 %d,%a,%b;',
                     'mad24.hi.sat.s32 %d,%a,%b,%d;', 'mul24.lo.u32 %d,%a,%__cn_x;'):
            self.assertEqual(lower(body), body)

    def test_sad(self):
        for width in (HALF, WORD, DOUBLE):
            top = 1 << (width - 1)
            for kind in ('s', 'u'):
                bounds = (-top, -1, 0, top - 1) if kind == 's' else (0, 1, top, mask(width))
                for a in bounds:
                    for b in bounds:
                        body = f'sad.{kind}{width} %d,%a,%b,%d;'
                        want = (abs(a - b) + mask(width)) & mask(width)
                        with self.subTest(body=body, a=a, b=b):
                            self.assertEqual(evaluate(body, a=a & mask(width), b=b & mask(width),
                                                      d=mask(width)), want)
        for body in ('sad.b32 %d,%a,%b,%d;', 'sad.s16 %d,%a,%b;',
                     'sad.u64 %d,%a,%b,%__cn_x;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_products(self):
        for sm in ('120', '121'):
            for kind in ('s', 'u'):
                for mode in ('hi', 'lo'):
                    for op in ('mul24', 'mad24'):
                        args = '%d,%a,%b' + (',%d' if op == 'mad24' else '')
                        with self.subTest(sm=sm, kind=kind, mode=mode, op=op):
                            self.compile_body(f'{op}.{mode}.{kind}32 {args};', sm=sm)
                for width, body in (
                    (HALF, 'cvt.u16.u32 %h,%a; sad.K %h,%h,%h,%h; cvt.u32.u16 %d,%h;'),
                    (WORD, 'sad.K %d,%a,%b,%d;'),
                    (DOUBLE, '.reg .b64 %v; sad.K %v,%rd,%rd,%rd; cvt.u32.u64 %d,%v;')):
                    with self.subTest(sm=sm, kind=kind, width=width):
                        self.compile_body(body.replace('.K', f'.{kind}{width}'), sm=sm)

    def test_packed_video(self):
        rng = random.Random(WORD)
        for lanes in (2, 4):
            width = WORD // lanes
            for op in video_ops(lanes):
                for a, b in [(mask(WORD), 1), (1, mask(WORD)), (0, 0)] + [
                        (rng.getrandbits(WORD), rng.getrandbits(WORD)) for _ in range(WORD)]:
                    expected = 0
                    for shift in range(0, WORD, width):
                        x, y = (a >> shift) & mask(width), (b >> shift) & mask(width)
                        value = {'add': x + y, 'sub': x - y, 'absdiff': abs(x - y),
                                 'min': min(x, y), 'max': max(x, y), 'avrg': (x + y + 1) // 2}[op]
                        expected |= (value & mask(width)) << shift
                    body = f'v{op}{lanes}.u32.u32.u32 %d,%d,%a,%b;'
                    with self.subTest(op=op, lanes=lanes, a=a, b=b):
                        self.assertEqual(evaluate(body, d=a, a=b, b=mask(WORD)), expected)
        for body in ('vadd4.u32.u32.u32 %d,%a,%b;', 'vadd2.u32.u32.u32 %d,%a,%b,%__cn_t;',
                     'vmin4.u32.u32.u32 %d,%a.b0,%b,%c;', 'vmax2.u32.u32.u32.sat %d,%a,%b,%c;',
                     'vavrg2.s32.u32.u32 %d,%a,%b,%c;', 'vadd3.u32.u32.u32 %d,%a,%b,%c;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_packed_video(self):
        for sm in ('120', '121'):
            for lanes in (2, 4):
                for op in video_ops(lanes):
                    with self.subTest(sm=sm, lanes=lanes, op=op):
                        self.compile_body(f'v{op}{lanes}.u32.u32.u32 %d,%a,%b,%d;', sm=sm)

    def test_scalar_video(self):
        bounds = (0, 1, mask(WORD - 1), 1 << (WORD - 1), mask(WORD))
        for a in bounds:
            for b in bounds:
                for op, value in (('add', a + b), ('sub', a - b), ('absdiff', abs(a - b)),
                                  ('min', min(a, b)), ('max', max(a, b))):
                    body = f'v{op}.u32.u32.u32 %d,%d,%b;'
                    with self.subTest(op=op, a=a, b=b):
                        self.assertEqual(evaluate(body, d=a, b=b), value & mask(WORD))
        for body in ('vsub.u32.u32.u32 %d,%a,%b,%c;', 'vmax.u32.u32.u32 %d,%a;',
                     'vadd.u32.u32.u32.sat %d,%a,%b;', 'vadd.u32.u32.u32 %d,%a,%__cn_t;',
                     'vmin.u32.u32.u32 %d,%a,%b.h0;', 'vabsdiff.u32.u32.s32 %d,%a,%b;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_scalar_video(self):
        for sm in ('120', '121'):
            for op in ('add', 'sub', 'min', 'max', 'absdiff'):
                with self.subTest(sm=sm, op=op):
                    self.compile_body(f'v{op}.u32.u32.u32 %d,%a,%b;', sm=sm)

    def test_bfind(self):
        for width in (WORD, DOUBLE):
            sign = 1 << (width - 1)
            for kind in ('s', 'u'):
                for value in (0, 1, sign - 1, sign, sign + 1, mask(width) - 1, mask(width)):
                    bits = value ^ mask(width) if kind == 's' and value >= sign else value
                    for modifier in ('', '.shiftamt'):
                        body = f'bfind{modifier}.{kind}{width} %d,%a;'
                        want = bits.bit_length() - 1
                        if bits and modifier:
                            want = width - bits.bit_length()
                        with self.subTest(body=body, value=value):
                            self.assertEqual(evaluate(body, a=value), want & mask(WORD))
        for body in ('bfind.b32 %d,%a;', 'bfind.u32 %d;', 'bfind.s64 %d,%__cn_x;'):
            self.assertEqual(lower(body), body)

    def test_szext(self):
        for mode in ('wrap', 'clamp'):
            for kind in ('s32', 'u32'):
                for length in (0, 1, HALF, WORD - 1, WORD, WORD + 1, mask(WORD)):
                    size = length % WORD if mode == 'wrap' else min(WORD, length)
                    for value in (0, 1, mask(WORD), mask(HALF), 1 << (WORD - 1)):
                        want = value & mask(size)
                        if kind == 's32' and size and want >> (size - 1):
                            want -= 1 << size
                        body = f'szext.{mode}.{kind} %d,%d,%n;'
                        with self.subTest(body=body, value=value, length=length):
                            self.assertEqual(evaluate(body, d=value, n=length), want & mask(WORD))
        for body in ('szext.clamp.b32 %d,%a,%n;', 'szext.wrap.s32 %d,%n;',
                     'szext.wrap.s32 %d,%a,%__cn_x;'):
            self.assertEqual(lower(body), body)

    def test_dp2a(self):
        def extend(value, width, kind):
            part = value & mask(width)
            return part - (1 << width) if kind == 's32' and part >> (width - 1) else part

        rng = random.Random(WORD)
        for offset, mode in ((0, 'lo'), (HALF, 'hi')):
            for left in ('s32', 'u32'):
                for right in ('s32', 'u32'):
                    body = f'dp2a.{mode}.{left}.{right} %d,%d,%b,%c;'
                    for _ in range(WORD):
                        a, b, c = (rng.getrandbits(WORD) for _ in range(3))
                        want = c + sum(extend(a >> (i * HALF), HALF, left) *
                                       extend(b >> (offset + i * BYTE_BITS), BYTE_BITS, right)
                                       for i in range(2))
                        with self.subTest(body=body, a=a, b=b, c=c):
                            self.assertEqual(evaluate(body, d=a, b=b, c=c), want & mask(WORD))
        for body in ('dp2a.lo.u32 %d,%a,%b,%c;', 'dp2a.hi.s32.u32 %d,%a,%b;',
                     'dp2a.lo.s32.s32 %d,%a,%b,%__cn_t;', 'dp2a.hi.s32.b32 %d,%a,%b,%c;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_integer_fields(self):
        for sm in ('120', '121'):
            for kind in ('s', 'u'):
                for mode in ('clamp', 'wrap'):
                    self.compile_body(f'szext.{mode}.{kind}32 %d,%a,%b;', sm=sm)
                for modifier in ('', '.shiftamt'):
                    self.compile_body(f'bfind{modifier}.{kind}32 %d,%a;', sm=sm)
                    self.compile_body(f'bfind{modifier}.{kind}64 %d,%rd;', sm=sm)
                for mode in ('lo', 'hi'):
                    for right in ('s32', 'u32'):
                        self.compile_body(f'dp2a.{mode}.{kind}32.{right} %d,%a,%b,%d;', sm=sm)

    def test_lop3(self):
        # PTX ISA lop3 input patterns enumerate the eight Boolean triples.
        patterns = (0xf0, 0xcc, 0xaa)
        a, b, c = [int.from_bytes(bytes([v]) * (WORD // BYTE_BITS), 'little')
                   for v in patterns]
        for table in range(1 << BYTE_BITS):
            body = f'lop3.b32 %d,%a,%b,%d,{table:#x};'
            expected = int.from_bytes(bytes([table]) * (WORD // BYTE_BITS), 'little')
            with self.subTest(table=table):
                self.assertEqual(evaluate(body, a=a, b=b, d=c), expected)
        for suffix in ('256;', '-1;', '0x;', '1x;', '%r;', '1,2;', '0', '0x100;', '010;', 'a;', ' ;'):
            body = 'lop3.b32 %d,%a,%b,%c,' + suffix
            self.assertEqual(lower(body), body)
        for body in ('lop3.b32 %d,%a,%b,0;', 'lop3.b32 %d,%__cn_x,%a,%b,0;',
                     'lop3.b64 %d,%a,%b,%c,0;'):
            self.assertEqual(lower(body), body)
        self.assertEqual(evaluate('lop3.b32 %d,%a,%b,%c,90;', a=a, b=b, c=c), a ^ c)

    def test_bfi(self):
        for width in (WORD, DOUBLE):
            top = 1 << width
            positions = (0, 1, width - 1, width, width + 1, mask(BYTE_BITS), 1 << BYTE_BITS)
            for pos in positions:
                for length in positions:
                    a, d = (top - 1) // 3, (top - 1) // 5
                    start = pos & mask(BYTE_BITS)
                    field = mask(length & mask(BYTE_BITS)) << start
                    want = ((d & ~field) | ((a << start) & field)) % top
                    body = f'bfi.b{width} %d,%a,%d,%p,%n;'
                    with self.subTest(width=width, pos=pos, length=length):
                        self.assertEqual(evaluate(body, a=a, d=d, p=pos, n=length), want)
        for body in ('bfi.b32 %d,%a,%b,%p;', 'bfi.b16 %d,%a,%b,%p,%n;',
                     'bfi.b64 %d,%a,%b,%p,%__cn_x;'):
            self.assertEqual(lower(body), body)

    def test_bmsk(self):
        for mode in ('clamp', 'wrap'):
            limits = (0, 1, WORD - 1, WORD, WORD + 1, mask(WORD))
            for pos in limits:
                for length in limits:
                    start = pos % WORD if mode == 'wrap' else min(pos, WORD)
                    size = length % WORD if mode == 'wrap' else min(length, WORD)
                    want = (mask(size) << start) & mask(WORD)
                    body = f'bmsk.{mode}.b32 %d,%d,%n;'
                    with self.subTest(body=body, pos=pos, length=length):
                        self.assertEqual(evaluate(body, d=pos, n=length), want)
        for body in ('bmsk.b32 %d,%a,%b;', 'bmsk.wrap.b32 %d,%a;',
                     'bmsk.clamp.b32 %d,%a,%__cn_x;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_fields(self):
        for sm in ('120', '121'):
            for body in ('lop3.b32 %d,%a,%b,%d,0x96;', 'lop3.b32 %d,%a,%b,%d,255;',
                         'bfi.b32 %d,%a,%d,%a,%b;',
                         '.reg .b64 %v; bfi.b64 %v,%rd,%rd,%a,%b; cvt.u32.u64 %d,%v;',
                         'bmsk.clamp.b32 %d,%a,%b;', 'bmsk.wrap.b32 %d,%a,%b;'):
                with self.subTest(sm=sm, body=body):
                    self.compile_body(body, sm=sm)

    def test_classify(self):
        import math
        import struct
        for width, fmt, fraction in ((WORD, 'f', 23), (DOUBLE, 'd', 52)):
            normal = 1 << fraction
            infinity = mask(width - fraction - 1) << fraction
            for magnitude in (0, 1, normal - 1, normal, infinity - 1,
                              infinity, infinity + 1, infinity | mask(fraction)):
                for sign in (0, 1 << (width - 1)):
                    bits = magnitude | sign
                    value, = struct.unpack('<' + fmt, bits.to_bytes(width // BYTE_BITS, 'little'))
                    checks = {'finite': math.isfinite(value), 'infinite': math.isinf(value),
                              'number': not math.isnan(value), 'notanumber': math.isnan(value),
                              'normal': normal <= magnitude < infinity,
                              'subnormal': 0 < magnitude < normal}
                    for op, want in checks.items():
                        body = f'testp.{op}.f{width} %p,%a;'
                        with self.subTest(body=body, bits=bits):
                            self.assertEqual(evaluate_registers(body, a=bits)['%p'], want)
        for body in ('testp.nan.f32 %p,%a;', 'testp.normal.f16 %p,%a;',
                     'testp.finite.f32 %p;', 'testp.number.f64 %p,%__cn_t;',
                     'testp.infinite.f32 %p,%a,%b;', '@%q testp.finite.f32 %p,%a;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_classify(self):
        for sm in ('120', '121'):
            for width in (WORD, DOUBLE):
                source = '%a' if width == WORD else '%rd'
                for op in ('finite', 'infinite', 'number', 'notanumber', 'normal', 'subnormal'):
                    with self.subTest(width=width, op=op, sm=sm):
                        self.compile_body(f'.reg .pred %p; testp.{op}.f{width} %p,{source};'
                                          '@%p mov.b32 %d,%a;', sm=sm)

    def test_slct(self):
        for kind in ('b32', 'u32', 's32', 'f32'):
            for sign in (0, 1, mask(WORD - 1), 1 << (WORD - 1), mask(WORD)):
                with self.subTest(kind=kind, sign=sign):
                    a, b = mask(WORD), 1
                    self.assertEqual(evaluate(f'slct.{kind}.s32 %d,%a,%b,%d;',
                                              a=a, b=b, d=sign),
                                     b if sign >> (WORD - 1) else a)
        for body in ('slct.b32.f32 %d,%a,%b,%c;', 'slct.b32.s32 %d,%a,%b;',
                     'slct.x32.s32 %d,%a,%b,%c;', 'slct.b32.s32 %d,%a,%b,%__cn_t;'):
            self.assertEqual(lower(body), body)

    def test_set(self):
        import operator
        for source in ('u32', 's32'):
            for kind in ('s32', 'u32', 'f32'):
                truth = FLOAT_ONE if kind == 'f32' else mask(WORD)
                for cmp in ('eq', 'ne', 'lt', 'le', 'gt', 'ge'):
                    for a, b in ((0, 0), (1, 0), (0, 1), (mask(WORD), 0),
                                     (mask(WORD - 1), 1 << (WORD - 1)),
                                     (1 << (WORD - 1), mask(WORD - 1))):
                        left = signed_word(a) if source == 's32' else a
                        right = signed_word(b) if source == 's32' else b
                        want = truth if getattr(operator, cmp)(left, right) else 0
                        body = f'set.{cmp}.{kind}.{source} %d,%d,%b;'
                        with self.subTest(body=body, a=a, b=b):
                            self.assertEqual(evaluate(body, d=a, b=b), want)
        for body in ('set.bad.u32.s32 %d,%a,%b;', 'set.lt.b32.s32 %d,%a,%b;',
                     'set.eq.u32.u32 %d,%a;', 'set.eq.s32.s32 %d,%a,%__cn_t;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_selection(self):
        for sm in ('120', '121'):
            for kind in ('b32', 'u32', 's32', 'f32'):
                with self.subTest(kind=kind, sm=sm):
                    self.compile_body(f'slct.{kind}.s32 %d,%a,%b,%d;', sm=sm)
            for source in ('s32', 'u32'):
                for kind in ('u32', 's32', 'f32'):
                    for cmp in ('eq', 'ne', 'lt', 'le', 'gt', 'ge'):
                        with self.subTest(source=source, kind=kind, cmp=cmp, sm=sm):
                            self.compile_body(f'set.{cmp}.{kind}.{source} %d,%a,%b;', sm=sm)

    def test_cnot(self):
        for value in (0, 1, 2, 1 << (WORD - 1), mask(WORD)):
            self.assertEqual(evaluate('cnot.b32 %d,%d;', d=value), int(value == 0))
        for body in ('cnot.u32 %d,%a;', 'cnot.b32 %d;', 'cnot.b32 %d,%a,%b;',
                     '@%p cnot.b32 %d,%a;'):
            self.assertEqual(lower(body), body)

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER')
    def test_native_cnot(self):
        for sm in ('120', '121'):
            with self.subTest(sm=sm):
                self.compile_body('cnot.b32 %d,%a;', sm=sm)

    def test_multiple(self):
        body = 'abs.s32 %d,%s; /* next */ brev.b32 %d,%d;'
        self.assertEqual(evaluate(body, s=-1), 1 << (WORD - 1))

    @unittest.skipUnless(os.getenv('CUDA_NATIVE_PTX_COMPILER'), 'set CUDA_NATIVE_PTX_COMPILER to the native helper path')
    def test_native(self):
        for op in ('abs.s16', 'abs.s32', 'abs.s64', 'popc.b32', 'popc.b64',
                   'clz.b32', 'clz.b64', 'brev.b32', 'brev.b64',
                   'copysign.f32', 'copysign.f64'):
            with self.subTest(op=op):
                name, kind = op.split('.')
                width = int(kind[1:])
                out = WORD if name in ('popc', 'clz') else width
                args = '%dst,%src,%dst' if name == 'copysign' else '%dst,%src'
                body = lower(f'{op} {args};')
                self.assertNotIn(op, body)
                dst_kind = kind if name in ('copysign', 'abs') else f'b{out}'
                kernel = f""".version 8.0
.target sm_80
.address_size 64
.visible .entry scalar(.param .u64 ptr) {{
.reg .b64 %rd; .reg .{kind} %src; .reg .{dst_kind} %dst;
ld.param.u64 %rd,[ptr]; ld.global.b{width} %src,[%rd]; mov.b{out} %dst,1;
{body}
st.global.b{out} [%rd],%dst; ret; }}"""
                result = subprocess.run([os.environ['CUDA_NATIVE_PTX_COMPILER'],
                                         '--sm', '120'], input=kernel.encode(),
                                        capture_output=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(b'entry scalar ', result.stdout)

    def test_lines(self):
        body = 'abs.s32 %d,\n%s;\nret;'
        self.assertEqual(lower(body).count('\n'), body.count('\n'))

    def test_directives(self):
        for prefix in ['.loc 1 2 3\n', '.file 1 "src.cu"\n', '// %__cn_x\n',
                       '.pragma "%__cn_y";', '/* %__cn_ */']:
            with self.subTest(prefix=prefix):
                result = lower(prefix + 'abs.s32 %d,%s;')
                self.assertTrue(result.startswith(prefix))
                self.assertNotIn('abs.s32', result)

    def test_preserve(self):
        for body in ['// abs.s32 %d,%a;\n', '/* brev.b32 %d,%a; */',
                     '.pragma "clz.b64 %d,%a;";', 'abs.u32 %d,%a;', 'copysign.f16 %d,%s,%d;',
                     'copysign.f64 %d,%s;', 'clz.b32 %d,();',
                     'popc.b16 %d,%a;', 'brev.b32 %d;', 'clz.b64 %d,%a,%b;',
                     'abs.s32 1,%a;', 'abs.s32 %d,%a', 'fake.abs.s32 %d,%a;',
                     'mov.b32 %d, %a;', '/* unfinished', '/*', '//',
                     'abs.s32 %__cn_x,%s;', '@%p abs.s32 %d,%s;',
                     'abs.s32 %d,%' + 'a' * 256 + ';', '"unfinished']:
            self.assertEqual(lower(body), body)


if __name__ == '__main__':
    unittest.main()
