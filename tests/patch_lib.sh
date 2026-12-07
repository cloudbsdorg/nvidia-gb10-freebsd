#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# patch_lib.sh - helpers for the tests that read the patch series.  Source
# this file; it is not meant to be executed directly.
#
# series_list DIR     print the entries of DIR/series, one per line, in
#                     order (comments and blank lines removed).
# patch_section DIFF PATH...
#                     print the part of DIFF that patches each PATH (the
#                     name after "--- ", relative to the tree the diff is
#                     applied to).  A diff of the series has one section
#                     per file.  A path that is not in DIFF is an error
#                     (status 1, a message on stderr), never an empty output.
# preimage_from_diff DIFF ROOT
#                     write into ROOT, for every file section of DIFF, a file
#                     with the lines the hunks expect, at the line each hunk
#                     starts on (filler lines in between); print the paths
#                     written, one per line.  A stand-in for a source tree the
#                     test does not have.
# apply_sections DIFF TREE PATH...
#                     apply those sections of DIFF to TREE with patch -p0
#                     (-E, silent); PATCH_FUZZ is the fuzz factor (patch's
#                     default, 2, when unset; the series wants 0).
#                     Returns patch's status.

series_list() {
	sed -e 's/#.*//' -e 's/[[:space:]]*$//' -e '/^$/d' "$1/series"
}

patch_section() {
	_ps_d=$1
	shift
	for _ps_p in "$@"; do
		awk -v p="$_ps_p" '/^--- /{ on = ($2 == p); if (on) found = 1 } on { print } END { exit !found }' \
		    "$_ps_d" || { echo "patch_section: $_ps_p is not in $_ps_d" >&2; return 1; }
	done
}

apply_sections() {
	_as_d=$1
	_as_t=$2
	shift 2
	# the sections go through a file, so that a path that is not in the diff
	# is an error and not a silently shorter patch
	_as_f=$(mktemp "${TMPDIR:-.}/apply_sections.XXXXXX") || return 1
	if ! patch_section "$_as_d" "$@" > "$_as_f"; then
		rm -f "$_as_f"
		return 1
	fi
	patch -d "$_as_t" -p0 -E -s -F "${PATCH_FUZZ:-2}" -i "$_as_f"
	_as_rc=$?
	rm -f "$_as_f"
	return "$_as_rc"
}

preimage_from_diff() {
	awk -v root="$2" '
	/^--- / {
		if (out != "") close(out)
		f = $2; sub(/\.orig$/, "", f)
		out = root "/" f; d = out; sub(/\/[^\/]*$/, "", d)
		system("mkdir -p \"" d "\"")
		printf "" > out
		n = 0
		print f
		next
	}
	/^\+\+\+ / { next }
	/^@@ / {
		split($2, a, ","); start = substr(a[1], 2) + 0
		while (n < start - 1) { n++; printf "/* filler %d */\n", n > out }
		next
	}
	/^-/ || /^ / { print substr($0, 2) > out; n++ }
	' "$1"
}

# apply_series_files SERIESDIR TREE PATH...
#                     apply to TREE, in series order, the section of every
#                     diff of SERIESDIR/series that patches each PATH (the
#                     diffs that do not name a PATH are skipped).  TREE holds
#                     the pristine files.  PATCH_FUZZ as for apply_sections.
#                     Returns the first failure of patch.
apply_series_files() {
	_af_dir=$1
	_af_tree=$2
	shift 2
	for _af_e in $(series_list "$_af_dir"); do
		for _af_p in "$@"; do
			grep -q "^--- $_af_p\$" "$_af_dir/$_af_e" || continue
			apply_sections "$_af_dir/$_af_e" "$_af_tree" "$_af_p" || return 1
		done
	done
}
