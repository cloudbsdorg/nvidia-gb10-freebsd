#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 9 of 13: core lint and no linux
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- core lint and its plant --------------------------------------------
sh "$T/lint_core.sh" "$L" 2>"$W/lint.err"; rc=$?
expect_rc "core and build files name no chip and no Linux layer" $rc 0
M=$W/mut-lint
mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && printf '/* plant */ int x = 0xcec0; /* GB20x */\n' >>"$M/libnvrm/nvrm.c"
sh "$T/lint_core.sh" "$M/libnvrm" >/dev/null 2>&1; rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a chip name in nvrm.c is caught"; else bad "lint plant: not caught"; fi
# the naming rule again: a marketing name of a generation in a core file is
# refused (before the fix the lint let it through)
M=$W/mut-lint-marketing
mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && printf '/* plant */ /* Ampere */\n' >>"$M/libnvrm/nvrm.c"
sh "$T/lint_core.sh" "$M/libnvrm" >/dev/null 2>&1; rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a marketing name in nvrm.c is caught"; else bad "lint plant: a marketing name was not caught"; fi
# an ordinary identifier that holds the same letters is not a chip
M=$W/mut-lint-identifier
mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && printf '/* plant */ int read1024; int payload123;\n' >>"$M/libnvrm/nvrm.c"
sh "$T/lint_core.sh" "$M/libnvrm" >/dev/null 2>&1; rc=$?
if [ $rc -eq 0 ]; then ok "lint plant: an ordinary identifier is not a chip"; else bad "lint plant: an ordinary identifier was refused"; fi
# the published values: a marketing name in the family table is refused
M=$W/mut-lint-value
mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && sed -i '' 's/\.name = "GB20x",/.name = "blackwell-b",/' "$M/libnvrm/chips/gb20x/gb20x.c"
sh "$T/lint_core.sh" "$M/libnvrm" >/dev/null 2>&1; rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a marketing name in a published family value is caught"; else bad "lint plant: a marketing name in a published value was not caught"; fi
M=$W/mut-newfile
mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && printf 'int x = 0xcec0;\n' >"$M/libnvrm/nvrm_new.c"
sh "$T/lint_core.sh" "$M/libnvrm" >/dev/null 2>&1; rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a chip id in a NEW core file is caught"; else bad "lint plant: new file not caught"; fi
M=$W/mut-exempt
mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && printf 'int x = 0xcec0; /* see chips/gb20x */\n' >>"$M/libnvrm/nvrm.c"
sh "$T/lint_core.sh" "$M/libnvrm" >/dev/null 2>&1; rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a mention of the table does not exempt a line"; else bad "lint plant: exemption by comment"; fi
sh "$T/lint_core.sh" "$W/no-such-dir" >/dev/null 2>&1; rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a missing directory fails"; else bad "lint plant: missing directory passed"; fi
M=$W/mut-linux
mkdir -p "$M" && cp -R "$L" "$M/libnvrm" && printf '#include <linux/types.h>\n' >>"$M/libnvrm/nvrm_rm.c"
sh "$T/lint_core.sh" "$M/libnvrm" >/dev/null 2>&1; rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a Linux include is caught"; else bad "lint plant: Linux include not caught"; fi

# ---- no Linux, no LinuxKPI -------------------------------------------------
needed() {	# needed BINARY ALLOWED-REGEX: fail closed when the binary cannot be read
	readelf -d "$1" >"$W/dyn.txt" 2>&1 || return 2
	grep -q 'NEEDED' "$W/dyn.txt" || return 3
	grep NEEDED "$W/dyn.txt" | grep -viE "$2" >"$W/needed.txt"
	[ ! -s "$W/needed.txt" ]
}
needed "$INFO" 'libnvrm|libc\.so|libthr'; rc=$?
expect_rc "nvrm-info needs only libnvrm and libc" $rc 0
needed "$O/lib/libnvrm.so.1" 'libc\.so|libthr\.so'; rc=$?
expect_rc "libnvrm needs only libc and libthr (pthread_once for the registry)" $rc 0
readelf -d "$O/lib/libnvrm.so.1" | grep NEEDED | grep -q libthr; rc=$?
expect_rc "libnvrm links libthr: without it the libc stub of pthread_once does nothing" $rc 0
needed "$W/no-such-binary" 'libc'; rc=$?
if [ $rc -ne 0 ]; then ok "needed-libraries check plant: an unreadable binary fails"; else bad "needed-libraries check passes on a missing binary"; fi
nm -D "$O/lib/libnvrm.so.1" >"$W/nm.txt" 2>&1 && [ -s "$W/nm.txt" ]; rc=$?
expect_rc "the library symbols can be read" $rc 0
grep -iE ' U .*(linux|lkpi)' "$W/nm.txt" >/dev/null; rc=$?
expect_rc "libnvrm imports no Linux or LinuxKPI symbol" $rc 1
printf 'info loaded kernel modules named linux*: '
kldstat | awk '{print $5}' | grep -ciE '^linux' | tr -d '\n'
printf ' (nvrm-info with the fake backend never touches a kernel module; the live run\n'
printf 'on the RM backend with no linux kmod loaded is shown by boot_nvrm_info.sh in a test boot once the driver loads without LinuxKPI)\n'

