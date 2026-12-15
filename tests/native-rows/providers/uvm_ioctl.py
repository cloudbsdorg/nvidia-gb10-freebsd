# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# uvm_ioctl.py - the native uvm ioctl suite of uvm-bsd as a row (Track #2371).  uvm_ioctl_test is a FreeBSD binary
# built from tests/ioctl/uvm_ioctl_test.c of uvm-bsd with the native request numbers; it needs nvidia.ko and
# nvidia-uvm.ko loaded and no GPU registration.  It registers itself; the core names no provider.

import registry
import rows

PROGRAM = "uvm_ioctl_test"
SUITE_TIMEOUT_SECONDS = 300
REQUIREMENT = "uvm-ioctl"


def check(rc, out):
    """exit 0, no FAIL line and some output: a suite that printed nothing checked nothing."""
    if rc == 0 and not out.strip():
        return rows.RESULT_FAIL, "exit 0 but the suite printed nothing: a suite that checked nothing is not a pass"
    failed = registry.failed_lines(out)
    if failed:
        return rows.RESULT_FAIL, "exit %d: %s" % (rc, failed[0])
    return registry.exit_check(rc, out)


def rows_for(env):
    exe = registry.which(env, PROGRAM) or PROGRAM
    return [registry.RowSpec("uvm.ioctl-suite", [exe], SUITE_TIMEOUT_SECONDS, check, needs=[PROGRAM])]


registry.register(registry.Provider("uvm-ioctl", rows.LAYER_NATIVE, REQUIREMENT, rows_for))
