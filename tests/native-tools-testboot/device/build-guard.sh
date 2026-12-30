#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# build-guard.sh - a run on a card may only be recorded for programs built from committed code.
#
#   build-guard.sh check REPO
#       Exit 0 when the sources of the device programs (tests/native-tools-testboot/device and tests/libcublas of the repository REPO)
#       have no change that is not committed and no file that is not tracked; 1 when they have (the files are named); 2 when the
#       repository cannot be asked (no repository, or git does not answer): a tree that cannot be shown clean is not clean.
#   build-guard.sh record REPO PAYLOAD OUTFILE
#       Writes OUTFILE: the line "commit<TAB>FULL-COMMIT" and one line "SHA256<TAB>NAME" for each device program (device_*), the
#       manifest (device-cuda-rows.txt) and the libraries that the programs link, found in PAYLOAD, in the order of their names.  It
#       runs the check first and writes nothing when the check does not pass.  build.sh calls both; the kit stages OUTFILE
#       (device-build.tsv) and its row device-cuda-rows copies it into the results of the run.  When PAYLOAD has nvptx-compile, it also
#       needs compiler-build.tsv (device/compiler-record.sh) with the full openmesa commit and the hash of that binary, and the commit must
#       be the one of the pin (tests/native-tools-testboot/compiler-pin.tsv of REPO, or the file BUILD_GUARD_PIN names); the commit is
#       the second line of OUTFILE: "openmesa<TAB>FULL-COMMIT".  A compiler with no record, with another hash or with another commit
#       than the pin is refused and nothing is written.  With COMMIT as a fifth word the record is written only when HEAD is still that
#       commit: the commit the build started from is the one the record names.
#   build-guard.sh export REPO DESTDIR
#       Runs the check, then writes the committed files of the watched paths (the sources of the programs, tests/libcublas, lib/libcublas and the headers
#       in lib/cuda-native/sdk/include) of HEAD into DESTDIR and prints the full commit: build.sh compiles from DESTDIR, so what is built is
#       the commit, whatever happens to the working tree during the build.  The watched paths are also checked again by record, after the
#       build.
#
# Exit 0 done; 1 refused (a dirty tree, a missing file); 2 git does not answer; 64 a wrong use.
set -u

# what the compiler says it was built from is asked of the binary (guard_compiler_answer)
_here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$_here/../guard.sh"

# the paths of the repository that the programs are built from, one to a line (a path may hold a space); BUILD_GUARD_PATHS names others
# (the test of this guard uses it for a path with a space)
DEVICE_PATHS=${BUILD_GUARD_PATHS:-"tests/native-tools-testboot/device
tests/libcublas
lib/libcublas
lib/cuda-native/sdk/include"}
RECORDED_LIBRARIES="libcuda.so.1 libcudart.so.13 libcublas.so.13 libcublasLt.so.13 libnvrm.so.1 nvptx-compile"

sha256_of() {
	if command -v sha256 > /dev/null 2>&1; then
		sha256 -q "$1"
	else
		sha256sum "$1" | cut -d' ' -f1
	fi
}

# the full commit of HEAD, or nothing
head_commit() {
	git -C "$1" rev-parse --verify HEAD 2> /dev/null
}

check() {
	_repo=$1
	_head=$(head_commit "$_repo") || _head=
	case $_head in
	[0-9a-f]*) [ ${#_head} -eq 40 ] || _head= ;;
	*) _head= ;;
	esac
	if [ -z "$_head" ]; then
		echo "build-guard.sh: git does not answer for $_repo, so the tree cannot be shown clean" >&2
		return 2
	fi
	_dirty=
	while IFS= read -r _path; do
		[ -n "$_path" ] || continue
		_one=$(git -C "$_repo" status --porcelain --untracked-files=all -- "$_path" 2> /dev/null) || {
			echo "build-guard.sh: git status failed in $_repo" >&2
			return 2
		}
		[ -z "$_one" ] || _dirty=${_dirty:+$_dirty
}$_one
	done <<EOF
$DEVICE_PATHS
EOF
	if [ -n "$_dirty" ]; then
		echo "build-guard.sh: the sources of the device programs are not committed, so the programs would run code the repository cannot show:" >&2
		printf '%s\n' "$_dirty" | sed 's/^/  /' >&2
		return 1
	fi
	return 0
}

# the openmesa commit of the staged compiler, when the record is valid, the binary is the recorded one and the commit is the pin's
compiler_commit() {
	_cpayload=$1
	_cpin=$2
	[ -f "$_cpayload/nvptx-compile" ] || return 0
	_crec=$_cpayload/compiler-build.tsv
	if [ ! -f "$_crec" ] || [ -L "$_crec" ]; then
		echo "build-guard.sh: nvptx-compile has no compiler-build.tsv, so the commit of the compiler it was built from is not recorded" >&2
		return 1
	fi
	_ccommit=$(awk -F'\t' 'NR == 1 && $1 == "openmesa" && NF == 2 && $2 ~ /^[0-9a-f]{40}$/ { print $2 }' "$_crec")
	_chash=$(awk -F'\t' 'NR == 2 && NF == 2 && $1 ~ /^[0-9a-f]{64}$/ && $2 == "nvptx-compile" { print $1 }' "$_crec")
	if [ -z "$_ccommit" ] || [ -z "$_chash" ] || [ "$(wc -l < "$_crec" | tr -d ' ')" != 2 ]; then
		echo "build-guard.sh: compiler-build.tsv does not hold the full openmesa commit and the hash of nvptx-compile" >&2
		return 1
	fi
	if [ "$(sha256_of "$_cpayload/nvptx-compile")" != "$_chash" ]; then
		echo "build-guard.sh: nvptx-compile is not the binary that compiler-build.tsv records (its hash differs)" >&2
		return 1
	fi
	_cpinned=$(awk -F'\t' 'NR == 1 && $1 == "openmesa" && NF == 2 && $2 ~ /^[0-9a-f]{40}$/ { print $2 }' "$_cpin" 2> /dev/null)
	if [ -z "$_cpinned" ]; then
		echo "build-guard.sh: there is no pin of the compiler to compare with ($_cpin)" >&2
		return 1
	fi
	if [ "$_ccommit" != "$_cpinned" ]; then
		echo "build-guard.sh: the compiler was built from openmesa $_ccommit, the pin is $_cpinned" >&2
		return 1
	fi
	_canswer=$(guard_compiler_answer "$_cpayload/nvptx-compile") || { echo "build-guard.sh: ${_canswer#* }" >&2; return 1; }
	if [ "${_canswer#pass }" != "$_ccommit clean git" ]; then
		echo "build-guard.sh: nvptx-compile says it was built from ${_canswer#pass } (commit, changes, source), not from the pin $_ccommit with no changes, from git" >&2
		return 1
	fi
	printf '%s\n' "$_ccommit"
}

# the committed files of the watched paths of HEAD, written into a directory; the full commit on the standard output
export_tree() {
	_repo=$1
	_dest=$2
	check "$_repo" || return $?
	_commit=$(head_commit "$_repo")
	mkdir -p "$_dest" || return 1
	while IFS= read -r _path; do
		[ -n "$_path" ] || continue
		git -C "$_repo" archive "$_commit" -- "$_path" | tar -xf - -C "$_dest" || {
			echo "build-guard.sh: cannot export $_path of $_commit" >&2
			return 1
		}
	done <<EOF
$DEVICE_PATHS
EOF
	printf '%s\n' "$_commit"
}

record() {
	_repo=$1
	_payload=$2
	_out=$3
	_expected=${4:-}
	check "$_repo" || return $?
	_commit=$(head_commit "$_repo")
	if [ -n "$_expected" ] && [ "$_expected" != "$_commit" ]; then
		echo "build-guard.sh: HEAD is $_commit, and the build started from $_expected: the programs are not those of one commit" >&2
		return 1
	fi
	_compiler=$(compiler_commit "$_payload" "${BUILD_GUARD_PIN:-$_repo/tests/native-tools-testboot/compiler-pin.tsv}") || return 1
	_tmp=$_out.new.$$
	{
		printf 'commit\t%s\n' "$_commit"
		[ -z "$_compiler" ] || printf 'openmesa\t%s\n' "$_compiler"
		for _name in $(ls "$_payload" | grep -E '^(device_[a-z0-9_]+|device-cuda-rows\.txt)$' | sort) $RECORDED_LIBRARIES; do
			[ -f "$_payload/$_name" ] || continue
			printf '%s\t%s\n' "$(sha256_of "$_payload/$_name")" "$_name"
		done
	} > "$_tmp" || { rm -f "$_tmp"; return 1; }
	if ! grep -q "^[0-9a-f]\{64\}	device_" "$_tmp"; then
		rm -f "$_tmp"
		echo "build-guard.sh: no device program in $_payload" >&2
		return 1
	fi
	mv -f "$_tmp" "$_out"
}

case ${1:-} in
check) [ $# -eq 2 ] || exit 64; check "$2"; exit $? ;;
record) [ $# -eq 4 ] || [ $# -eq 5 ] || exit 64; record "$2" "$3" "$4" "${5:-}"; exit $? ;;
export) [ $# -eq 3 ] || exit 64; export_tree "$2" "$3"; exit $? ;;
*) echo "usage: build-guard.sh check REPO | record REPO PAYLOAD OUTFILE [COMMIT] | export REPO DESTDIR" >&2; exit 64 ;;
esac
