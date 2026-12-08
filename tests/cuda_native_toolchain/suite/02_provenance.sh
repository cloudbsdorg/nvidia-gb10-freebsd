#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 2 of 18: provenance
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# ---- provenance (no LLVM needed) -----------------------------------------
# provenance PATH: PATH is a file or a directory.  Record each file that
# lacks our BSD-2 header, names NVIDIA Corporation, or carries a copyright
# line other than ours, and each entry that is not a regular file or a
# directory (a symbolic link could point at a toolkit file).  Only immediate
# schema/*.schema.json children of the cuda-native root passed as PATH are
# exempt from the comment header; those files must instead parse as JSON.
# Exit 0 when nothing is recorded, 1 when something is, 2 when unreadable.
# Time: O(total size under PATH).  Space: O(files).
provenance() {
	: >"$W/prov.out"
	find "$1" ! -type f ! -type d >"$W/prov.odd" || return 2
	[ -s "$W/prov.odd" ] &&
	    sed 's/^/not a regular file: /' "$W/prov.odd" >>"$W/prov.out"
	find "$1" -type f | sort >"$W/prov.files" || return 2
	while IFS= read -r f; do
		[ -r "$f" ] || return 2
		# grep: 0 found, 1 not found, anything else is an error.
		grep -q 'SPDX-License-Identifier: BSD-2-Clause' "$f"
		g1=$?
		grep -q 'Copyright (c) 2026 REVYTECH, Inc\.' "$f"
		g2=$?
		grep -Eiq 'nvidia[[:space:]]+corp' "$f"
		g3=$?
		grep -Ei 'copyright|\(c\)|©' "$f" >"$W/prov.all"
		g4=$?
		[ $g1 -le 1 ] && [ $g2 -le 1 ] && [ $g3 -le 1 ] && [ $g4 -le 1 ] || return 2
		relative=${f#"$1"/}
		schema_file=0
		case $relative in
		schema/*.schema.json)
			case ${relative#schema/} in
			*/*) ;;
			*) schema_file=1 ;;
			esac
			;;
		esac
		if [ "$schema_file" -eq 1 ]; then
			python3 -I -c 'import json, sys; json.load(open(sys.argv[1], encoding="utf-8"))' "$f" \
			    >/dev/null 2>&1 ||
			    echo "invalid JSON schema: ${f#$SRC/}" >>"$W/prov.out"
		else
			[ $g1 -eq 0 ] && [ $g2 -eq 0 ] ||
			    echo "no REVYTECH BSD-2 header: ${f#$SRC/}" >>"$W/prov.out"
		fi
		[ $g3 -eq 0 ] &&
		    echo "names NVIDIA Corporation: ${f#$SRC/}" >>"$W/prov.out"
		grep -v 'Copyright (c) 2026 REVYTECH, Inc\.' "$W/prov.all" >"$W/prov.line"
		[ -s "$W/prov.line" ] &&
		    echo "other copyright line in ${f#$SRC/}: $(sed -n 1p "$W/prov.line")" >>"$W/prov.out"
	done <"$W/prov.files"
	[ ! -s "$W/prov.out" ]
}
provenance "$CN"
rc=$?
expect_rc "lib/cuda-native: our BSD-2 header everywhere, no NVIDIA or other copyright" $rc 0
[ $rc -eq 0 ] || sed -n 1,10p "$W/prov.out"
provenance "$K"
rc=$?
expect_rc "tests/cuda-native: the same" $rc 0
# This script names the patterns it looks for, so only its header (the first
# three lines) is checked.
awk 'FNR <= 3' $(suite_files "$SRC") >"$W/self.sh"
provenance "$W/self.sh"
expect_rc "this test carries our BSD-2 header" $? 0

# The check must catch a foreign copyright in any spelling.
cp -R "$CN" "$W/prov-m"
printf '/* COPYRIGHT 2024 NVIDIA Corp. */\n' >>"$W/prov-m/sdk/include/cuda.h"
provenance "$W/prov-m"
rc=$?
expect_rc "mutant: a planted NVIDIA copyright is caught" $rc 1
rm -rf "$W/prov-m"
cp -R "$CN" "$W/prov-m"
sed -i '' '/SPDX-License-Identifier/d' "$W/prov-m/mksdk.sh"
provenance "$W/prov-m"
rc=$?
expect_rc "mutant: mksdk.sh without its licence header is caught" $rc 1
rm -rf "$W/prov-m"
cp -R "$CN" "$W/prov-m"
ln -s /etc/passwd "$W/prov-m/sdk/include/linked.h"
provenance "$W/prov-m"
rc=$?
expect_rc "mutant: a symbolic link among the headers is caught" $rc 1
rm -rf "$W/prov-m"
cp -R "$CN" "$W/prov-m"
printf '{not JSON}\n' >"$W/prov-m/schema/bad.schema.json"
provenance "$W/prov-m"
rc=$?
[ $rc -eq 1 ] && grep -q 'invalid JSON schema: .*schema/bad.schema.json' "$W/prov.out"
expect_rc "mutant: malformed JSON in the narrow schema exemption is caught" $? 0
rm -rf "$W/prov-m"
cp -R "$CN" "$W/prov-m"
printf '{}\n' >"$W/prov-m/sdk/include/not-a-schema.schema.json"
provenance "$W/prov-m"
rc=$?
[ $rc -eq 1 ] && grep -q 'no REVYTECH BSD-2 header: .*sdk/include/not-a-schema.schema.json' "$W/prov.out"
expect_rc "mutant: the schema suffix outside schema/ does not exempt a header" $? 0
rm -rf "$W/prov-m"
