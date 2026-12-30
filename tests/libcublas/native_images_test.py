# SPDX-License-Identifier: BSD-2-Clause
"""Check the SM images in each native cuBLAS library in a staged payload: a cubin for each capability the libraries are built for."""
from collections import Counter
from pathlib import Path
import re
import sys

payload = Path(sys.argv[1])
failed = []

# The most local memory a thread may use is what the launch path of the tree gives (NVRM_COMPUTE_MAX_LMEM of libnvrm, from the local
# memory portion of #3059); the local field of the "entry" line of an image is what libcuda sizes the area from.  A tree whose launch
# path has no local memory defines none, and then no kernel may use any: the test is red for the lu_solve kernels (#3080) until it does.
HEADER = Path(__file__).resolve().parents[2] / "lib/libnvrm/include/nvrm/nvrm_compute.h"
limit_text = re.search(r"#define\s+NVRM_COMPUTE_MAX_LMEM\s+\(?\s*(\d+)U?\s*\*\s*(\d+)", HEADER.read_text()) if HEADER.exists() else None
limit = int(limit_text[1]) * int(limit_text[2]) if limit_text else 0
print("local memory limit of the launch path:", limit, "bytes per thread" if limit_text else "(none: NVRM_COMPUTE_MAX_LMEM is not defined)")
# the default of CUDA_CUBIN_SMS in lib/libcublas/Makefile and lib/libcublas/lt/Makefile
targets = (75, 86, 120, 121)
for library in ("libcublas.so.13", "libcublasLt.so.13"):
    data = (payload / library).read_bytes()
    names = Counter()
    for sm in targets:
        assert f".target sm_{sm}".encode() in data
    for name, local in re.findall(rb"entry (\S+) \d+ \d+ \d+ (\d+)\n", data):
        names[name] += 1
        print(library, name.decode(), "local bytes", int(local))
        if int(local) > limit:
            failed.append((name, local, "more local memory than the launch path gives (%d)" % limit))
    assert names
    assert all(n == len(targets) for n in names.values())
    # A parameter address selected with a global address cannot safely be
    # loaded by an unconditional ld.global in the scalar PTX path.
    for body in re.findall(rb"\.entry \w*trsm_kernel[^\0]*?\n}", data):
        if b"cvta.param." in body:
            failed.append("TRSM parameter address escapes")
assert not failed, failed
