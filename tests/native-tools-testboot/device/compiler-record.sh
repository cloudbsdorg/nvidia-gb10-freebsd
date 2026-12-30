#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# compiler-record.sh - write the record of the build of a PTX compiler binary, for the step that builds it to call.
#
#   compiler-record.sh BINARY COMMIT [OUTFILE]
#       Writes OUTFILE (default: compiler-build.tsv next to BINARY) with two lines:
#           openmesa<TAB>COMMIT            the full commit (40 hex digits) of the openmesa tree BINARY was built from
#           HASH<TAB>nvptx-compile         the SHA-256 of BINARY
#       Refuses a COMMIT that is not 40 hex digits, a BINARY that is not a file, a BINARY that does not say it was built from COMMIT, from a
#       tree with no changes, from git (it asks: BINARY --version; a compiler that cannot answer, or answers another commit, a changed tree
#       or a commit that came from a build option, gets no record), and a hash that cannot be made (nothing is written then).
#
# The stage of the test kit carries the file next to nvptx-compile; device/build-guard.sh and the stage and clone checks refuse a
# compiler without it, with a hash that is not the binary's, or whose commit is not the one of tests/native-tools-testboot/compiler-pin.tsv.
# Exit 0 written; 1 refused; 64 a wrong use.
set -u

if command -v sha256 > /dev/null 2>&1; then
	hash_of() { sha256 -q "$1"; }
else
	hash_of() { sha256sum "$1" | cut -d' ' -f1; }
fi
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$here/../guard.sh"

[ $# -eq 2 ] || [ $# -eq 3 ] || { echo "usage: compiler-record.sh BINARY COMMIT [OUTFILE]" >&2; exit 64; }
binary=$1
commit=$2
out=${3:-$(dirname "$binary")/compiler-build.tsv}
[ -f "$binary" ] && [ ! -L "$binary" ] || { echo "compiler-record.sh: $binary is not a file" >&2; exit 1; }
case $commit in
*[!0-9a-f]*) commit= ;;
esac
[ ${#commit} -eq 40 ] || { echo "compiler-record.sh: the commit must be the 40 hex digits of the openmesa commit" >&2; exit 1; }
answer=$(guard_compiler_answer "$binary") || { echo "compiler-record.sh: ${answer#* }" >&2; exit 1; }
if [ "${answer#pass }" != "$commit clean git" ]; then
	echo "compiler-record.sh: $binary says it was built from ${answer#pass } (commit, changes, source), not from $commit with no changes, from git" >&2
	exit 1
fi
hash=$(hash_of "$binary") || hash=
case $hash in
*[!0-9a-f]*) hash= ;;
esac
[ ${#hash} -eq 64 ] || { echo "compiler-record.sh: the hash of $binary cannot be made: no record is written" >&2; exit 1; }
tmp=$out.new.$$
printf 'openmesa\t%s\n%s\tnvptx-compile\n' "$commit" "$hash" > "$tmp" || { rm -f "$tmp"; exit 1; }
mv -f "$tmp" "$out"
