#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# manpages_style_test.sh [TREE] - the pages of the libraries pass
# "mandoc -T lint -W style": no line over 80 bytes, no sentence that does not
# start a line, no word an OS macro replaces.  A reference to a page that is
# not installed in the tree being checked is not a finding.  The check is
# proved first: a planted page with each kind of finding must be reported.
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
TREE=${1:-$(CDPATH= cd -- "$HERE/.." && pwd)}
: "${TMPDIR:?TMPDIR names the scratch directory}"
PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
W=$(mktemp -d "$TMPDIR/manpages-style.XXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM

findings() {	# findings PAGE: the lint findings that count
	mandoc -T lint -W style "$1" 2>&1 | grep -v 'referenced manual not found'
}

command -v mandoc >/dev/null 2>&1 || { bad "mandoc is not installed"; exit 1; }
cat >"$W/planted.3" <<'PAGE'
.Dd December 20, 2026
.Dt PLANTED 3
.Os
.Sh NAME
.Nm planted
.Nd a page with findings
.Sh DESCRIPTION
A sentence that ends here. Another one starts on the same line and this line is longer than eighty bytes.
The system is a FreeBSD machine.
PAGE
_n=$(findings "$W/planted.3" | wc -l)
if [ "$_n" -ge 3 ]; then
	ok "the check reports a planted long line, a sentence not at a line start and an OS word ($_n findings)"
else
	bad "the check proved nothing: $_n findings on the planted page"
fi

for page in lib/libnvrm/man/nvrm_managed.3 lib/libnvkms/man/nvkms.3 \
    lib/libnvkms/man/nvkms.7 lib/libcublas/man/libcublas.3 \
    lib/libcublas/conf/cublas-conf.1 lib/libcuda/man/libcuda.3 \
    lib/libcudart/man/libcudart.3; do
	if [ ! -f "$TREE/$page" ]; then bad "$page is missing"; continue; fi
	_f=$(findings "$TREE/$page")
	if [ -z "$_f" ]; then
		ok "$page lints clean at style level"
	else
		bad "$page: $(printf '%s\n' "$_f" | wc -l) findings"
		printf '%s\n' "$_f" | head -5 | sed 's/^/       /'
	fi
done
echo "manpages_style_test: $PASS ok, $FAIL failed"
[ "$FAIL" -eq 0 ]
