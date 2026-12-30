#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# llama-native-survey.sh - which CUDA names ggml-cuda uses that the cuda-native
# SDK and our two libraries do not have.
#
#   sh scripts/llama-native-survey.sh SRC SDK WORK [EXTRA_CPP_FLAGS...]
#
# SRC   a llama.cpp tree; ggml/src/ggml-cuda must exist
# SDK   a cuda-native SDK tree; include/cuda.h must exist
# WORK  a directory that does not exist yet; every intermediate file lands in
#       it and WORK/survey.md is the readable result
# EXTRA_CPP_FLAGS  appended to the compiler command line (the caller uses it
#       for -DCUDART_VERSION=<our CUDA_VERSION>, see docs/llama-native-build.md)
#
# Environment:
#   SURVEY_CLANG  the clang++ that reads the SDK (required; the base clang
#                 cannot, which is the finding of step 1)
#   SURVEY_ARCH   the --cuda-gpu-arch value (default sm_120)
#   SURVEY_DEFS   the preprocessor flags.  build-native-llama.sh sets this from
#                 the type pairs it builds with, so the survey describes the
#                 build that was attempted.  Standalone, the default is CUDA
#                 graphs and every flash-attention type pair, a superset of what
#                 a build asks for, so no name is missed because a pair is
#                 switched off.
#   REPO          the repository that holds lib/libcuda and lib/libcudart
#                 (default: the parent of this script's directory)
#
# The survey preprocesses one translation unit that includes every ggml-cuda
# source, twice (host and device), adding an empty stub for each header the
# SDK does not have until no new header is reported.  It then reads the CUDA
# names out of the two preprocessed passes and says, for each one, whether our
# libraries export it, the SDK declares it, or it is absent.
#
# Two shapes of name are read: a call (a name with a CUDA prefix followed by a
# parenthesis) and a type (a name with a CUDA prefix that ends in _t).  Both
# need a character in front of them that is not part of a word, so a name that
# merely ends in a CUDA name is not read as one.
#
# What the survey is not: it is a call-site survey, not a link map.  A name
# that only a real vendor header defines (CUBLAS_VER_MAJOR and the like, so
# cublasSetWorkspace) is not counted, and a name behind a macro is counted
# only when the macro is defined in the flags above.
#
# The survey writes nothing outside WORK.  A header name that is not a plain
# relative path (absolute, or with a .. component) is recorded as refused and
# ends the survey: a stub for it could be written somewhere else.
#
# Exit: 0 the survey converged, 1 it did not (the round cap, a refused name, or
#       a pass that failed for a reason other than a missing header; WORK then
#       holds an "incomplete" marker and survey.md says INCOMPLETE), 2 usage or
#       refusal.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1
REPO=${REPO:-$(CDPATH= cd -- "$HERE/.." && pwd)} || exit 1

# Time: O(1).  Space: O(1).
usage() {
	echo "usage: sh $0 SRC SDK WORK [EXTRA_CPP_FLAGS...]"
	echo "  SRC   a llama.cpp tree (ggml/src/ggml-cuda)"
	echo "  SDK   a cuda-native SDK tree (include/cuda.h)"
	echo "  WORK  a directory that does not exist yet"
	echo "env: SURVEY_CLANG (required), SURVEY_ARCH (sm_120), SURVEY_DEFS, REPO"
}

die2() {
	echo "llama-native-survey: $*" >&2
	exit 2
}

[ $# -ge 3 ] || {
	usage >&2
	exit 2
}
case $1 in
-*)
	usage >&2
	exit 2
	;;
esac
SRC=$1
SDK=$2
WORK=$3
shift 3

[ -d "$SRC/ggml/src/ggml-cuda" ] ||
    die2 "$SRC is not a llama.cpp tree (no ggml/src/ggml-cuda)"
[ -f "$SDK/include/cuda.h" ] ||
    die2 "$SDK is not a cuda-native SDK tree (no include/cuda.h)"
for map in lib/libcuda/Version.map lib/libcudart/Version.map; do
	[ -f "$REPO/$map" ] || die2 "$REPO/$map is missing; the exported names cannot be read"
done
CLANG=${SURVEY_CLANG:-}
[ -n "$CLANG" ] ||
    die2 "SURVEY_CLANG is not set (the base clang cannot read the SDK); set it to a clang++ that can, for example SURVEY_CLANG=/usr/local/llvm23/bin/clang++"
[ -x "$CLANG" ] || die2 "SURVEY_CLANG $CLANG is not executable"
ARCH=${SURVEY_ARCH:-sm_120}
# The flash-attention pair string is the one ggml/cmake/common.cmake compiles
# with: the pair list lowercased, its semicolons turned into commas, quoted.
DEFAULT_DEFS='-DGGML_CUDA_USE_GRAPHS -DGGML_CUDA_FA_QUANTS="q4_0-q4_0,q8_0-q8_0,f16-f16,bf16-bf16,f8_e4m3-f8_e4m3"'
DEFS=${SURVEY_DEFS:-$DEFAULT_DEFS}
[ ! -e "$WORK" ] || die2 "$WORK exists; give a directory that does not"
mkdir -p "$WORK/stubs" || die2 "cannot create $WORK"

# The union translation unit.  vendors/hip.h and vendors/musa.h are left out:
# both #error on a CUDA build, so they would stop the survey before it starts.
# Quoted includes resolve against the including file's directory, so every
# path in the union is absolute.
# find is read to its end and its own status is looked at: a directory it could not read would otherwise
# leave a shorter list that the status of sed passes for the whole one.
find "$SRC/ggml/src/ggml-cuda" -type f \( -name '*.cu' -o -name '*.cuh' -o -name '*.h' \) \
    > "$WORK/sources.list" 2> "$WORK/sources.err" ||
    { _fe=$(head -3 "$WORK/sources.err" | tr '\n' ' '); rm -rf "$WORK"
      die2 "the ggml-cuda sources could not all be listed (a partial list is not a survey): $_fe"; }
grep -v -e '/vendors/hip\.h$' -e '/vendors/musa\.h$' "$WORK/sources.list" |
    sort | sed 's/^/#include "/; s/$/"/' > "$WORK/all.cu" ||
    die2 "cannot write $WORK/all.cu"
files=$(wc -l < "$WORK/all.cu" | tr -d ' ')
[ "$files" -gt 0 ] || die2 "no ggml-cuda sources under $SRC"

# One round: both passes, then the headers the passes could not find.  A stub
# is an empty file under WORK/stubs, searched with -idirafter so a real SDK
# header always wins over it.  The survey has converged only when a round
# reports no new header and both of its passes succeeded.
# Time: O(rounds * source size).  Space: O(preprocessed union).
rounds=0
converged=0
host_rc=1
device_rc=1
refused=
: > "$WORK/missing.tsv"
: > "$WORK/rounds.log"
while [ "$rounds" -lt 40 ]; do
	rounds=$((rounds + 1))
	for pass in host device; do
		extra=
		[ "$pass" = device ] && extra=--cuda-device-only
		"$CLANG" -E -x cuda --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" $extra \
		    -I "$SRC/ggml/src/ggml-cuda" -I "$SRC/ggml/src" \
		    -I "$SRC/ggml/include" -I "$SRC/ggml" $DEFS "$@" \
		    -idirafter "$WORK/stubs" -o "$WORK/$pass.i" "$WORK/all.cu" \
		    2> "$WORK/$pass.err"
		rc=$?
		case $pass in
		host) host_rc=$rc ;;
		*) device_rc=$rc ;;
		esac
		printf 'round %s %s rc=%s\n' "$rounds" "$pass" "$rc" >> "$WORK/rounds.log"
		cp "$WORK/$pass.err" "$WORK/round-$rounds-$pass.err" ||
		    die2 "cannot keep the errors of round $rounds ($pass)"
	done
	cat "$WORK/host.err" "$WORK/device.err" |
	    sed -n "s/.*error: '\([^']*\)' file not found.*/\1/p" | sort -u > "$WORK/new.txt"
	if [ ! -s "$WORK/new.txt" ]; then
		if [ "$host_rc" -eq 0 ] && [ "$device_rc" -eq 0 ]; then
			converged=1
		fi
		break
	fi
	# One name per line, read as a line: a name with a space or a glob
	# character in it stays one name.
	while IFS= read -r h; do
		[ -n "$h" ] || continue
		# The file that asks for the header is the one whose own #include
		# failed: the location on the error line.  The "In file included
		# from" notes name the files that pulled that file in, so the last
		# of them is the includer's includer, not the includer; it is only
		# used when the error line carries no location of its own.
		who=$(awk -v h="$h" '
			/^In file included from / {
				inc = $0
				sub(/^In file included from /, "", inc)
				sub(/:$/, "", inc)
				next
			}
			index($0, h) > 0 && index($0, "file not found") > 0 {
				loc = $0
				if (sub(/:[0-9]+: (fatal )?error:.*$/, "", loc)) {
					print loc
					exit
				}
				if (inc != "") {
					print inc
					exit
				}
				print "unknown"
				exit
			}' "$WORK/host.err" "$WORK/device.err")
		case $h in
		/* | .. | ../* | */../* | */..)
			printf '%s\t%s\trefused\n' "$h" "${who:-unknown}" >> "$WORK/missing.tsv"
			refused=$h
			break
			;;
		esac
		mkdir -p "$WORK/stubs/$(dirname -- "$h")" || die2 "cannot stub $h"
		: > "$WORK/stubs/$h" || die2 "cannot stub $h"
		printf '%s\t%s\tstubbed\n' "$h" "${who:-unknown}" >> "$WORK/missing.tsv"
	done < "$WORK/new.txt"
	if [ -n "$refused" ]; then
		printf 'round %s refused: %s\n' "$rounds" "$refused" >> "$WORK/rounds.log"
		break
	fi
	printf 'round %s stubbed: %s\n' "$rounds" "$(tr '\n' ' ' < "$WORK/new.txt")" \
	    >> "$WORK/rounds.log"
done

reason=
if [ "$converged" -eq 0 ]; then
	if [ -n "$refused" ]; then
		reason="refused to stub $refused: it is not a plain relative path, so a stub for it could be written outside $WORK"
	elif [ "$rounds" -ge 40 ]; then
		reason="the round cap (40 rounds) was reached without converging"
	else
		reason="the last preprocessing pass failed (host rc=$host_rc, device rc=$device_rc) without reporting a missing header"
	fi
	printf '%s\n' "$reason" > "$WORK/incomplete" || die2 "cannot write $WORK/incomplete"
fi

# The errors that are not a missing header: they say what the SDK still cannot
# compile once every header exists.
{
	grep -h 'error:' "$WORK/host.err" "$WORK/device.err" |
	    grep -v 'file not found' | sort -u
} > "$WORK/other-errors.txt" 2>/dev/null || : > "$WORK/other-errors.txt"

# names_of PASS - the CUDA names of one preprocessed pass, taken only from
# ggml-cuda's own files (the # <n> "<file>" markers say whose code a line is).
# Two shapes are read: a call and a type.  Both need a character in front of
# them that is not part of a word, so mycudaFoo( is not read as cudaFoo.
# Time: O(preprocessed pass).  Space: O(distinct names).
names_of() {
	awk '
		/^# [0-9]+ "/ {
			file = $0
			sub(/^# [0-9]+ "/, "", file)
			sub(/".*$/, "", file)
			inside = (file ~ /ggml\/src\/ggml-cuda/)
			next
		}
		inside {
			rest = $0
			while (match(rest, /(^|[^A-Za-z0-9_])(cuda|cu|cublas|cublasLt|nccl|nvml)[A-Z][A-Za-z0-9_]*[ \t]*\(/)) {
				hit = substr(rest, RSTART, RLENGTH)
				if (match(hit, /(cuda|cu|cublas|cublasLt|nccl|nvml)[A-Z][A-Za-z0-9_]*/)) {
					print substr(hit, RSTART, RLENGTH)
				}
				rest = substr(rest, RSTART + RLENGTH)
			}
			rest = $0
			while (match(rest, /(^|[^A-Za-z0-9_])(cuda|cu|cublas|cublasLt|nccl|nvml)[A-Za-z0-9_]*_t([^A-Za-z0-9_]|$)/)) {
				hit = substr(rest, RSTART, RLENGTH)
				if (match(hit, /(cuda|cu|cublas|cublasLt|nccl|nvml)[A-Za-z0-9_]*_t/)) {
					print substr(hit, RSTART, RLENGTH)
				}
				rest = substr(rest, RSTART + RLENGTH)
			}
		}' "$WORK/$1.i" 2>/dev/null | sort -u
}

# own_types - the type names ggml-cuda declares itself (a `using NAME = ...` or
# a typedef in one of its own files).  Such a name is not something the SDK has
# to provide, so it is not a gap.
# Time: O(preprocessed passes).  Space: O(distinct names).
own_types() {
	awk '
		/^# [0-9]+ "/ {
			file = $0
			sub(/^# [0-9]+ "/, "", file)
			sub(/".*$/, "", file)
			inside = (file ~ /ggml\/src\/ggml-cuda/)
			next
		}
		inside {
			rest = $0
			while (match(rest, /(^|[^A-Za-z0-9_])using[ \t]+(cuda|cu|cublas|cublasLt|nccl|nvml)[A-Za-z0-9_]*_t[ \t]*=/)) {
				hit = substr(rest, RSTART, RLENGTH)
				if (match(hit, /(cuda|cu|cublas|cublasLt|nccl|nvml)[A-Za-z0-9_]*_t/)) {
					print substr(hit, RSTART, RLENGTH)
				}
				rest = substr(rest, RSTART + RLENGTH)
			}
			rest = $0
			while (match(rest, /typedef[ \t][^;]*[ \t*](cuda|cu|cublas|cublasLt|nccl|nvml)[A-Za-z0-9_]*_t[ \t]*;/)) {
				hit = substr(rest, RSTART, RLENGTH)
				if (match(hit, /(cuda|cu|cublas|cublasLt|nccl|nvml)[A-Za-z0-9_]*_t/)) {
					print substr(hit, RSTART, RLENGTH)
				}
				rest = substr(rest, RSTART + RLENGTH)
			}
		}' "$WORK/host.i" "$WORK/device.i" 2>/dev/null | sort -u
}

: > "$WORK/host.names"
: > "$WORK/device.names"
[ -f "$WORK/host.i" ] && names_of host > "$WORK/host.names"
[ -f "$WORK/device.i" ] && names_of device > "$WORK/device.names"
if [ -f "$WORK/host.i" ] || [ -f "$WORK/device.i" ]; then
	own_types > "$WORK/own.names"
else
	: > "$WORK/own.names"
fi

# The names our two libraries export: every global: section of both version
# maps, whatever the block is called.
exported=$(awk '
	/^[ \t]*global:/ { inside = 1; next }
	/^[ \t]*local:/ { inside = 0; next }
	inside && /^[ \t]*[A-Za-z_][A-Za-z0-9_]*[ \t]*;/ {
		name = $0
		sub(/^[ \t]+/, "", name)
		sub(/[ \t]*;.*$/, "", name)
		print name
	}' "$REPO/lib/libcuda/Version.map" "$REPO/lib/libcudart/Version.map" | sort -u)

cat "$WORK/host.names" "$WORK/device.names" | sort -u > "$WORK/all.names"
# A type is never an exported symbol: it is judged against the SDK headers
# alone, and a type ggml-cuda declares itself is not a gap at all.
# Time: O(names * SDK headers).  Space: O(names).
while read -r n; do
	[ -n "$n" ] || continue
	case $n in
	*_t) kind=type ;;
	*) kind=call ;;
	esac
	if [ "$kind" = type ] && grep -qx -- "$n" "$WORK/own.names"; then
		st=own
	elif [ "$kind" = call ] && printf '%s\n' "$exported" | grep -qx -- "$n"; then
		st=exported
	elif grep -rqE "(^|[^A-Za-z0-9_])$n([^A-Za-z0-9_]|$)" "$SDK/include"; then
		st=declared
	else
		st=absent
	fi
	if grep -qx -- "$n" "$WORK/host.names"; then
		pass=host
	else
		pass=device-only
	fi
	printf '%-9s %-12s %-5s %s\n' "$st" "$pass" "$kind" "$n"
done < "$WORK/all.names" | sort > "$WORK/symbols.txt"

# count PREFIX FILE - the lines of FILE that start with PREFIX.  grep prints 0
# and fails when nothing matches, so the failure is not read as "no output".
count() {
	c=$(grep -c "^$1" "$2" 2>/dev/null) || c=0
	printf '%s' "$c"
}
n_missing=$(sort -u "$WORK/missing.tsv" | wc -l | tr -d ' ')
n_host=$(wc -l < "$WORK/host.names" | tr -d ' ')
n_device=$(wc -l < "$WORK/device.names" | tr -d ' ')
n_exported=$(count exported "$WORK/symbols.txt")
n_declared=$(count declared "$WORK/symbols.txt")
n_own=$(count own "$WORK/symbols.txt")
n_absent=$(count absent "$WORK/symbols.txt")
n_absent_calls=$(awk '$1 == "absent" && $3 == "call"' "$WORK/symbols.txt" | wc -l | tr -d ' ')
n_absent_types=$(awk '$1 == "absent" && $3 == "type"' "$WORK/symbols.txt" | wc -l | tr -d ' ')

{
	echo "# ggml-cuda against the cuda-native SDK"
	echo
	echo "- source tree: $SRC"
	echo "- SDK: $SDK"
	echo "- compiler: $CLANG ($("$CLANG" --version 2>/dev/null | sed -n 1p))"
	echo "- architecture: $ARCH"
	echo "- defines: $DEFS $*"
	echo "- files in the union: $files (vendors/hip.h and vendors/musa.h are left"
	echo "  out: both #error on a CUDA build)"
	echo "- rounds: $rounds; converged: $converged"
	echo "- last pass: host rc=$host_rc, device rc=$device_rc"
	echo "- the errors of every round and pass: $WORK/round-<round>-<pass>.err"
	if [ "$converged" -eq 0 ]; then
		echo "- INCOMPLETE: $reason"
	fi
	echo
	echo "## Headers the SDK does not have ($n_missing)"
	echo
	echo "header<TAB>the file whose include of it failed<TAB>what the survey did"
	sort -u "$WORK/missing.tsv"
	echo
	echo "## Errors that are not a missing header"
	echo
	if [ -s "$WORK/other-errors.txt" ]; then
		sed -n 1,40p "$WORK/other-errors.txt"
	else
		echo "none"
	fi
	echo
	echo "## Names ggml-cuda uses (host $n_host, device $n_device)"
	echo
	echo "exported $n_exported, declared in the SDK $n_declared, declared by ggml-cuda itself $n_own, absent $n_absent"
	echo "of the absent names: $n_absent_calls calls and $n_absent_types types"
	echo
	echo "status is one of: exported (our two libraries export it), declared (an"
	echo "SDK header declares it), own (ggml-cuda declares it itself), absent"
	echo
	echo "status    pass         kind  name"
	cat "$WORK/symbols.txt"
} > "$WORK/survey.md" || die2 "cannot write $WORK/survey.md"

echo "survey: $WORK/survey.md (missing headers $n_missing, absent names $n_absent)"
if [ "$converged" -eq 0 ]; then
	echo "llama-native-survey: INCOMPLETE: $reason" >&2
	exit 1
fi
exit 0
