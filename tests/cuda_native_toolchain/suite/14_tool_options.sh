#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 14 of 18: tool options
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


mkdir "$W/ptxas-output-dir"
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 --output-file "$W/ptxas-output-dir" \
    "$W/direct.ptx" >"$W/ptxas-output-dir.out" 2>"$W/ptxas-output-dir.err"
rc=$?
[ $rc -eq 1 ] && [ -d "$W/ptxas-output-dir" ] &&
    [ -z "$(ls -A "$W/ptxas-output-dir")" ] &&
    grep -q 'output is a directory' "$W/ptxas-output-dir.err"
expect_rc "ptxas refuses an existing-directory output before creating anything" $? 0
mkdir "$W/fatbin-output-dir"
"$SDK/bin/fatbinary" -64 --create "$W/fatbin-output-dir" \
    --image3=kind=elf,sm=120,file="$W/direct.elf" \
    >"$W/fatbin-output-dir.out" 2>"$W/fatbin-output-dir.err"
rc=$?
[ $rc -eq 1 ] && [ -d "$W/fatbin-output-dir" ] &&
    [ -z "$(ls -A "$W/fatbin-output-dir")" ] &&
    grep -q 'output is a directory' "$W/fatbin-output-dir.err"
expect_rc "fatbinary refuses an existing-directory output before creating anything" $? 0

cr_ptx=$W/$(printf 'input\r.ptx')
cp "$W/direct.ptx" "$cr_ptx"
: >"$W/control-ptxas.trace"
CUDA_NATIVE_TRACE="$W/control-ptxas.trace" "$SDK/bin/ptxas" -m64 \
    --gpu-name sm_120 --output-file "$W/control-ptxas.o" "$cr_ptx" \
    >"$W/control-ptxas.out" 2>"$W/control-ptxas.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/control-ptxas.o" ] &&
    [ ! -s "$W/control-ptxas.trace" ] && grep -q 'control characters' "$W/control-ptxas.err"
expect_rc "ptxas refuses a CR in an input path without tracing it" $? 0
cr_elf=$W/$(printf 'image\r.o')
cp "$W/direct.elf" "$cr_elf"
: >"$W/control-fatbin.trace"
CUDA_NATIVE_TRACE="$W/control-fatbin.trace" "$SDK/bin/fatbinary" -64 \
    --create "$W/control.fatbin" --image3=kind=elf,sm=120,file="$cr_elf" \
    >"$W/control-fatbin.out" 2>"$W/control-fatbin.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/control.fatbin" ] &&
    [ ! -s "$W/control-fatbin.trace" ] && grep -q 'control characters' "$W/control-fatbin.err"
expect_rc "fatbinary refuses a CR in an image path without tracing it" $? 0

utf8_ptx=$W/rené.ptx
utf8_ptx_output=$W/cubin-é.o
cp "$W/direct.ptx" "$utf8_ptx"
CUDA_NATIVE_TRACE="$W/utf8-ptxas.trace" "$SDK/bin/ptxas" -m64 \
    --gpu-name sm_120 --output-file "$utf8_ptx_output" "$utf8_ptx" \
    >"$W/utf8-ptxas.out" 2>"$W/utf8-ptxas.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$utf8_ptx_output" ]
expect_rc "ptxas accepts valid UTF-8 input and output paths" $? 0
utf8_elf=$W/imagé.o
utf8_fatbin=$W/fatbin-é.fatbin
cp "$W/direct.o" "$utf8_elf"
CUDA_NATIVE_TRACE="$W/utf8-fatbin.trace" "$SDK/bin/fatbinary" -64 \
    --create "$utf8_fatbin" --image3=kind=elf,sm=120,file="$utf8_elf" \
    >"$W/utf8-fatbin.out" 2>"$W/utf8-fatbin.err"
rc=$?
[ $rc -eq 0 ] && [ -s "$utf8_fatbin" ] && [ ! -s "$W/utf8-fatbin.err" ]
expect_rc "fatbinary accepts valid UTF-8 image and output paths" $? 0
python3 -I - "$W/utf8-ptxas.trace" "$W/utf8-fatbin.trace" \
    "$utf8_ptx" "$utf8_ptx_output" "$utf8_elf" "$utf8_fatbin" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    pt = json.loads(f.read())
with open(sys.argv[2], encoding="utf-8") as f:
    fb = json.loads(f.read())
assert pt["input"] == sys.argv[3] and pt["output"] == sys.argv[4]
assert fb["images"][0]["file"] == sys.argv[5] and fb["output"] == sys.argv[6]
PY
expect_rc "JSON parsers recover the exact UTF-8 input and output paths" $? 0

invalid_ptx=$W/$(printf 'input\351.ptx')
cp "$W/direct.ptx" "$invalid_ptx"
: >"$W/invalid-ptxas.trace"
CUDA_NATIVE_TRACE="$W/invalid-ptxas.trace" "$SDK/bin/ptxas" -m64 \
    --gpu-name sm_120 --output-file "$W/invalid-ptxas.o" "$invalid_ptx" \
    >"$W/invalid-ptxas.out" 2>"$W/invalid-ptxas.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/invalid-ptxas.o" ] &&
    [ ! -s "$W/invalid-ptxas.trace" ] && grep -q 'invalid UTF-8' "$W/invalid-ptxas.err"
expect_rc "ptxas refuses malformed UTF-8 without emitting output or a trace" $? 0
invalid_elf=$W/$(printf 'image\351.o')
cp "$W/direct.elf" "$invalid_elf"
: >"$W/invalid-fatbin.trace"
CUDA_NATIVE_TRACE="$W/invalid-fatbin.trace" "$SDK/bin/fatbinary" -64 \
    --create "$W/invalid.fatbin" --image3=kind=elf,sm=120,file="$invalid_elf" \
    >"$W/invalid-fatbin.out" 2>"$W/invalid-fatbin.err"
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/invalid.fatbin" ] &&
    [ ! -s "$W/invalid-fatbin.trace" ] && grep -q 'invalid UTF-8' "$W/invalid-fatbin.err"
expect_rc "fatbinary refuses malformed UTF-8 without emitting output or a trace" $? 0

printf 'CUDA-NATIVE-STUB-CUBIN 1\narch=sm_120\n---\n' >"$W/-sabc"
(cd "$W" && "$SDK/bin/fatbinary" -64 --create dash.fatbin \
    --image3=kind=elf,sm=120,file=-sabc) >"$W/dash-image.out" 2>"$W/dash-image.err"
rc=$?
dash_sha=$(cd "$W" && /sbin/sha256 -q -- ./-sabc)
dash_recorded=$("$SDK/bin/cuda-objdump" --json "$W/dash.fatbin" 2>/dev/null |
    python3 -I -c 'import json, sys; print(json.load(sys.stdin)["members"][0]["sha256"])')
[ $rc -eq 0 ] && [ "$dash_recorded" = "$dash_sha" ]
expect_rc "fatbinary hashes a dash-prefixed image as a file, not a sha256 option" $? 0

mkdir "$W/dash-ptx"
# Time: O(number of dash-prefixed fixtures).  Space: O(fixture count).
for dash_input in -sabc -g -O9 --verison --unsupported; do
	cp "$W/direct.ptx" "$W/dash-ptx/$dash_input"
done
dash_index=0
# Time: O(number of accepted dash-prefixed inputs).  Space: O(one output).
for dash_input in -sabc -g -O9; do
	(cd "$W/dash-ptx" && timeout 5 "$SDK/bin/ptxas" -m64 --gpu-name sm_120 \
	    --output-file "dash-$dash_index.o" -- "$dash_input") \
	    >"$W/dash-ptxas-$dash_index.out" 2>"$W/dash-ptxas-$dash_index.err"
	rc=$?
	dash_ptx_sha=$(/sbin/sha256 -q -- "$W/dash-ptx/$dash_input")
	dash_ptx_recorded=$(sed -n '3s/^ptx-sha256=//p' \
	    "$W/dash-ptx/dash-$dash_index.o" 2>/dev/null)
	# Compare bytes too, so an option-looking input cannot pass by name alone.
	sed '1,4d' "$W/dash-ptx/dash-$dash_index.o" \
	    >"$W/dash-ptx/dash-$dash_index.payload" 2>/dev/null
	[ $rc -eq 0 ] && [ "$dash_ptx_recorded" = "$dash_ptx_sha" ] &&
	    cmp -s "$W/direct.ptx" "$W/dash-ptx/dash-$dash_index.payload"
	expect_rc "ptxas -- $dash_input hashes and preserves the intended PTX" $? 0
	dash_index=$((dash_index + 1))
done
# Existing files must never turn unrecognised options into operands.
# Time: O(number of unsupported spellings).  Space: O(1).
for dash_input in -sabc -O9 --verison --unsupported; do
	(cd "$W/dash-ptx" && "$SDK/bin/ptxas" -m64 --gpu-name sm_120 \
	    --output-file refused.o "$dash_input") \
	    >"$W/dash-refused.out" 2>"$W/dash-refused.err"
	rc=$?
	[ $rc -eq 2 ] && [ ! -e "$W/dash-ptx/refused.o" ] &&
	    grep -Fq -- "unsupported option $dash_input" "$W/dash-refused.err"
	expect_rc "an existing $dash_input file does not legitimise an unsupported option" $? 0
done
(cd "$W/dash-ptx" && "$SDK/bin/ptxas" -m64 --gpu-name sm_120 \
    --output-file two-after-delimiter.o -- -g -sabc) \
    >"$W/two-after-delimiter.out" 2>"$W/two-after-delimiter.err"
rc=$?
[ $rc -eq 2 ] && grep -Fq 'only one PTX input is accepted' "$W/two-after-delimiter.err" &&
    [ ! -e "$W/dash-ptx/two-after-delimiter.o" ]
expect_rc "after -- every argument is positional and a second input is refused" $? 0

# An option added only to the validator must not leave a second parser spinning.
cp -R "$CN" "$W/cn-parse-once"
sed -i '' 's/strcmp(arg, "-64") == 0 || strcmp(arg, "-g") == 0/strcmp(arg, "-64") == 0 || strcmp(arg, "-g") == 0 || strcmp(arg, "-v") == 0/' \
    "$W/cn-parse-once/fatbin/nvfatbin.c"
sh "$W/cn-parse-once/mksdk.sh" "$W/sdk-parse-once" >"$W/parse-once-mksdk.log" 2>&1
build_rc=$?
timeout 5 "$W/sdk-parse-once/bin/fatbinary" -64 -v --create "$W/parse-once.fatbin" \
    --image3=kind=elf,sm=120,file="$W/direct.o" \
    >"$W/parse-once.out" 2>"$W/parse-once.err"
rc=$?
[ $build_rc -eq 0 ] && [ $rc -eq 0 ] && [ -s "$W/parse-once.fatbin" ]
expect_rc "fatbinary parses an accepted option once (mutant guarded by timeout 5)" $? 0

"$SDK/bin/ptxas" --unsupported >"$W/ptxas-refuse.out" 2>"$W/ptxas-refuse.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx 'nvptxas: unsupported option --unsupported; not supported by the cuda-native stub; see nvptxas(1); use -h for usage' "$W/ptxas-refuse.err"
expect_rc "ptxas rejects an unsupported option with rc 2 and its diagnostic" $? 0
"$SDK/bin/fatbinary" --unsupported >"$W/fatbin-refuse.out" 2>"$W/fatbin-refuse.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx 'fatbinary: unsupported option --unsupported; not supported by the cuda-native stub; see nvfatbin(1); use -h for usage' "$W/fatbin-refuse.err"
expect_rc "fatbinary rejects an unsupported option with rc 2 and its diagnostic" $? 0
"$SDK/bin/nvfatbin" --unsupported >"$W/nvfatbin-refuse.out" 2>"$W/nvfatbin-refuse.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx 'nvfatbin: unsupported option --unsupported; not supported by the cuda-native stub; see nvfatbin(1); use -h for usage' "$W/nvfatbin-refuse.err"
expect_rc "nvfatbin names itself in its diagnostics" $? 0
(
	CUDA_NATIVE_TOOL=x
	. "$CN/tools/cuda-native-tool-lib.sh"
	unsupported_option -q
) >"$W/third-tool.out" 2>"$W/third-tool.err"
rc=$?
[ $rc -eq 2 ] && [ ! -s "$W/third-tool.out" ] &&
    grep -Fqx 'x: unsupported option -q; not supported by the cuda-native stub; see x(1); use -h for usage' \
    "$W/third-tool.err"
expect_rc "the shared unsupported-option helper names any calling tool" $? 0
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 --output-file "$W/two-inputs.o" \
    "$W/direct.ptx" "$W/direct.ptx" >"$W/two-inputs.out" 2>"$W/two-inputs.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx "nvptxas: unexpected argument $W/direct.ptx; only one PTX input is accepted" \
    "$W/two-inputs.err" && [ ! -e "$W/two-inputs.o" ]
expect_rc "ptxas reports a second input as an unexpected argument" $? 0
"$SDK/bin/fatbinary" -64 --create "$W/stray.fatbin" stray.o \
    --image3=kind=elf,sm=120,file="$W/direct.elf" >"$W/stray.out" 2>"$W/stray.err"
rc=$?
[ $rc -eq 2 ] && grep -Fqx 'fatbinary: unexpected argument stray.o; images are given with --image3=' \
    "$W/stray.err" && [ ! -e "$W/stray.fatbin" ]
expect_rc "fatbinary reports a stray operand as an unexpected argument" $? 0
grep -Fq 'A real assembler is not provided yet' "$CN/man/nvptxas.1"
expect_rc "nvptxas(1), not an error diagnostic, says the real assembler is not provided yet" $? 0
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 "$W/direct.ptx" >/dev/null 2>&1
expect_rc "ptxas requires --output-file" $? 2
"$SDK/bin/fatbinary" -64 --create "$W/refused.fatbin" >/dev/null 2>&1
rc=$?
[ $rc -eq 2 ] && [ ! -e "$W/refused.fatbin" ]
expect_rc "fatbinary requires at least one image and leaves no output" $? 0
"$SDK/bin/fatbinary" -64 --create "$W/missing.fatbin" \
    --image3=kind=elf,sm=120,file="$W/does-not-exist" >/dev/null 2>&1
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/missing.fatbin" ]
expect_rc "fatbinary fails a missing image read without leaving output" $? 0
