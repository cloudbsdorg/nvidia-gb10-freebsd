#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# fake_ptxc.sh - a stand-in for the PTX compiler (nvptx-compile) for the
# engine of the PTX red set (run-ptx.sh --selftest and red_ptx_test.sh).
# It reads a module on standard input and answers the way the real tool
# does for --sm N, --json and --dry --json, in the model that
# FAKE_PTXC_MODEL names:
#   right   accepts everything and lowers every form: the size of the code
#           grows with the number of statements, a .maxnreg N caps the
#           registers at N
#   ignore  as right, but .maxnreg is not honoured (64 registers)
#   noop    accepts everything and does nothing: no kernel in the answer,
#           no form lowered
#   refuse  refuses every module
#   fault   fails with the status of a fault of the compiler (3)
#   only:W  refuses a module that holds the word W, else as right
FAKE_CODE_BASE=48
FAKE_CODE_PER_STATEMENT=16
FAKE_REGS_UNCAPPED=64
FAKE_EXIT_REFUSAL=1
FAKE_EXIT_FAULT=3

model=${FAKE_PTXC_MODEL:-right}
mode=code
while [ "$#" -gt 0 ]; do
	case $1 in
	--sm) sm=$2; shift ;;
	--json) mode=json ;;
	--dry) dry=yes ;;
	esac
	shift
done
src=$(cat)
refuse() {
	echo "nvptx-compile: 9:1: the instruction $1 is not supported yet" >&2
	exit "$FAKE_EXIT_REFUSAL"
}
case $model in
refuse) refuse fake ;;
fault) echo "nvptx-compile: internal error" >&2; exit "$FAKE_EXIT_FAULT" ;;
only:*)
	word=${model#only:}
	case $src in *"$word"*) refuse "$word" ;; esac
	model=right
	;;
esac
count=$(printf '%s' "$src" | tr -cd ';' | wc -c | tr -d ' ')
regs=$FAKE_REGS_UNCAPPED
code=$((FAKE_CODE_BASE + FAKE_CODE_PER_STATEMENT * count))
lowered=true
case $model in
noop) lowered=false ;;
right)
	cap=$(printf '%s' "$src" | sed -n 's/.*\.maxnreg *\([0-9][0-9]*\).*/\1/p' | sed -n 1p)
	[ -n "$cap" ] && regs=$cap
	;;
esac
if [ -n "${dry:-}" ]; then
	printf '%s' "$src" | tr ';' '\n' | awk -v sm="$sm" -v low="$lowered" '
	{ s = $0; sub(/^[ \t]*(@!?%[a-z0-9]+[ \t]+)?/, "", s); split(s, w, /[ \t]/)
	  if (w[1] ~ /^[a-z][a-z0-9_.:]*$/ && w[1] != "ret") name[++n] = w[1] }
	END { printf "{\"schema_version\":1,\"sm\":%d,\"unlowered_forms\":0,\"forms\":[", sm
	  for (i = 1; i <= n; i++)
	    printf "%s{\"name\":\"%s\",\"opcode\":\"x\",\"count\":1,\"first_line\":1,\"lowered\":%s}", (i > 1 ? "," : ""), name[i], low
	  print "]}" }'
	exit 0
fi
if [ "$model" = noop ]; then
	printf '{"schema_version":3,"sm":%d,"kernels":[]}\n' "$sm"
	exit 0
fi
printf '{"schema_version":3,"sm":%d,"kernels":[{"name":"k","code_bytes":%d,"gprs":%d,"shared_bytes":0,"local_bytes":0,"param_bytes":8}]}\n' \
    "$sm" "$code" "$regs"
