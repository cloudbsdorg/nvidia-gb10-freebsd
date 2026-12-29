#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
set -eu
cd "$(dirname "$0")"
: "${OGKM:?set OGKM to the MIT open module tree}"
out=$(mktemp -d "${TMPDIR:-$PWD}/bench.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
MAKEOBJDIR="$out" NVRM_FAKE_FIXTURES="$PWD/../libnvrm/fixtures/nvrm_fake_profiles.c" \
    make -C ../../lib/libnvrm OGKM="$OGKM" -j4
set -- -std=gnu11 -O2 -Wall -Wextra -Werror
cc "$@" -I../../lib/libnvrm/include native.c "$out/libnvrm.a" -lthr -o "$out/native"
cc "$@" cuda.c -ldl -o "$out/cuda"
if [ "$(uname -s)" = FreeBSD ]; then
    cc "$@" pci_test.c -ldl -o "$out/pci_test"
    "$out/pci_test"
fi
cc "$@" -shared -fPIC fixture.c -o "$out/libfixture.so"
python3 -B test.py "$out"
