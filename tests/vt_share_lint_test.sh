#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Prove that the vt_share core is vendor-neutral and that the lint rejects a
# planted vendor name in a scratch copy.
#
# Run: sh tests/vt_share_lint_test.sh

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/vt-share-lint-test.XXXXXXXX")
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM
rc=0
ok() { echo "ok   $*"; }
bad() { echo "FAIL $*"; rc=1; }
PATTERN='(^|[^[:alnum:]_])(nvidia|nvkms|amd|amdgpu|radeon|intel|i915|aspeed|apple|0x10de|0x1002|0x8086|0x1a03|0x106b)([^[:alnum:]_]|$)'

lint_tree() {
	grep -RIniE "$PATTERN" "$1" >"$T/hits" 2>"$T/errors"
	status=$?
	case "$status" in
	0)
		sed -n '1,240p' "$T/hits"
		return 1
		;;
	1)
		return 0
		;;
	*)
		sed -n '1,240p' "$T/errors"
		return 2
		;;
	esac
}

if lint_tree "$REPO/src/vt-share"; then
	ok "source tree is vendor-neutral"
else
	status=$?
	bad "source tree is vendor-neutral (lint status $status)"
fi

cp -R "$REPO/src/vt-share" "$T/vt-share"
printf '\n/* hamdi: contains a vendor substring, but not a whole word. */\n' \
    >>"$T/vt-share/vt_share_core.c"
if lint_tree "$T/vt-share"; then
	ok "whole-word matching does not reject an allowed substring"
else
	status=$?
	bad "whole-word negative control (lint status $status)"
fi
printf '\n/* nvidia: planted vendor name. */\n' >>"$T/vt-share/vt_share_core.c"
if lint_tree "$T/vt-share"; then
	bad "planted vendor name survived the lint"
else
	status=$?
	if [ "$status" -eq 1 ]; then
		ok "planted vendor name is rejected"
	else
		bad "planted-copy lint did not run correctly (status $status)"
	fi
fi

if [ "$rc" -eq 0 ]; then
	ok "vt_share vendor lint suite"
else
	echo "FAIL vt_share vendor lint suite"
fi
exit "$rc"
