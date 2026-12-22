# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Build the PTX lowering sources into a shared library for the Python tests."""
import ctypes
import os
from pathlib import Path
import subprocess
import tempfile

SOURCE = Path(__file__).resolve().parents[1] / 'lib/cuda-native/ptxas'


def load_ptx_lower():
    """Return the lowering library built into the assigned scratch directory."""
    if not os.environ.get('TMPDIR'):
        raise RuntimeError('set TMPDIR to the assigned scratch directory')
    with tempfile.TemporaryDirectory(dir=os.environ['TMPDIR']) as tmp:
        so = Path(tmp) / 'lower.so'
        subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-shared', '-fPIC',
                        *sorted(SOURCE.glob('ptx_lower*.c')), '-o', so], check=True)
        library = ctypes.CDLL(str(so))
    library.ptx_lower.restype = ctypes.c_void_p
    library.ptx_lower.argtypes = [ctypes.c_char_p, ctypes.c_size_t,
                                  ctypes.POINTER(ctypes.c_size_t)]
    return library
