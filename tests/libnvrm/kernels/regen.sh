#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# regen.sh - compile the launch probe's kernel and write the two headers that carry its bytes:
#   lib/libnvrm/nvrm_fake_kernel.h    the SASS only (the fake backend runs this one kernel)
#   tests/libnvrm/launch_kernel.h     the kernel's numbers, and the golden QMD of the tests (its nonzero dwords)
#
# The kernel is PTX (store_const.ptx here: it stores a 32-bit value to a global address, both of them
# parameters), compiled by nvptx-compile, the PTX helper of our Mesa fork (mesa-cloudbsd, Track #2426), for the
# card's shader model; its constant buffer 0 is the one of nvrm_compute_abi.h (grid at 0x00, block at 0x0c,
# parameters at 0x20).  The golden QMD is what NAK, the compiler of the same fork, writes (nak_fill_qmd) for a
# kernel of 24 registers, one block of one thread, and constant buffer 0 of 16 bytes at 0x2000000
# (gen_store_const.c), so the tests can compare the library's QMD with NAK's byte for byte.
#
# usage: regen.sh MESA_BUILD_DIR NVPTX_COMPILE
#   MESA_BUILD_DIR  a configured and built meson directory of the fork with src/nouveau/compiler/libnak.a and
#                   libnak_rs.a, src/compiler/nir/libnir.a, src/compiler/libcompiler.a and
#                   src/util/libmesa_util.a built; its compile_commands.json gives the include flags.
#   NVPTX_COMPILE   the nvptx-compile binary (built from the branch agent/2426-nvptx-compile or later:
#                   ninja -C <builddir> src/nouveau/compiler/ptx/nvptx-compile)
# Environment: SM (default 120) and CLS (default 0xcec0): the shader model and the compute class to compile for.
#
# Nothing else in the repository needs Mesa: the headers are committed.
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH
[ $# -eq 2 ] || { echo "usage: regen.sh MESA_BUILD_DIR NVPTX_COMPILE" >&2; exit 2; }
B=$(CDPATH= cd -- "$1" && pwd)
NVPTX=$2
[ -x "$NVPTX" ] || { echo "regen.sh: $NVPTX is not an executable" >&2; exit 2; }
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../../.." && pwd)
SM=${SM:-120}
CLS=${CLS:-0xcec0}
TMPD=$(mktemp -d "${TMPDIR:-/var/tmp}/nvrm-regen.XXXXXX")
trap 'rm -rf "$TMPD"' EXIT

python3 -I - "$B" "$TMPD/flags.txt" <<'PY'
import json, os, shlex, sys
b, out = sys.argv[1], sys.argv[2]
for e in json.load(open(os.path.join(b, 'compile_commands.json'))):
    if e['file'].endswith('nak_nir.c'):
        flags = []
        for x in shlex.split(e['command']):
            if x.startswith('-I') and not x.startswith('-I/'):
                x = '-I' + os.path.normpath(os.path.join(e['directory'], x[2:]))
            if x.startswith('-I') or x.startswith('-D'):
                flags.append(x)
        open(out, 'w').write('\n'.join(flags) + '\n')
        sys.exit(0)
sys.exit('no nak_nir.c in compile_commands.json')
PY
# the flags come one per line, and go into the argument list as they are
set --
while IFS= read -r _flag; do set -- "$@" "$_flag"; done < "$TMPD/flags.txt"
cc -std=gnu11 -O1 "$@" -o "$TMPD/gen" "$HERE/gen_store_const.c" \
    "$B/src/nouveau/compiler/libnak.a" "$B/src/nouveau/compiler/libnak_rs.a" "$B/src/compiler/nir/libnir.a" \
    "$B/src/compiler/libcompiler.a" "$B/src/compiler/rust/libcompiler_bindings.a" \
    "$B/src/compiler/rust/libcompiler_c_helpers.a" "$B/src/util/libmesa_util.a" "$B/src/util/libmesa_util_simd.a" \
    "$B/src/util/blake3/libblake3.a" "$B/src/c11/impl/libmesa_util_c11.a" \
    -L/usr/local/lib -lm -lz -lzstd -lexpat -lpthread -lexecinfo -lstdc++
(cd "$TMPD" && ./gen "$SM" "$CLS" > /dev/null 2> gen.log)
cat "$TMPD/gen.log" >&2
# the golden QMD says LK_GOLDEN_GPRS registers: the shader NAK compiled for it must have that many
_gprs=$(sed -n '1s/.*num_gprs \([0-9]*\).*/\1/p' "$TMPD/gen.log")
"$NVPTX" --sm "$SM" < "$HERE/store_const.ptx" > "$TMPD/img.bin"
"$NVPTX" --sm "$SM" --json < "$HERE/store_const.ptx" > "$TMPD/img.json"

python3 -I - "$TMPD" "$REPO" "$SM" "$CLS" "$HERE/store_const.ptx" "$_gprs" <<'PY'
import json, os, sys
tmp, repo, sm, cls, ptx, golden_gprs = sys.argv[1:7]
img = open(os.path.join(tmp, 'img.bin'), 'rb').read()
qmds = open(os.path.join(tmp, 'qmd.bin'), 'rb').read()
cases = [list(map(int, l.split())) for l in open(os.path.join(tmp, 'cases.txt'))]
assert len(qmds) == 384 * len(cases)
meta = json.load(open(os.path.join(tmp, 'img.json')))
k = meta['kernels'][0]
# NVPTXIMG 1: "entry <name> <code_bytes> <gprs> <shared> <local>\n<code>\nend\n"
first, rest = img.split(b'\n', 1)
assert first == b'NVPTXIMG 1'
line, rest = rest.split(b'\n', 1)
f = line.split()
assert f[0] == b'entry' and f[1].decode() == k['name']
n = int(f[2])
code = rest[:n]
assert rest[n:] == b'\nend\n'
assert len(code) == k['code_bytes'] and int(f[3]) == k['gprs']
assert k['shared_bytes'] == 0 and k['local_bytes'] == 0
assert int(golden_gprs) == k['gprs'], 'the golden QMD is for %s registers, the kernel has %d' % (golden_gprs, k['gprs'])
src = open(ptx).read().rstrip('\n').split('\n')
import struct

arrays = ''
table = ''
for n, c in enumerate(cases):
    q = qmds[384 * n:384 * (n + 1)]
    # the QMD as hex text, 128 characters to a literal, little-endian bytes as stored
    hx = q.hex()
    lits = '\n'.join('\t"%s"' % hx[o:o + 128] for o in range(0, len(hx), 128))
    arrays += 'static const char lk_golden_%d[] =\n%s;\n' % (n, lits)
    table += '\t{ %d, { %d, %d, %d }, { %d, %d, %d }, %d, %d, lk_golden_%d },\n' % (c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], n)


def arr(name, data):
    lines = []
    for i in range(0, len(data), 8):
        lines.append('\t' + ', '.join('0x%02x' % b for b in data[i:i + 8]) + ',')
    return 'static const uint8_t %s[%d] = {\n%s\n};\n' % (name, len(data), '\n'.join(lines))


banner = '''/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * GENERATED by tests/libnvrm/kernels/regen.sh with nvptx-compile (the PTX helper of our Mesa fork, MIT) and NAK:
 * do not edit by hand.
 *
 * The kernel "%s", for SM%s (compute class %s): %d bytes of code, %d registers, %d bytes of parameters.
 * Its PTX:
%s
 */
''' % (k['name'], sm, cls, k['code_bytes'], k['gprs'], k['param_bytes'], '\n'.join(' *   ' + l for l in src))

fake = banner + '''#ifndef _NVRM_FAKE_KERNEL_H_
#define _NVRM_FAKE_KERNEL_H_

#include <stdint.h>

/* The one program the fake backend's compute engine runs.  It reads the address from the parameter bytes 0..7 and
 * the value from the bytes 8..11, which are at 0x20 of constant buffer 0 (nvrm_compute_abi.h). */
%s
#endif
''' % arr('nvrm_fake_store_const_code', code)
open(os.path.join(repo, 'lib/libnvrm/nvrm_fake_kernel.h'), 'w').write(fake)

test = banner + '''#ifndef _LAUNCH_KERNEL_H_
#define _LAUNCH_KERNEL_H_

#include <stdint.h>

#define LK_SM		%s
#define LK_CLASS	%s
#define LK_NUM_GPRS	%d
#define LK_PARAM_BYTES	%d
/* the parameters, in the order of the PTX: the address at 0, the value at 8 */
#define LK_PARAM_TARGET_OFF	0
#define LK_PARAM_VALUE_OFF	8
/* The code of the kernel is nvrm_fake_store_const_code of lib/libnvrm/nvrm_fake_kernel.h (one copy).
 * The QMDs below are NAK's (nak_fill_qmd) for a kernel of LK_GOLDEN_GPRS registers, the program at
 * LK_QMD_CODE_VA. */
#define LK_GOLDEN_GPRS	%s
#define LK_GOLDEN_CBUF_BYTES	16
#define LK_QMD_CODE_VA	0x1000000ULL
#define LK_QMD_CBUF_VA	0x2000000ULL

/* A launch and the QMD NAK writes for it: the constant buffers are index i, 16 * (i + 1) bytes, at
 * LK_QMD_CBUF_VA + 0x1000 * i; the code is at LK_QMD_CODE_VA. */
typedef struct lk_case {
	uint32_t	smem, block[3], grid[3], barriers, ncbufs;
	const char	*hex;		/* the QMD, 384 bytes as 768 hex digits */
} lk_case;

%s
static const lk_case lk_cases[] = {
%s};
#endif
''' % (sm, cls, k['gprs'], k['param_bytes'], golden_gprs, arrays, table)
open(os.path.join(repo, 'tests/libnvrm/launch_kernel.h'), 'w').write(test)
PY
echo "wrote lib/libnvrm/nvrm_fake_kernel.h and tests/libnvrm/launch_kernel.h"
