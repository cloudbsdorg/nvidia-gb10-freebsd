#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 9 of 18: all licences and rollback
# Sourced by make_install_flow_test.sh; not a program of its own.
#


# ACCEPT_ALL_LICENSES accepts on a work root with no earlier acceptance.
W2=$S/w2
D2=$S/d2
plant_work "$W2"
new_dest "$D2"
run_install "$W2" "$D2" "$S/all.out" ACCEPT_ALL_LICENSES=1
rc=$?
if [ "$rc" = 0 ] && [ -f "$D2/boot/modules/nvidia.ko" ] \
    && grep -q 'accepted by ACCEPT_ALL_LICENSES=1' "$W2/sources/nvidia-licence.accepted"; then
	ok "ACCEPT_ALL_LICENSES=1 accepts and installs"
else
	bad "ACCEPT_ALL_LICENSES=1 (rc $rc): $(tail -n 3 "$S/all.out" | tr '\n' ' ')"
fi

# A failure after earlier replacements and new files: every replaced byte,
# link, mode, manifest and directory is restored.  The read-only library
# directory fails after the sorted module paths have already been handled.
if [ ! -d "$D1/usr/local/lib" ] || [ ! -f "$D1/boot/modules/nvidia.ko" ]; then
	bad "partial rollback precondition: the first install did not create its files"
else
	printf 'replacement nvidia module\n' > "$W1/build/tree/nvidia/nvidia.ko"
	printf 'pre-existing rollback neighbour\n' > "$D1/boot/modules/nvidia.ko.rollback"
	chmod 555 "$D1/usr/local/lib"
	snap "$D1" > "$S/partial.before"
	run_install "$W1" "$D1" "$S/partial.out" ACCEPT_NVIDIA_LICENSE=1
	rc=$?
	snap "$D1" > "$S/partial.after"
	chmod 755 "$D1/usr/local/lib"
	if [ "$rc" = 1 ] && cmp -s "$S/partial.before" "$S/partial.after" \
	    && grep -q 'install' "$S/partial.out" \
	    && ! grep -q 'replacement nvidia module' "$D1/boot/modules/nvidia.ko"; then
		ok "a part-way install failure rolls back replacements and every new file"
	else
		bad "partial rollback (rc $rc): $(diff "$S/partial.before" "$S/partial.after" | head -n 8 | tr '\n' ' ')"
	fi
	if [ "$(cat "$D1/boot/modules/nvidia.ko.rollback" 2>/dev/null)" = 'pre-existing rollback neighbour' ]; then
		ok "rollback leaves a pre-existing file it never created or backed up"
	else
		bad "rollback removed or replaced a pre-existing rollback neighbour"
	fi
fi
