# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_runtime.py - the native CUDA library and runtime suites as rows (Track #2371): tests/libcuda_test.sh and
# tests/libcudart_test.sh run libcuda and libcudart on the fake backend, so they need no GPU.  They are FreeBSD
# code with no Linux layer under it, and their detail says the backend is the fake one.

import os

import registry
import rows

SUITE_TIMEOUT_SECONDS = 1800
REQUIREMENT = "cuda-runtime"
SUITES = (("cuda.libcuda-suite", "libcuda_test.sh"), ("cuda.libcudart-suite", "libcudart_test.sh"))


def check(rc, out):
    result, detail = registry.suite_check(rc, out)
    return result, detail + " (fake backend, no GPU)"


def rows_for(env):
    repo = env["NATIVE_ROWS_REPO"]
    out = []
    for name, script in SUITES:
        path = os.path.join(repo, "tests", script)
        out.append(registry.RowSpec(name, ["sh", path], SUITE_TIMEOUT_SECONDS, check, needs=[path]))
    return out


registry.register(registry.Provider("cuda-runtime", rows.LAYER_NATIVE, REQUIREMENT, rows_for))
