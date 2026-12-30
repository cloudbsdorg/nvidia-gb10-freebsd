#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# named_values_test.sh [TREE] - the meaningful numbers of some files have
# names.  Each rule is a file and a pattern that must not appear in its code
# outside a #define or an enum: a bare answer version, a bare register or size
# limit, a bare function mask.  A rule is proved to fire on a planted line
# before it is trusted (a rule that cannot fail proves nothing).
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
TREE=${1:-$(CDPATH= cd -- "$HERE/.." && pwd)}
: "${TMPDIR:?TMPDIR names the scratch directory}"
PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
W=$(mktemp -d "$TMPDIR/named-values.XXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM

# bare FILE REGEX: the lines of FILE that match REGEX and are not a #define
# or an enum line, with their numbers.
bare() {
	grep -n -E -e "$2" "$1" | grep -v -E '^[0-9]+:[[:space:]]*(#[[:space:]]*define|enum)' |
	    grep -v -E '^[0-9]+:[[:space:]]*(/\*|\*)'
}
rule() {	# rule NAME FILE REGEX PLANTED-LINE
	_name=$1 _file=$TREE/$2 _re=$3 _planted=$4
	printf '%s\n' "$_planted" >"$W/planted.c"
	if bare "$W/planted.c" "$_re" >/dev/null; then
		ok "$_name: the rule fires on a planted line"
	else
		bad "$_name: the rule does not fire on a planted line, it proves nothing"
		return
	fi
	if [ ! -f "$_file" ]; then bad "$_name: $2 is missing"; return; fi
	_hits=$(bare "$_file" "$_re")
	if [ -z "$_hits" ]; then
		ok "$_name"
	else
		bad "$_name: $2 has bare numbers:"
		printf '%s\n' "$_hits" | sed 's/^/       /'
	fi
}

C=lib/libcuda/cuda_compiler.c
rule "the answer version of the compiler has names" $C \
    'version (==|!=) [0-9]|->version = [0-9]|\? [0-9] : [0-9]' \
    '	if (version == 2) return 0;'
rule "the register limit of an entry has a name" $C \
    'gprs > [0-9]' '	if (e->gprs > 255) return -1;'
rule "the size limits of an entry have names" $C '1UL << 30' \
    '	if (e->shared > (1UL << 30)) return -1;'
# The module data region has the limit the entries have, under one name.
printf '%s\n' '#define MODULE_MAX_BYTES (1UL << 30)' >"$W/planted.c"
if grep -q '1UL << 30' "$W/planted.c"; then
	ok "the module limit: the rule fires on a planted line"
else
	bad "the module limit: the rule proves nothing"
fi
if grep -q '1UL << 30' "$TREE/lib/libcuda/cuda_compiler_module.c"; then
	bad "the module size limit is spelled again in cuda_compiler_module.c"
else
	ok "the module size limit has the name of the entry limits"
fi
rule "the function number of a requester ID has a name" \
    driver/platform/nvidia/gb10/smmu/gb10smmu_s2.c '& 7\b' \
    '	base = sid - (rid & 7);'

echo "named_values_test: $PASS ok, $FAIL failed"
[ "$FAIL" -eq 0 ]
