#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 8 of 18: accepted options
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# ---- C1.1 round B: full compile, link and launch stubs ---------------------
SCHEMAS=$SDK/share/cuda-native/schema
native_rel=$(sed -n 's/^#define CUDA_NATIVE_VERSION \([0-9][0-9]*\)$/\1/p' "$CN/sdk/include/cuda.h")
native_version=$(printf '%d.%d.%d' \
    $((native_rel / 10000)) $((native_rel % 10000 / 100)) $((native_rel % 100)))
# The sources are POSIX sh even though the installed names have no suffix.
# Only the shared library has version placeholders; the tools are copied as-is.
# Time: O(number of tools).  Space: O(1).
# nvptxas is the shell tool; nvfatbin and cuda-objdump are C programs.
# Time: O(number of tools).  Space: O(1).
sh -n "$CN/tools/nvptxas.sh" >"$W/nvptxas-syntax.out" 2>&1
expect_rc "nvptxas.sh: POSIX shell syntax" $? 0
[ -x "$SDK/bin/nvptxas" ] && [ -x "$SDK/bin/ptxas" ]
expect_rc "mksdk.sh installs executable nvptxas and ptxas" $? 0
cmp -s "$SDK/bin/nvptxas" "$SDK/bin/ptxas"
expect_rc "nvptxas and ptxas are the same program" $? 0
# Time: O(number of C tools).  Space: O(1).
for tool in nvfatbin fatbinary cuda-objdump; do
	[ -x "$SDK/bin/$tool" ]
	expect_rc "mksdk.sh installs executable $tool" $? 0
done
cmp -s "$SDK/bin/nvfatbin" "$SDK/bin/fatbinary"
expect_rc "nvfatbin and fatbinary are the same program" $? 0
! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/nvfatbin" &&
    ! grep -Fq '@CUDA_NATIVE_VERSION' "$SDK/bin/cuda-objdump"
expect_rc "the C tools carry no version placeholder" $? 0
# Time: O(number of installed tool names).  Space: O(1).
for tool in nvptxas ptxas nvfatbin fatbinary; do
	"$SDK/bin/$tool" -h >"$W/$tool-help.out" 2>"$W/$tool-help.err"
	rc=$?
	[ $rc -eq 0 ] && grep -q '^usage: ' "$W/$tool-help.out" && [ ! -s "$W/$tool-help.err" ]
	expect_rc "$tool -h prints usage on stdout" $? 0
done
python3 -I - "$CN/man" "$W/nvptxas-help.out" "$W/nvfatbin-help.out" \
    "$SDK" "$W" <<'PY'
import re
import subprocess
import sys
from pathlib import Path

accepted = {
    "nvptxas": ["-h", "--help", "-m64", "-O0", "-O1", "-O2", "-O3",
                "-g", "-lineinfo", "--dont-merge-basicblocks", "--return-at-end",
                "--gpu-name", "--output-file", "--version", "--json"],
    "nvfatbin": ["-h", "--help", "-64", "-g", "--create", "--image3",
                 "--version", "--json"],
}
usage_forms = {
    "nvptxas": ["[-m64]", "[-O0|-O1|-O2|-O3]", "[-g]", "[-lineinfo]",
                "[--dont-merge-basicblocks]", "[--return-at-end]",
                "--gpu-name ARCH", "--output-file FILE", "[--] INPUT.ptx",
                "--version [--json]", "-h|--help"],
    "nvfatbin": ["[-64]", "[-g]", "--create FILE",
                 "--image3=kind=elf|ptx,sm=NNN,file=INPUT",
                 "--version [--json]", "-h|--help"],
}
for tool, options in accepted.items():
    text = (Path(sys.argv[1]) / (tool + ".1")).read_text(encoding="utf-8")
    usage_path = Path(sys.argv[2 if tool == "nvptxas" else 3])
    usage = usage_path.read_text(encoding="utf-8")
    lines = usage.splitlines()
    assert lines and all(len(line) <= 80 for line in lines), (tool, "width", lines)
    joined = " ".join(line.strip() for line in lines)
    for option in options:
        macro = r"(?m)^\.Fl " + re.escape(option[1:]) + r"(?:\s*[,.])?$"
        assert re.search(macro, text), (tool, option, "manual")
    for form in usage_forms[tool]:
        assert form in joined, (tool, form, "usage")

# Drive real compiles from the same accepted-option table.  Help and version
# forms have their own checks; --json is valid only after --version.
work = Path(sys.argv[5]) / "accepted-options"
work.mkdir()
ptx = work / "input.ptx"
elf = work / "input.o"
ptx.write_text(".target sm_120\n.visible .entry accepted() { ret; }\n", encoding="ascii")
elf.write_bytes(b"CUDA-NATIVE-STUB-CUBIN 1\narch=sm_120\n---\n")
for tool, options in accepted.items():
    for index, option in enumerate(options):
        if option in ("-h", "--help", "--version", "--json"):
            continue
        output = work / ("%s-%d.out" % (tool, index))
        if tool == "nvptxas":
            extra = {
                "--gpu-name": ["--gpu-name", "sm_120"],
                "--output-file": ["--output-file", str(output)],
            }.get(option, [option])
            command = [str(Path(sys.argv[4]) / "bin" / tool)] + extra + [
                "--gpu-name", "sm_120", "--output-file", str(output), str(ptx)]
            magic = b"CUDA-NATIVE-STUB-CUBIN 1\n"
        else:
            image = "--image3=kind=elf,sm=120,file=" + str(elf)
            extra = {
                "--create": ["--create", str(output)],
                "--image3": ["--image3=kind=ptx,sm=120,file=" + str(ptx)],
            }.get(option, [option])
            command = [str(Path(sys.argv[4]) / "bin" / tool)] + extra + [
                "--create", str(output), image]
            magic = b"\x10\xff\x10\xad"
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        assert result.returncode == 0, (tool, option, result.stderr.decode("utf-8", "replace"))
        assert output.read_bytes().startswith(magic), (tool, option, "output")
PY
expect_rc "manuals, exact usage grammar, width and real accepted-option compiles agree" $? 0
python3 -I - "$W/nvptxas-help.out" "$W/ptxas-help.out" \
    "$W/nvfatbin-help.out" "$W/fatbinary-help.out" <<'PY'
import sys
from pathlib import Path
# The C tools name themselves the way they were invoked; the shell tool
# keeps its canonical name.
names = {"nvptxas-help.out": "nvptxas", "ptxas-help.out": "nvptxas",
         "nvfatbin-help.out": "nvfatbin", "fatbinary-help.out": "fatbinary"}
for path in sys.argv[1:]:
    first = Path(path).read_text(encoding="utf-8").splitlines()[0]
    assert first.startswith("usage: " + names[Path(path).name] + " "), (path, first)
fatbin = Path(sys.argv[3]).read_text(encoding="utf-8")
assert "--image3=kind=elf|ptx,sm=NNN,file=INPUT" in fatbin
PY
expect_rc "usage names the program the way it was invoked" $? 0
"$SDK/bin/fatbinary" -64 --create "$W/alias-name.fatbin" \
    >"$W/alias-name.out" 2>"$W/alias-name.err"
rc=$?
[ $rc -eq 2 ] && grep -q '^fatbinary: ' "$W/alias-name.err"
expect_rc "the fatbinary alias names itself in its diagnostics" $? 0

# Prove that the exact usage assertion is not satisfied by the -g substring in
# --gpu-name.  The old substring check accepts this mutant; the grammar check
# must reject it.  A removed parser case must also fail a real invocation.
cp -R "$SDK" "$W/sdk-usage-mutant"
sed -i '' 's/ \[-g\]//' "$W/sdk-usage-mutant/bin/nvptxas"
"$W/sdk-usage-mutant/bin/nvptxas" -h >"$W/usage-mutant.out" 2>"$W/usage-mutant.err"
rc=$?
[ $rc -eq 0 ] && grep -q -- '-g' "$W/usage-mutant.out"
expect_rc "usage mutation fixture retains the old misleading -g substring" $? 0
python3 -I - "$W/usage-mutant.out" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    joined = " ".join(line.strip() for line in f)
assert "[-g]" in joined, joined
PY
expect_rc "mutant: removing only [-g] from nvptxas usage is detected" $? 1
cp -R "$SDK" "$W/sdk-no-lineinfo"
sed -i '' 's/ | -lineinfo//' "$W/sdk-no-lineinfo/bin/nvptxas"
"$W/sdk-no-lineinfo/bin/nvptxas" -lineinfo --gpu-name sm_120 \
    --output-file "$W/no-lineinfo.o" "$W/accepted-options/input.ptx" \
    >"$W/no-lineinfo.out" 2>"$W/no-lineinfo.err"
rc=$?
[ $rc -eq 2 ] && grep -Fq 'unsupported option -lineinfo' "$W/no-lineinfo.err"
expect_rc "mutant: deleting the -lineinfo parser case breaks its real compile" $? 0
