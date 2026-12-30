#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# patch_arch_guard_test.sh - a patch that calls a vm_phys function of the kernel must include <vm/vm_phys.h> for every
# architecture the module is built for, not only inside an architecture guard that its callers are outside of.
#
# The module is built for arm64 and for amd64.  A patch once added `#if defined(__aarch64__)` around the include of
# <vm/vm_phys.h> in nvidia_subr.c, and added callers of vm_phys_paddr_to_vm_page() and vm_phys_fictitious_reg_range() that
# no guard encloses: on arm64 that compiled, on amd64 the module did not build (implicit declaration, five errors).
#
#   (a) the checker itself is driven by small files: a guarded include with an unguarded use is refused, so is a use with no
#       include at all; an include for every architecture, and a use inside the same guard as its include, are accepted;
#   (b) the real files: every file of the NVIDIA FreeBSD tarball's nvidia/ directory that the patch series touches is
#       patched, and the checker is run on the result.
#
# Run: sh tests/patch_arch_guard_test.sh
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
. "$REPO/scripts/lib.sh"
. "$TESTSDIR/patch_lib.sh"
WORK=${GB10_WORK:-$REPO/work}
ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
TARBALLSRC=$WORK/sources/NVIDIA-FreeBSD-x86_64-$ver/src
SERIES=$REPO/patches/freebsd

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/arch-guard.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

INCLUDE='<vm/vm_phys.h>'
# arch_guard_check FILE: prints the problems of FILE, one per line, and nothing when the file is sound.  Every use of a
# vm_phys_ function must have an include of <vm/vm_phys.h> before it, in the same conditional branch or in one that encloses
# it (an include in the aarch64 branch of an #if does not reach a use in its #elif amd64 branch, and one after the use
# reaches nothing).  A conditional block is an #if, #ifdef or #ifndef up to its #endif; #elif and #else start its next branch.
# Time: O(lines * includes).  Space: O(nesting + includes).
arch_guard_check() {
	awk -v inc="$INCLUDE" '
	function covers(inc_sig, use_sig) {
		return (substr(use_sig, 1, length(inc_sig)) == inc_sig &&
		    (length(use_sig) == length(inc_sig) || substr(use_sig, length(inc_sig) + 1, 1) == "/"))
	}
	function comment_line(s) { return (s ~ /^[ \t]*(\/?\*|\/\/)/) }
	/^[ \t]*#[ \t]*(if|ifdef|ifndef)([ \t(]|$)/ { depth++; blk[depth] = NR; br[depth] = 0; cur[depth] = cur[depth - 1] "/" blk[depth] "." br[depth]; next }
	/^[ \t]*#[ \t]*(elif|else)([ \t(]|$)/ { if (depth > 0) { br[depth]++; cur[depth] = cur[depth - 1] "/" blk[depth] "." br[depth] } next }
	/^[ \t]*#[ \t]*endif/ { if (depth > 0) depth--; next }
	/^[ \t]*#[ \t]*include[ \t]+/ {
		if (index($0, inc) > 0) { n++; where[n] = cur[depth]; line[n] = NR }
		next
	}
	/vm_phys_[a-z0-9_]+[ \t]*\(/ {
		if (comment_line($0)) next
		uses++
		seen = 0
		for (i = 1; i <= n; i++)
			if (line[i] < NR && covers(where[i], cur[depth])) seen = 1
		if (!seen && !bad) bad = NR
	}
	END {
		if (uses == 0) exit 0
		if (n == 0) print FILENAME ": calls vm_phys_ functions (first at line " bad ") and includes no " inc
		else if (bad) print FILENAME ": calls a vm_phys_ function at line " bad " that no include of " inc " before it reaches (another branch of a conditional, or after the use)"
	}' "$1"
}

# (a) the checker on small files
mk() { printf '%s\n' "$2" > "$T/$1"; }
mk bad_guarded '#include <sys/param.h>
#if defined(__aarch64__)
#include <vm/vm_phys.h>
#endif
void f(vm_paddr_t p) { (void)vm_phys_paddr_to_vm_page(p); }'
mk bad_noinclude '#include <sys/param.h>
void f(vm_paddr_t p) { (void)vm_phys_paddr_to_vm_page(p); }'
mk good_every_arch '#include <sys/param.h>
#include <vm/vm_phys.h>
#if defined(__aarch64__)
#include <machine/atomic.h>
#endif
void f(vm_paddr_t p) { (void)vm_phys_paddr_to_vm_page(p); }'
mk good_same_guard '#include <sys/param.h>
#if defined(__aarch64__)
#include <vm/vm_phys.h>
void f(vm_paddr_t p) { (void)vm_phys_paddr_to_vm_page(p); }
#endif'
mk good_no_use '#include <sys/param.h>
#if defined(__aarch64__)
#include <vm/vm_phys.h>
#endif
/* the text vm_phys_paddr_to_vm_page() in a comment is no use */
void f(void) { }'
mk bad_else '#include <sys/param.h>
#if defined(__amd64__)
void g(void) { }
#else
#include <vm/vm_phys.h>
#endif
void f(vm_paddr_t p) { (void)vm_phys_paddr_to_vm_page(p); }'
mk bad_different_guard '#include <sys/param.h>
#if defined(__aarch64__)
#include <vm/vm_phys.h>
#elif defined(__amd64__)
void f(vm_paddr_t p) { (void)vm_phys_paddr_to_vm_page(p); }
#endif'
mk bad_late_include '#include <sys/param.h>
void f(vm_paddr_t p) { (void)vm_phys_paddr_to_vm_page(p); }
#include <vm/vm_phys.h>'
for c in bad_guarded bad_noinclude bad_else bad_different_guard bad_late_include; do
	[ -n "$(arch_guard_check "$T/$c")" ] && ok "the checker refuses $c" || bad "the checker accepts $c"
done
for c in good_every_arch good_same_guard good_no_use; do
	[ -z "$(arch_guard_check "$T/$c")" ] && ok "the checker accepts $c" || bad "the checker refuses $c: $(arch_guard_check "$T/$c")"
done

# (b) the real files
if [ ! -d "$TARBALLSRC/nvidia" ]; then
	echo "NOT RUN (missing setup, neither a pass nor a driver failure): no driver sources under $TARBALLSRC (set GB10_WORK)"
	echo "passed: $passed failed: $failed"
	[ "$failed" -eq 0 ] && exit 2 || exit 1
fi
mkdir -p "$T/tree/nvidia"
files=$(for e in $(series_list "$SERIES"); do sed -n 's/^--- \(nvidia\/[A-Za-z0-9_.-]*\.[ch]\)$/\1/p' "$SERIES/$e"; done | sort -u)
n=0
for f in $files; do
	[ -f "$TARBALLSRC/$f" ] || continue
	cp "$TARBALLSRC/$f" "$T/tree/$f"
	n=$((n + 1))
done
apply_series_files "$SERIES" "$T/tree" $files || { bad "the series does not apply to the files it patches"; echo "passed: $passed failed: $failed"; exit 1; }
[ "$n" -gt 0 ] && ok "$n patched source files of nvidia/ taken from the tarball" || bad "no patched file found"
problems=$(for f in $files; do [ -f "$T/tree/$f" ] && arch_guard_check "$T/tree/$f"; done)
[ -z "$problems" ] && ok "no patched file of nvidia/ calls a vm_phys function outside the architecture guard of its include" || bad "$problems"

echo "passed: $passed failed: $failed"
[ "$failed" -eq 0 ]
