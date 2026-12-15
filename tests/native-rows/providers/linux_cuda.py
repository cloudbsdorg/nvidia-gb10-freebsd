# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# linux_cuda.py - the Linux CUDA sample as a comparison row (Track #2371).  cuda_vecadd runs NVIDIA's Linux user
# libraries through the Linuxulator.  Its row carries the linux layer and is shown as not native: it can never meet
# the cuda-launch requirement, which only a native row meets.

import os

import registry
import rows

SAMPLE = "cuda_vecadd"
SAMPLE_PASS_LINE = "vecadd PASS"
SAMPLE_TIMEOUT_SECONDS = 600
REQUIREMENT = "cuda-launch"


def check(rc, out):
    if rc == 0 and SAMPLE_PASS_LINE in out:
        return rows.RESULT_PASS, "comparison only, not native: " + SAMPLE_PASS_LINE
    return rows.RESULT_FAIL, "comparison only, not native: exit %d, no %r line" % (rc, SAMPLE_PASS_LINE)


def rows_for(env):
    runner = os.path.join(env["NATIVE_ROWS_REPO"], "scripts", "run-linux-cuda.sh")
    return [registry.RowSpec("cuda.vecadd-linux", ["sh", runner, SAMPLE], SAMPLE_TIMEOUT_SECONDS, check, needs=[runner])]


registry.register(registry.Provider("linux-cuda", rows.LAYER_LINUX, REQUIREMENT, rows_for))
