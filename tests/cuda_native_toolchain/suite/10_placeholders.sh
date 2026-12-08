#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 10 of 18: placeholders
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# The shell tool and the C tools carry their version data in their own
# sources; the installed copies hold no placeholder.
TOOL_LIB=$SDK/share/cuda-native/cuda-native-tool-lib.sh
! grep -Fq '@CUDA_NATIVE_' "$CN/tools/nvptxas.sh" &&
    ! grep -Fq '@CUDA_NATIVE_' "$TOOL_LIB" &&
    [ "$(grep -c 's/@CUDA_NATIVE_VERSION@/$rel_version/g' "$CN/mksdk.sh")" -eq 1 ]
expect_rc "one mksdk substitution serves every source file with placeholders" $? 0
[ -f "$TOOL_LIB" ] && sh -n "$TOOL_LIB" >"$W/tool-lib-syntax.out" 2>&1 &&
    grep -Fq '@CUDA_NATIVE_VERSION@' "$CN/tools/cuda-native-tool-lib.sh" &&
    grep -Fq '@CUDA_NATIVE_VERSION_MAJOR@' "$CN/tools/cuda-native-tool-lib.sh" &&
    ! grep -Fq '@CUDA_NATIVE_VERSION' "$TOOL_LIB" &&
    grep -Fq '../share/cuda-native/cuda-native-tool-lib.sh' "$CN/tools/nvptxas.sh"
expect_rc "the shell tool sources the installed shared library relative to bin" $? 0
grep -Fq '@CUDA_NATIVE_VERSION@' "$CN/fatbin/nvfatbin.c" &&
    grep -Fq '@CUDA_NATIVE_VERSION_MAJOR@' "$CN/fatbin/nvfatbin.c" &&
    grep -Fq '@CUDA_NATIVE_VERSION@' "$CN/fatbin/cuda-objdump.c" &&
    ! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/nvfatbin" &&
    ! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/cuda-objdump"
expect_rc "the C tools carry the substituted version data" $? 0
grep -Fq '2427' "$CN/tools/cuda-native-tool-lib.sh" 2>/dev/null &&
    ! grep -Fq '2427' "$CN/tools/nvptxas.sh" &&
    grep -Fq '2427' "$CN/fatbin/nvfatbin.c" &&
    ! grep -Fq '2427' "$CN/fatbin/cuda-objdump.c"
expect_rc "the 2427 literal lives in the version data, not in an option message" $? 0
python3 -I - "$CN/tools/nvptxas.sh" <<'PY'
import sys
for path in sys.argv[1:]:
    with open(path, encoding="utf-8") as f:
        lines = [line.strip() for line in f if "--version" in line and not line.lstrip().startswith("echo ")]
    assert lines == ['[ "${1:-}" = --version ] && handle_version "$@"'], (path, lines)
PY
expect_rc "the shell tool delegates every --version path to the shared helper" $? 0
grep -Fq 'CUDA_NATIVE_VERSION_TEXT' "$CN/fatbin/nvfatbin.c" &&
    grep -Fq 'show_version' "$CN/fatbin/nvfatbin.c" &&
    ! grep -Fq 'cuda-native-tool-lib.sh' "$CN/fatbin/nvfatbin.c"
expect_rc "the C tool carries its own version data and no shell helper" $? 0
cp -R "$SDK" "$W/sdk-tool-lib-relocated"
"$W/sdk-tool-lib-relocated/bin/ptxas" --version >"$W/relocated-ptxas.out" 2>"$W/relocated-ptxas.err"
rc=$?
[ $rc -eq 0 ] && grep -Fqx "nvptxas (cuda-native) $native_version stub" "$W/relocated-ptxas.out" &&
    [ ! -s "$W/relocated-ptxas.err" ]
expect_rc "a relocated ptxas still loads its shared tool library" $? 0
mkdir -p "$W/symlink-bin" "$W/share/cuda-native"
printf 'echo DECOY >&2\nexit 1\n' >"$W/share/cuda-native/cuda-native-tool-lib.sh"
# Time: O(number of canonical tools).  Space: O(one version line).
for tool in nvptxas nvfatbin; do
	ln -s "$SDK/bin/$tool" "$W/symlink-bin/$tool"
	"$W/symlink-bin/$tool" --version >"$W/symlink-$tool.out" 2>"$W/symlink-$tool.err"
	rc=$?
	[ $rc -eq 0 ] && grep -Fqx "$tool (cuda-native) $native_version stub" \
	    "$W/symlink-$tool.out" && [ ! -s "$W/symlink-$tool.err" ]
	expect_rc "$tool resolves its real installation when invoked through a symlink" $? 0
done

# Dropping the first major-version sed expression used to affect only the
# placeholder-free tools.  It must now damage the shared library and be seen.
# Dropping the major-version substitution must be caught: the C tools carry
# the same placeholders, so the build itself fails without it.
cp -R "$CN" "$W/cn-substitution"
awk '!done && /s\/@CUDA_NATIVE_VERSION_MAJOR@/ { done=1; next } { print }' \
    "$W/cn-substitution/mksdk.sh" >"$W/cn-substitution/mksdk.sh.new" &&
    mv "$W/cn-substitution/mksdk.sh.new" "$W/cn-substitution/mksdk.sh"
sh "$W/cn-substitution/mksdk.sh" "$W/sdk-substitution" >"$W/substitution-mutant.log" 2>&1
rc=$?
[ $rc -ne 0 ] && grep -q 'CUDA_NATIVE_VERSION_MAJOR' "$W/substitution-mutant.log"
expect_rc "mutant: dropping the major-version substitution is caught" $? 0
