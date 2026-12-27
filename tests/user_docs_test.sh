#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# The documents a user reads (README*, man pages, pkg-descr, pkg-message) and
# the sysctl description strings describe the product only: no Track number
# and no "Track #N".  A ticket number in one of them fails this test.
# The check is a grep of its own, so it runs wherever the repository does.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
cd "$repo" || exit 1
fail=0
ok() { printf 'ok    %s\n' "$1"; }
bad() { printf 'FAIL  %s\n' "$1"; fail=$((fail + 1)); }

# a ticket number: "#2478" (three to five digits) or the word Track
PAT='#[0-9]{3,5}([^0-9A-Fa-f]|$)|Track([ #]|$)'

# tracked_files PATTERN...: the repository files matching the patterns.
# git ls-files keeps scratch trees (work/, tmp/) out of the check; where git
# or a repository is absent, find does the same with those trees pruned.
tracked_files() {
	if command -v git >/dev/null 2>&1 &&
	    git rev-parse --git-dir >/dev/null 2>&1; then
		git ls-files "$@" 2>/dev/null
		return
	fi
	set -f
	set -- $(for _p in "$@"; do printf '%s\n' "${_p##*/}"; done | sort -u)
	_fa=
	for _p in "$@"; do
		_fa="$_fa${_fa:+ -o} -name $_p"
	done
	# shellcheck disable=SC2086
	find . \( -name .git -o -name work -o -name tmp \) -prune -o \
	    -type f \( $_fa \) -print | sed 's|^\./||'
	set +f
}
docs=$(tracked_files 'README*' '*/README*' 'pkg-descr' '*/pkg-descr' \
    'pkg-message' '*/pkg-message' '*.[1-9]')
[ -n "$docs" ] || { echo 'FAIL  no user documents found' >&2; exit 1; }

# scan_docs: print file:line:text for every ticket number in the listed files
scan_docs() {
	printf '%s\n' "$1" | while read -r f; do
		[ -f "$f" ] && grep -nE "$PAT" "$f" | sed "s|^|$f:|"
	done
}

# sysctl_text FILE: the SYSCTL_ADD_* statements of FILE joined onto one line
# each, so a description on the line after the macro is still read
sysctl_text() {
	awk '
	/SYSCTL_(ADD_|STATIC_|PROC|INT|STRING|LONG|UINT|ULONG|U64|OPAQUE)/ { on = 1; buf = "" }
	on { buf = buf $0 " " }
	on && /\);[ \t]*$/ { print buf; on = 0 }
	'
}
# the literal strings only, so text between two strings is never read
sysctl_hits() {
	grep -oE '"([^"\\]|\\.)*"' | grep -E 'Track([ #]|$)|#[0-9]{3,5}'
}
scan_sysctl() {
	tracked_files '*.c' '*.h' | while read -r f; do
		sysctl_text < "$f" | sed "s|^|$f: |"
	done | sysctl_hits || true
}

# the check itself can fail: planted numbers are found (a pipe, no file)
if printf 'see Track #%s for more\n' 2478 | grep -qE "$PAT" &&
    printf 'a row (#2228) here\n' | grep -qE "$PAT" &&
    ! printf 'colour #abc123 and issue-free text\n' | grep -qE "$PAT"; then
	ok 'the pattern finds a planted Track number and passes plain text'
else
	bad 'the pattern does not behave on planted text'
fi
planted='SYSCTL_ADD_INT(ctx, kids, OID_AUTO, "x", CTLFLAG_RD, &v, 0,
    "the value (Track #'2478')");'
if printf '%s\n' "$planted" | sysctl_text | sysctl_hits >/dev/null; then
	ok 'a ticket number on the second line of a sysctl statement is found'
else
	bad 'a ticket number on a continuation line of a sysctl statement is missed'
fi

hits=$(scan_docs "$docs")
if [ -z "$hits" ]; then
	ok 'no Track number in the README files and manual pages'
else
	printf '%s\n' "$hits" >&2
	bad 'a Track number is in a user document'
fi

sd=$(scan_sysctl)
if [ -z "$sd" ]; then
	ok 'no Track number in a sysctl description'
else
	printf '%s\n' "$sd" >&2
	bad 'a Track number is in a sysctl description'
fi

# the user documents do not carry the test-boot process as a reason either
tb=$(printf '%s\n' "$docs" | while read -r f; do
	[ -f "$f" ] && grep -nE 'until a test boot|waits for a test boot' "$f" | sed "s|^|$f:|"
done)
if [ -z "$tb" ]; then
	ok 'no "until a test boot" in a user document'
else
	printf '%s\n' "$tb" >&2
	bad 'a user document gives a test boot as the reason'
fi

[ "$fail" -eq 0 ]
