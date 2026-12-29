#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause

set -eu
repo=$1
scratch=$2
rm_obj=$3
tree=$scratch/provider-tree
lib=$tree/lib/libnvkms
obj=$scratch/provider-obj
mkdir -p "$lib" "$obj"
cp -R "$repo/lib/libnvkms/." "$lib"
cp "$repo/SOURCES" "$tree"
ln -s "$repo/lib/libnvrm" "$tree/lib/libnvrm"
mkdir -p "$lib/providers"
cp -R "$repo/tests/libnvkms/providers/example" "$lib/providers/"
printf '%s\n' '    providers/example/nvkms_example.c' >>"$lib/nvkms_providers.def"
MAKEOBJDIR="$obj" make -C "$lib" LIBNVRM_OBJ="$rm_obj"
grep -qF "$lib/providers/example/nvkms_example.c" "$obj/.depend.nvkms_example.o"
cc -o "$obj/nvkms-info-static-provider" -I"$lib/include" \
    -I"$repo/lib/libnvrm/include" "$lib/nvkms-info/nvkms-info.c" \
    "$obj/libnvkms.a" -L"$rm_obj" -lnvrm
export LD_LIBRARY_PATH="$rm_obj"
rc=0
"$obj/nvkms-info-static-provider" --backend example --json >"$obj/example.json" || rc=$?
[ "$rc" -eq 1 ]
python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1]))
assert d["error"] == "not_supported" and d["message"] == "example provider reached", d
' "$obj/example.json"
