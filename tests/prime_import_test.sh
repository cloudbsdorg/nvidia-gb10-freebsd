#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prime_import_test.sh - the cross-GPU import (PRIME) glue is wired the way
# docs/PRIME-IMPORT.md says (Track #2228).  The pure logic is tested by
# tests/pageimport_test.sh and the KAPI table by tests/kapi_table_test.sh;
# this test reads the patched sources, because the kernel pieces cannot run
# without the GPU.  The repository's patches are applied to NVIDIA's
# pristine sources and the result is checked for:
#
#  RM core (patches/ogkm)
#   R1  a kernel RM client (NVKMS is one) may create a page-array
#       descriptor: the exception list of osCreateMemFromOsDescriptor()
#       names NVOS32_DESCRIPTOR_TYPE_OS_PAGE_ARRAY;
#  KAPI (patches/ogkm)
#   K1  GetSystemMemoryHandleFromPageArray() builds a page-array
#       descriptor, asks for write-back caching (never write-combining, never
#       a contiguous allocation), refuses a NULL array, and reports whether
#       the RM took the array, by looking at the descriptor the RM clears
#       (the rule RmCreateOsDescriptor() in the RM uses);
#  nvidia-drm (patches/freebsd/display/03-drm-os-layer.diff)
#   D1  the import converts the scatter list (nvpi_fill) before it wires
#       (nv_import_pages) and before it calls the KAPI, tries the RM's own
#       dma-buf import first, gives the array back (nv_unimport_pages) when
#       the RM did not take it, refuses an nvidia-modeset.ko without the new
#       entry, and logs the reason for a refusal;
#   D2  the GEM object's destruction order stays: the RM handle is freed
#       before drm_prime_gem_destroy(), and the retained page array after;
#   D3  the export ioctl is served from the retained descriptor, not from
#       the Linux sg_table the OS layer cannot read, and refuses a buffer
#       that has none; whenever the pages were imported the export goes
#       through the SGT path (a reference on the GEM object), never straight
#       from the page-array handle (no reference on the exporter);
#   D4  the exporter's dma-buf is held (nvpi_life_take) when the pages
#       are imported and dropped last, after the RM handle, the attachment
#       and the page array; the KAPI is called with size - 1, not size
#       (the RM rounds the limit up: one page past the array);
#   D5  the screening and the OS layer's re-check are the same function,
#       nvpi_page_claimable (one place decides what may be imported);
#  OS layer (patches/freebsd/core/01-os-layer.diff)
#   O1  nv_import_pages() (in driver/core/pageimport/nv_pageimport_os.c, our
#       BSD file, not in NVIDIA's proprietary nvidia_subr.c) allocates with
#       os_alloc_mem(), checks the count with nvpi_array_ok(), wires
#       through the core, and frees the array when the wiring fails;
#       nv_unimport_pages() unwires and frees;
#   O2  the unwire the OS layer does is the one the RM's teardown does
#       (vm_page_unwire(..., PQ_ACTIVE), as os_unlock_user_pages()), the
#       wire is vm_page_wire() with the page busied (vm_page_tryxbusy,
#       vm_page_xunbusy) and re-checked by nvpi_page_claimable(); the
#       dirty step of os_unlock_user_pages() is nvpi_os_dirty(), which
#       busies the page and dirties it only as nvpi_dirty_action() says
#       (vm_page_all_valid at the dirty site) and counts a refusal in a
#       read-only sysctl; no NVIDIA file carries our logic;
#   O3  nv_register_sgt() is not a stub that returns success: it registers
#       through the core, sets the private data the RM asserts on, and
#       nv_unregister_sgt() hands back the descriptor and the owner;
#       nv_dma_import_sgt() and nv_dma_release_sgt() take and drop the owner;
#   O4  nvidia.ko exports nv_import_pages and nv_unimport_pages, because
#       nvidia-drm.ko is a separate module;
#   R2  (pristine RM) the RM uses a kernel caller's allocation parameters in
#       place, which the KAPI's ownership report relies on;
#   O5  scripts/prepare-tree.sh installs the core header where both modules
#       find it.
#
# The same checks run on the pristine sources (they MUST fail there) and on
# mutants of the patched sources (they must fail as well): a check that
# cannot fail is not a check.
#
# Run: sh tests/prime_import_test.sh    Exit 0 when every check passes.
#
# The gate-name check (D6) parses nvidia-drm-freebsd-lkpi.c and nvidia-drm-drv.c with clang and the module's own
# compile line (clang -Xclang -ast-dump=json): it needs clang in PATH and a prepared nvidia-drm build tree,
# PRIME_BUILD_TREE (default build/tree under GB10_WORK, which is <repo>/work when unset; scripts/prepare-tree.sh and scripts/build-shim.sh
# --module=nvidia-drm make one).  It never skips: without them the suite fails.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$repo/scripts/lib.sh"
WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
ver=$(sources_get "$repo/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
OGKMSRC=$WORK/sources/open-gpu-kernel-modules-$ver
PRISTINE=$WORK/sources/NVIDIA-FreeBSD-x86_64-$ver/src

mkdir -p "$WORK/tmp"
TMPD=$(mktemp -d "$WORK/tmp/prime-import-test.XXXXXXXX") || exit 1
trap 'rm -rf -- "$TMPD"' EXIT INT TERM
. "$repo/tests/csrc_lib.sh"

# The order in which a file's modules unload (sys/kern/kern_module.c module_register_init():
# each loaded module goes to the HEAD of the file's list; sys/kern/kern_linker.c
# linker_file_unload(): a refused quiesce is ignored when forced, then each module is unloaded
# in list order and a refused unload returns the error whatever the flags).  The sysinits load
# in (subsystem, order) order; a tie is not specified, so the model takes the worst case for the guard (it loads first).  This model is the two functions
# above in 40 lines; its input is the real order of the guard, read from the patched source.
SIDATA=$repo/tests/data/si_values.txt
kval() { awk -v n="$1" '$1 == n { print $2; exit }' "$SIDATA"; }
# the vendored values agree with the kernel source when one is at hand (SYSDIR, or the default tree)
SYSDIR=${SYSDIR:-$HOME/src/csrc-90dcf68/sys}
if [ -f "$SYSDIR/sys/kernel.h" ]; then
	_drift=$(sed -nE 's/^[[:space:]]*(SI_(SUB|ORDER)_[A-Z_0-9]*)[[:space:]]*=[[:space:]]*(0x[0-9a-fA-F]*).*/\1 \3/p' "$SYSDIR/sys/kernel.h" | awk '!seen[$1]++' | while read -r _n _v; do [ "$(kval "$_n")" = "$_v" ] || echo "$_n"; done)
	[ -z "$_drift" ] || { echo "FAIL: tests/data/si_values.txt differs from $SYSDIR/sys/kernel.h: $_drift"; exit 1; }
else
	echo "NOTE: no $SYSDIR/sys/kernel.h: the vendored sysinit values in tests/data/si_values.txt are not compared with a kernel source here"
fi
cat > "$TMPD/ordermodel.c" <<'MODEL'
#include <stdio.h>
#include <stdlib.h>
#define EBUSY_ 16
struct mod { int guard; unsigned long sub, ord; };
int main(int argc, char **argv)
{
	struct mod decl[2], list[2], t;
	int holds, force, i, n = 0, rc = 0, teardown = 0;

	if (argc != 7)
		return 2;
	/* declaration order in the file: the driver module, then the guard */
	decl[0] = (struct mod){ 0, strtoul(argv[3], 0, 0), strtoul(argv[4], 0, 0) };
	decl[1] = (struct mod){ 1, strtoul(argv[1], 0, 0), strtoul(argv[2], 0, 0) };
	holds = atoi(argv[5]);
	force = atoi(argv[6]);
	/* sysinit order: (subsystem, order); a tie is unspecified: the guard is taken to load first (the bad case) */
	if (decl[1].sub < decl[0].sub || (decl[1].sub == decl[0].sub && decl[1].ord <= decl[0].ord)) {
		t = decl[0]; decl[0] = decl[1]; decl[1] = t;
	}
	/* load: each module goes to the head of the list */
	for (i = 0; i < 2; i++) {
		list[1] = list[0];
		list[0] = decl[i];
		n++;
	}
	/* quiesce pass: a refusal aborts unless forced */
	for (i = 0; i < n; i++)
		if (list[i].guard && holds > 0 && !force) { printf("rc=%d teardown=%d\n", EBUSY_, teardown); return 0; }
	/* unload pass: a refusal aborts whatever the flags */
	for (i = 0; i < n; i++) {
		if (list[i].guard) {
			if (holds > 0) { rc = EBUSY_; break; }
		} else {
			teardown = 1;
		}
	}
	printf("rc=%d teardown=%d\n", rc, teardown);
	return 0;
}
MODEL
cc -o "$TMPD/ordermodel" "$TMPD/ordermodel.c" || { echo "FAIL: the unload-order model does not compile"; exit 1; }

passed=0
failed=0
ok() { echo "PASS: $1"; passed=$((passed + 1)); }
bad() { echo "FAIL: $1"; failed=$((failed + 1)); }


# The concerns of this suite, one file each, in the order they run.
. "$repo/tests/prime_import/suite/01_gate_helpers.sh"
. "$repo/tests/prime_import/suite/02_patched_sources.sh"
. "$repo/tests/prime_import/suite/03_controls.sh"
. "$repo/tests/prime_import/suite/04_mutants_and_gate_checks.sh"
