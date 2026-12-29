# SPDX-License-Identifier: BSD-2-Clause
"""Check both SM images in each native cuBLAS library in a staged payload."""
from collections import Counter
from pathlib import Path
import re
import sys

payload = Path(sys.argv[1])
failed = []
targets = (120, 121)
for library in ("libcublas.so.13", "libcublasLt.so.13"):
    data = (payload / library).read_bytes()
    names = Counter()
    for sm in targets:
        assert f".target sm_{sm}".encode() in data
    for name, local in re.findall(rb"entry (\S+) \d+ \d+ \d+ (\d+)\n", data):
        names[name] += 1
        print(library, name.decode(), "local bytes", int(local))
        if int(local):
            failed.append((name, local))
    assert names
    assert all(n == len(targets) for n in names.values())
    # A parameter address selected with a global address cannot safely be
    # loaded by an unconditional ld.global in the scalar PTX path.
    for body in re.findall(rb"\.entry \w*trsm_kernel[^\0]*?\n}", data):
        if b"cvta.param." in body:
            failed.append("TRSM parameter address escapes")
assert not failed, failed
