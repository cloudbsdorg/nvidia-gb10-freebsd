#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
set -eu
ulimit -c 0
cd "$(dirname "$0")/../.."
work=$(mktemp -d "${TMPDIR:?}/app-edges.XXXXXXXX")
sdk=lib/cuda-native/sdk/include
cn=lib/cuda-native
awk -f lib/libcuda/version_map.awk -v mode=include lib/libcuda/Version.map > "$work/cuda_exports.inc"
# Parse the entire enum, including implicit values and multiple entries per line.
python3 - "$sdk" > "$work/errors.inc" <<'PY'
import pathlib
import re
import sys

for header, tag, check in [('cuda.h', 'CUresult_enum', 'DRIVER'),
                           ('driver_types.h', 'cudaError', 'RUNTIME')]:
    source = (pathlib.Path(sys.argv[1]) / header).read_text()
    source = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
    body = re.search(r'enum\s+' + tag + r'\s*\{([^}]*)}', source, re.ASCII)[1]
    # The driver results are one list that expands into the enum and the texts.
    for name in re.findall(r'^\s*ENTRY\((\w+),', source, re.ASCII | re.M):
        print(f'{check}({name});')
    for item in body.rstrip().removesuffix(',').split(','):
        if 'CUDA_NATIVE_DRIVER_RESULTS' in item:
            continue
        name = re.fullmatch(r'\s*(\w+)\s*(?:=.*)?', item, re.ASCII | re.S)[1]
        print(f'{check}({name});')
PY
sources=$(sh "$cn/sources.sh" libcuda "$PWD")
sources="$sources $(sh "$cn/sources.sh" runtime "$PWD")"
for file in $(sh "$cn/sources.sh" container "$PWD/$cn/fatbin"); do
	case "$sources" in
	*"/$file"*) ;;
	*) sources="$sources $cn/fatbin/$file" ;;
	esac
done
cc -std=gnu11 -Wall -Wextra -Werror -DCUDART_DRIVER_DIRECT -DCUDA_NATIVE_TESTING \
    -pthread -I"$work" -Ilib/libcuda -Ilib/libnvrm/include -Ilib/libcudart \
    -I"$sdk" -I"$cn/fatbin" tests/libcudart/app_edges.c $sources -lmd -lthr \
    -Wl,--wrap=calloc,--wrap=free -o "$work/edges"
unset CUDA_VISIBLE_DEVICES
export NVRM_BACKEND=fake CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=tiny
fail=0
for mode in names device host runtime pinned full attributes pointers pageable death; do
	if "$work/edges" "$mode"; then echo "ok $mode"; else echo "FAIL $mode"; fail=1; fi
done
exit "$fail"
