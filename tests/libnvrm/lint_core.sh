#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# lint_core.sh DIR - the core must not name a chip or a family, and nothing
# may depend on Linux: refuses (rc 1) any hit in the core sources, the public
# header and the build files.  The chip data (chips/<family>/ is the data: its
# class ids are not refused, but its published family names are checked), the
# fake backend's data and channel model and the RM header's constants
# (nvrm_rm_sys.h) and the compute class table (QMD layout, launch sequence, the
# fake's one program) are the data and are exempt from the chip check; the
# Linux check covers every file but the man pages (which say the library needs
# no Linux layer).
#
# A chip family is named by its chip prefix and a digit (GA10x, GH100, GB20x
# and the rest), and the marketing name of a generation (Ampere, Blackwell,
# ...) is never a name here: both are refused.  The check matches whole
# words, so an ordinary identifier that happens to hold the same letters
# (read1024, payload123) is not a chip and is not refused.
DIR=$1
bad=0
[ -d "$DIR" ] || { echo "lint_core: no such directory $DIR" >&2; exit 1; }
# Exempt from the chip check, by name: the chip family table, the table of
# the address limits by class (nvrm_va_limit.c), and the fake
# backend's profile data and channel model and its header (data), and the RM backend with its
# NVIDIA header constants.  Every other source and header is core and is checked,
# so a new file is covered by default.
EXEMPT=" nvrm_fake.c nvrm_fake_profile.c nvrm_fake_monitor.c nvrm_fake_priv.h nvrm_fake_chan.c nvrm_fake.h nvrm_rm_sys.h nvrm_fake_kernel.h nvrm_va_limit.c "
B='[[:<:]]'
E='[[:>:]]'
# the marketing names of the generations: never a name of a chip or a family
MARKETING='blackwell|hopper|ampere|ada|turing|volta|pascal|kepler|maxwell'
# the chip codes: the prefix of the chip and its digits, with the x of a
# family name (GA10x).  Whole words only.
CHIP="${B}(${MARKETING})${E}|${B}(ga|gb|gh|ad|tu|gm|gp|gv)[0-9]+x?${E}|0x10de|0x[cC][0-9a-fA-F]{3}"
n=0
for f in "$DIR"/*.c "$DIR"/*.h "$DIR"/include/nvrm/*.h; do
	[ -f "$f" ] || continue
	n=$((n + 1))
	case "$EXEMPT" in *" $(basename "$f") "*) continue ;; esac
	if grep -nE -i "$CHIP" "$f"; then
		echo "lint_core: chip or class id named in core file $f" >&2
		bad=1
	fi
done
# The published values: the row names of the chip family rows (chips/<family>/)
# are chip families, never a marketing name of a generation.  They are the
# values nvrm-info publishes, so the naming rule applies to them as well.
for _f in "$DIR"/chips/*/*.c; do
	[ -f "$_f" ] || continue
	# chips/shared/ holds what several chips use (launch rows), not family rows
	case "$_f" in */chips/shared/*) continue ;; esac
	for _n in $(sed -n 's/^[[:space:]]*\.name[[:space:]]*=[[:space:]]*"\([^"]*\)"[[:space:]]*,[[:space:]]*$/\1/p' "$_f"); do
		# a chip family is the prefix of the chip and its digits, with
		# the x of a family name: GA10x, GH100, GB20x.  Nothing else
		# is a family name, not ga10xxx, not ga1 and not ga10-beta.
		if ! printf '%s' "$_n" | tr 'A-Z' 'a-z' |
		    grep -Eq '^(ga|gb|gh|ad|tu|gm|gp|gv)[0-9]{2,3}x?$'; then
			echo "lint_core: the published family value '$_n' is not a chip family" >&2
			bad=1
		fi
	done
done
# The table of the chip families is called that everywhere else in the
# interface, and a core file that calls it the generation table names a
# generation - the thing the naming rule does not allow.  The phrase is
# refused in the whole core, comments included: the table has one name.
for f in "$DIR"/*.c "$DIR"/*.h "$DIR"/include/nvrm/*.h; do
	[ -f "$f" ] || continue
	if grep -niE 'generation[[:space:]]+table' "$f"; then
		echo "lint_core: the generation table named in core file $f" >&2
		bad=1
	fi
done
[ "$n" -gt 0 ] || { echo "lint_core: no sources in $DIR" >&2; exit 1; }
for f in "$DIR"/*.c "$DIR"/*.h "$DIR"/include/nvrm/*.h "$DIR"/Makefile "$DIR"/nvrm-info/*.c "$DIR"/nvrm-info/Makefile; do
	[ -f "$f" ] || continue
	if grep -nEi 'linux|linuxkpi|compat/linux|nouveau' "$f"; then
		echo "lint_core: Linux or nouveau referenced in $f" >&2
		bad=1
	fi
done
exit $bad
