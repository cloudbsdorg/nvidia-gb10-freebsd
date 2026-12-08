#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gb10smmu_test.sh - the module that programs the SMMU in front of the GB10
# GPU: it builds, it is in the list of files make stage lays out, its
# manual page says what it does, and its IORT parser does what the IORT
# says it does.
#
# Cases:
#   (a) the module builds on this host and the result is gb10smmu.ko,
#       linked by LLD (the module is arm64 only: on another architecture
#       the build is refused and the case is skipped; a host without a
#       kernel tree that can build it skips it too)
#   (b) the checkout keeps no build output: the module is built in the work
#       root, not in the tree
#   (c) make stage lays out /boot/modules/gb10smmu.ko and its file list
#       names it -- on arm64.  On another architecture the module is not
#       installed, and the test says so
#   (d) the list the manifest is built from names gb10smmu.ko -- on arm64.
#       On another architecture it does not, and the test says so
#   (e) the manual page lints clean and says what the module reads, in
#       which order it is loaded and that it is never unloaded while the
#       driver is loaded
#   (f) the IORT parser: the unit test builds the same parser source the
#       module builds and runs it over hand-made IORT tables
#   (g) the boot configuration: the loader is told to load the module only
#       on a machine that has the GB10 GPU, and it does so before anything
#       of NVIDIA is loaded
#   (h) the build script: its help, the path it refuses, and the make
#       environment it does not take from the caller
#   (i) the rules that recognise the GB10 GPU: the unit test builds the
#       same header the module builds
#   (j) the module programs the SMMU of that GPU and of no other device:
#       it refuses to attach without it
#   (k) the check for the nvidia driver and the change of the SMMU happen
#       under one hold: there is no check-then-use
#   (l) the unload path: a refused unload keeps the module loaded, so the
#       lock the module holds is still in use and is not destroyed
#   (m) the runtime GPU probe: the probe has to see the GB10 in the PCI
#       devices of the machine, and not to see one that is not there
#   (n) the PCI identity of the GB10 has one home: the module's header
#   (o) the driver that is attached has to be the nvidia driver: another
#       driver is none of the module's business
#   (p) the device tree is walked under the holds, not before them
#   (q) the module checks no allocation that cannot fail, and says where
#       the segment and the requester ID of the GPU come from
#   (r) the manual page says where the output of the dump goes, and every
#       refusal of the module says what to do next
#   (s) MK_GB10_PCI is documented, with both of its values
#   (t) the module build case skips when the kernel tree cannot build the
#       module: a host without one must not make the suite red
#   (u) the unwind of the load path: one ladder, one function; the rung
#       the load path reached decides what is given back
#   (v) the largest system-memory page size the driver offers is NVIDIA's
#       own on every card: the 4 MiB offer is the GB10's, and it is asked
#       for with the tunable
#   (w) l2_get: a failed table allocation is ENOMEM, not a NULL table
#   (x) the page-size sysctl refuses what is not a power of two from
#       PAGE_SIZE to 4 MiB
#   (y) lld_check decides on the module, not on the host linker
#   (z) prefix() and destdir() refuse a newline and accept an '@'
#   (A) build and install agree about the DRM modules
#   (B) every refusal says what to do next
#   (C) the event queue is read in IHI 0070 order (barriers around the
#       entries) and a non-coherent SMMU is refused, with a fake SMMU
#
# Run: sh tests/gb10smmu_test.sh

set -u

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd -P)

PASSED=0
FAILED=0

# Scratch inside the repository (tmp/ is git-ignored), not in the system
# temporary directory and not outside the repository.
mkdir -p "$REPO/tmp"
TESTROOT=$(mktemp -d "$REPO/tmp/gb10smmu-test.XXXXXXXX") || exit 1

cleanup() {
	rm -rf "$TESTROOT"
}
trap cleanup EXIT INT TERM

ok() {
	PASSED=$((PASSED + 1))
	printf 'ok   %s\n' "$1"
}

fail() {
	FAILED=$((FAILED + 1))
	printf 'FAIL %s\n' "$1"
}

WORK=$TESTROOT/work
mkdir -p "$WORK"

# The architecture: the module of ours programs an arm64 SMMU, so it is
# built and installed on arm64 only.
_arm64=0
case $(uname -m) in
arm64|aarch64) _arm64=1 ;;
esac

# The kernel tree the tests use: the module of ours is built from it and
# the IORT parser is compiled against its ACPI headers.
SYSDIR=${SYSDIR:-/usr/src/sys}
ACPIHDR=$SYSDIR/contrib/dev/acpica/include/acpi.h

# kernel_tree_usable: can this tree build the module of ours?  A host
# without a kernel tree (the work tree's placeholder, a host without the
# kernel sources) cannot, and the case that needs it skips instead of
# failing: the tree is not the code under test, and the same answer the
# IORT parser case gives.
kernel_tree_usable() {
	[ -f "$ACPIHDR" ] || return 1
	[ -f "$SYSDIR/Makefile" ] || return 1
	return 0
}


# The concerns of this suite, one file each, in the order they run.
. "$REPO/tests/gb10smmu/suite/01_build_and_stage.sh"
. "$REPO/tests/gb10smmu/suite/02_gpu_rules_and_paths.sh"
. "$REPO/tests/gb10smmu/suite/03_module_rules.sh"
. "$REPO/tests/gb10smmu/suite/04_tools_and_event_queue.sh"
