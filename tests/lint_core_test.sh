#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# lint_core_test.sh - the core lint of libnvrm (tests/libnvrm/lint_core.sh)
# and its plants.  The lint is a plain shell script with no build and no
# NVIDIA header, so it is checked here on its own: the tree's core has to
# pass it, and every rule it has has to fire on a plant.
#
# The rules, one plant each:
#   - a chip name or a class id in the core is refused;
#   - the marketing name of a generation is refused, and an ordinary
#     identifier that holds the same letters is not;
#   - a published family value has to be a chip family: ga10xxx, ga1 and
#     ga10-beta are not;
#   - the table of the chip families is not called the generation table;
#   - a file that is new is covered, a mention of an exempt file does not
#     exempt a line, a Linux include is refused and a missing directory
#     fails.
#
# Every check prints "ok" or "FAIL"; the exit status is the number of
# failures.  Run: sh tests/lint_core_test.sh
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
LINT="$HERE/libnvrm/lint_core.sh"
CORE="$REPO/lib/libnvrm"
W=${GB10_WORK:-$REPO/work}
mkdir -p "$W/tmp" || exit 1
T=$(mktemp -d "$W/tmp/lint_core_test.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT INT TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }

[ -f "$LINT" ] || { echo "lint_core_test: no lint at $LINT" >&2; exit 1; }
[ -d "$CORE" ] || { echo "lint_core_test: no core at $CORE" >&2; exit 1; }

# the tree's own core is clean
if sh "$LINT" "$CORE" > "$T/lint.out" 2>&1; then
	ok "the core of the tree passes the lint"
else
	bad "the core of the tree does not pass the lint"
	sed -n '1,10p' "$T/lint.out" >&2
fi

# copy DIR: a private copy of the core, so that a plant changes nothing
copy_core() {
	_m=$T/$1
	mkdir -p "$_m"
	cp -R "$CORE" "$_m/libnvrm"
	printf '%s\n' "$_m/libnvrm"
}

# plant NAME DIR: the lint has to refuse DIR
plant_refused() {
	_name=$1
	_dir=$2
	sh "$LINT" "$_dir" > "$T/$_name.out" 2>&1
	if [ $? -ne 0 ]; then
		ok "lint plant: $_name is caught"
	else
		bad "lint plant: $_name was not caught"
	fi
}

# plant_accepted NAME DIR: the lint has to pass DIR
plant_accepted() {
	_name=$1
	_dir=$2
	sh "$LINT" "$_dir" > "$T/$_name.out" 2>&1
	if [ $? -eq 0 ]; then
		ok "lint plant: $_name is not caught"
	else
		bad "lint plant: $_name was refused"
		sed -n '1,10p' "$T/$_name.out" >&2
	fi
}

# a chip name in the core
M=$(copy_core plant-chip)
printf '/* plant */ int x = 0xcec0; /* GB20x */\n' >> "$M/nvrm.c"
plant_refused chip-name "$M"

# the marketing name of a generation
M=$(copy_core plant-marketing)
printf '/* plant */ /* Ampere */\n' >> "$M/nvrm.c"
plant_refused marketing-name "$M"

# an ordinary identifier that holds the same letters is not a chip
M=$(copy_core plant-identifier)
printf '/* plant */ int read1024; int payload123;\n' >> "$M/nvrm.c"
plant_accepted ordinary-identifier "$M"

# a published family value that is not a chip family
for _v in ga10xxx ga1 ga10-beta; do
	M=$(copy_core "plant-value-$_v")
	# no sed -i: its argument differs between BSD and GNU sed
	sed "s/{ \"GB20x\", 0xCA6F/{ \"$_v\", 0xCA6F/" "$M/nvrm_table.c" > "$M/nvrm_table.c.new" &&
	    mv "$M/nvrm_table.c.new" "$M/nvrm_table.c"
	if cmp -s "$CORE/nvrm_table.c" "$M/nvrm_table.c"; then
		bad "lint plant: the family value $_v was not planted"
		continue
	fi
	plant_refused "family-value-$_v" "$M"
done

# the table of the chip families is not called the generation table
M=$(copy_core plant-generation-table)
printf '/* plant */ the generation table knows it\n' >> "$M/nvrm.c"
plant_refused generation-table "$M"

# a new file is covered
M=$(copy_core plant-newfile)
printf 'int x = 0xcec0;\n' > "$M/nvrm_new.c"
plant_refused new-file "$M"

# a mention of an exempt file does not exempt the line
M=$(copy_core plant-exempt)
printf 'int x = 0xcec0; /* see nvrm_table */\n' >> "$M/nvrm.c"
plant_refused exempt-mention "$M"

# a Linux include is refused
M=$(copy_core plant-linux)
printf '#include <linux/types.h>\n' >> "$M/nvrm_rm.c"
plant_refused linux-include "$M"

# a missing directory fails
sh "$LINT" "$T/no-such-dir" > "$T/missing.out" 2>&1
if [ $? -ne 0 ]; then
	ok "lint plant: a missing directory fails"
else
	bad "lint plant: a missing directory passed"
fi

if [ "$FAIL" -ne 0 ]; then
	echo "lint_core_test: FAIL ($FAIL failures)" >&2
	exit 1
fi
echo "lint_core_test: PASS ($PASS checks)"
