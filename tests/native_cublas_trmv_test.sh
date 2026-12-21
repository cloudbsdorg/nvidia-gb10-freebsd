#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Run through landctl build-guard with the assigned scratch directory.

set -eu
mode=${1:-host}
case "$#:$mode" in
0:host|1:host|1:fake|1:device) ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac

tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec sh "$tests/native_cublas_trsm_test.sh" "$mode" trmv
