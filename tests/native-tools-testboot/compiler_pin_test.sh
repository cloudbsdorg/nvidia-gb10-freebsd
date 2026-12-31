#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# The PTX compiler the card tip is built with is one commit of openmesa, named in compiler-pin.tsv: one line, the word
# openmesa, a tab and the 40 hex digits of the commit.  The pin holds %smid, the writable globals with their starting values and
# pointers, and the exact f64 division without a switch in the environment (agent/2970-ptx-liveness, e91b9979ce2 and after; the pin is 8998a34183b, which also refuses what the ISA does not have: two state spaces on one ld or st, cache words that are not in the ISA, level::, and reports its commit and tree state with --version --json).
# usage: sh compiler_pin_test.sh
set -eu
kit=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
pin=$kit/compiler-pin.tsv
fails=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2', wanted '$3'"; fails=$((fails + 1)); fi; }
# the one check, read from standard input: used for the pin and for the negative controls
valid_pin() {
	awk -F'\t' 'NF == 2 && $1 == "openmesa" && $2 ~ /^[0-9a-f][0-9a-f]*$/ && length($2) == 40 { print "ok" }'
}
check "the pin is one line" "$(wc -l < "$pin" | tr -d ' ')" 1
check "the pin names openmesa and a full commit" "$(valid_pin < "$pin")" ok
# a short commit, a wrong name and an upper case digit are refused by the same check
check "a short commit is refused" "$(printf 'openmesa\te91b9979ce2\n' | valid_pin)" ""
check "another name is refused" "$(printf 'mesa\te91b9979ce23e2f8e4f919397909b25fad0250e1\n' | valid_pin)" ""
check "an upper case digit is refused" "$(printf 'openmesa\tE91b9979ce23e2f8e4f919397909b25fad0250e1\n' | valid_pin)" ""
check "a good line is accepted" "$(printf 'openmesa\te91b9979ce23e2f8e4f919397909b25fad0250e1\n' | valid_pin)" ok
[ "$fails" -eq 0 ] || exit 1
echo "compiler_pin_test: ok"
