# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_launch.py - the native CUDA launch probe as a row (Track #2371).  cuda_launch_probe (tests/libcuda) compiles
# two PTX kernels with our nvptx-compile, loads them through our libcuda, launches them on the GPU and checks every
# element; it needs no Linux layer.  A launch that was accepted and a result that was not checked is not a pass.

import registry
import rows

PROBE = "cuda_launch_probe"
COMPILER = "nvptx-compile"
PROBE_TIMEOUT_SECONDS = 600
REQUIREMENT = "cuda-launch"
KERNELS_CHECKED = 2


def check(rc, out):
    lines = out.splitlines()
    refused = registry.failed_lines(out) + [ln for ln in lines if ln.startswith("NOTRUN")]
    passed = [ln for ln in lines if ln.startswith("PASS")]
    if rc != 0 or refused:
        return rows.RESULT_FAIL, "exit %d%s" % (rc, (": " + refused[0]) if refused else "")
    if len(passed) < KERNELS_CHECKED:
        return rows.RESULT_FAIL, "exit 0 but %d PASS line(s), want %d: a result that was not checked is not a pass" % (
            len(passed), KERNELS_CHECKED)
    return rows.RESULT_PASS, "%d kernels launched and checked" % len(passed)


def rows_for(env):
    probe = registry.which(env, PROBE) or PROBE
    compiler = registry.which(env, COMPILER) or COMPILER
    run_env = {"CUDA_NATIVE_BACKEND": "nvrm", "CUDA_NATIVE_PTX_COMPILER": compiler}
    libs = ":".join(d for d in (env.get("NATIVE_ROWS_BIN", ""), env.get("LD_LIBRARY_PATH", "")) if d)
    if libs:
        run_env["LD_LIBRARY_PATH"] = libs
    return [registry.RowSpec("cuda.launch-probe", [probe, "--compiler", compiler], PROBE_TIMEOUT_SECONDS, check,
                             needs=[PROBE, COMPILER], env=run_env)]


registry.register(registry.Provider("cuda-launch", rows.LAYER_NATIVE, REQUIREMENT, rows_for))
