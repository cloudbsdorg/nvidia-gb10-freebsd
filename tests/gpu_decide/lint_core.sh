#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# lint_core.sh DIR - the core must not name a chip, a vendor or a family.
# Refuses (rc 1) any hit in the core sources: the library, its public
# header, the internal header and the tool.
#
# The pattern set is fixed in this script: the ids of the known vendors and
# the comparisons of a vendor field.  The name set is the vendor names; an
# architecture name (amd64, arm64) is not a vendor name, so the core may
# name an architecture: the names are matched on word boundaries.
#
# The fake provider is exempt: it is the data of the tests, and it is the
# only file that names a vendor id.  Every other source is core and is
# checked, so a new file is covered by default.
#
# The lint fails closed: when its file list is empty, or the directory is
# not there, it fails.  A lint that could not look is not a clean lint.
#
# usage: lint_core.sh DIR
DIR=$1
bad=0
if [ -z "$DIR" ]; then
	echo "lint_core: no directory given" >&2
	exit 1
fi
[ -d "$DIR" ] || { echo "lint_core: no such directory $DIR" >&2; exit 1; }

# The ids of the known vendors, in hexadecimal, in any case.
IDS='0x10de|0x1002|0x8086|0x1a03'
# The vendor names, in any case, on word boundaries: "amd64" is an
# architecture and not a vendor name.
NAMES='(^|[^[:alnum:]_])(nvidia|amd|intel|aspeed)([^[:alnum:]_]|$)'
# The comparisons of a vendor field: the core reads the numbers and never
# interprets them.
COMPARE='vendor[[:space:]]*(==|!=)'

# The files that are exempt, by name.
EXEMPT=" gpudecide_fake.c "

n=0
for f in "$DIR"/*.c "$DIR"/*.h "$DIR"/include/gpudecide/*.h \
    "$DIR"/gpu-decide/*.c; do
	[ -f "$f" ] || continue
	n=$((n + 1))
	case "$EXEMPT" in *" $(basename "$f") "*) continue ;; esac
	if grep -nE -i "$IDS" "$f"; then
		echo "lint_core: a vendor id is named in core file $f" >&2
		bad=1
	fi
	if grep -nE -i "$NAMES" "$f"; then
		echo "lint_core: a vendor name is named in core file $f" >&2
		bad=1
	fi
	if grep -nE "$COMPARE" "$f"; then
		echo "lint_core: a vendor field is compared in core file $f" >&2
		bad=1
	fi
done
[ "$n" -gt 0 ] || { echo "lint_core: no sources in $DIR" >&2; exit 1; }
exit $bad
