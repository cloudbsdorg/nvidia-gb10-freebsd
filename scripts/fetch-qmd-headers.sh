#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# Checksum-verified fetch of the public compute class headers that name the
# launch descriptor fields (the QMD), at the revision of NVIDIA's open-gpu-doc
# pinned in SOURCES (ogdoc_repo, ogdoc_commit, ogdoc_qmd_dir and one
# ogdoc_sha256_<file> per file).  tests/libnvrm/qmd_fields_check.sh proves the
# table of the launch layouts against them.
#
# Usage: scripts/fetch-qmd-headers.sh [DESTDIR]
#   DESTDIR defaults to ${GB10_WORK:-<repo>/work}/sources.  The files land in
#   DESTDIR/open-gpu-doc-qmd-<commit>/ and nowhere else.  A file whose SHA-256
#   is not the pin, or whose first lines lack the MIT notice, is removed and
#   the script fails.  Every pin is format-checked before it is used.
#
# Test hooks: FETCH and SHA256, honoured only with GB10_TEST_HOOKS=1, as in
# fetch-sources.sh.

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
sources=${SOURCES_FILE:-$script_dir/../SOURCES}
. "$script_dir/lib.sh"

die() {
    echo "fetch-qmd-headers: $*" >&2
    exit 1
}

FETCH=$(test_hook fetch-qmd-headers FETCH /usr/bin/fetch) || exit 1
SHA256=$(test_hook fetch-qmd-headers SHA256 /sbin/sha256) || exit 1
raw_host=https://raw.githubusercontent.com
mit_text='Permission is hereby granted, free of charge'
notice_lines=25
# One attempt at a download is given this many seconds.  The first attempt is the
# plain one (IPv6 first, where the host has it); when it fails a second attempt
# is made over IPv4 only, since a host with a broken IPv6 route fails the first
# one only after the whole time.
FETCH_ATTEMPT_SECONDS=60

[ -f "$sources" ] || die "missing SOURCES file: $sources"
repo=$(sources_get "$sources" ogdoc_repo) || die "SOURCES: no ogdoc_repo"
commit=$(sources_get "$sources" ogdoc_commit) || die "SOURCES: no ogdoc_commit"
subdir=$(sources_get "$sources" ogdoc_qmd_dir) || die "SOURCES: no ogdoc_qmd_dir"
case $repo in
https://github.com/?*/?*) ;;
*) die "SOURCES: ogdoc_repo is not a github https URL: $repo" ;;
esac
case $commit in
*[!0-9a-f]*|'') die "SOURCES: ogdoc_commit is not lowercase hex" ;;
esac
[ ${#commit} -eq 40 ] || die "SOURCES: ogdoc_commit is not 40 hex digits"
case $subdir in
''|/*|*..*|*[!A-Za-z0-9._/-]*) die "SOURCES: ogdoc_qmd_dir is not a plain relative path: $subdir" ;;
esac
slug=${repo#https://github.com/}

destdir=${1:-${GB10_WORK:-$(CDPATH= cd -- "$script_dir/.." && pwd -P)/work}/sources}
[ ! -L "$destdir" ] || die "refusing DESTDIR $destdir: symlink"
mkdir -p -- "$destdir"
out=$destdir/open-gpu-doc-qmd-$commit
[ ! -L "$out" ] || die "refusing $out: symlink"
mkdir -p -- "$out"

# The files are the pins of the form ogdoc_sha256_<file>.
files=$(awk '$1 ~ /^ogdoc_sha256_/ { sub(/^ogdoc_sha256_/, "", $1); print $1 }' "$sources")
[ -n "$files" ] || die "SOURCES: no ogdoc_sha256_<file> pin"
for f in $files; do
    case $f in
    ''|.|..|*[!A-Za-z0-9._-]*) die "SOURCES: $f is not a usable file name" ;;
    esac
    want=$(sources_get "$sources" "ogdoc_sha256_$f") || die "SOURCES: no pin for $f"
    case $want in
    *[!0-9a-f]*|'') die "SOURCES: the pin of $f is not lowercase hex" ;;
    esac
    [ ${#want} -eq 64 ] || die "SOURCES: the pin of $f is not 64 hex digits"
    dest=$out/$f
    [ ! -L "$dest" ] || die "refusing $dest: symlink"
    if [ -f "$dest" ] && [ "$("$SHA256" -q -- "$dest")" = "$want" ] &&
        sed -n "1,${notice_lines}p" "$dest" | grep -q "$mit_text"; then
        echo "ok (cached): $f"
        continue
    fi
    part=$dest.part
    rm -f -- "$part"
    url=$raw_host/$slug/$commit/$subdir/$f
    if ! "$FETCH" -T "$FETCH_ATTEMPT_SECONDS" -o "$part" "$url"; then
        rm -f -- "$part"
        echo "fetch-qmd-headers: $f: the first attempt failed, trying IPv4 only" >&2
        "$FETCH" -4 -T "$FETCH_ATTEMPT_SECONDS" -o "$part" "$url" \
            || { rm -f -- "$part"; die "download failed: $f"; }
    fi
    got=$("$SHA256" -q -- "$part")
    if [ "$got" != "$want" ]; then
        rm -f -- "$part"
        die "sha256 mismatch for $f: expected $want got $got"
    fi
    if ! sed -n "1,${notice_lines}p" "$part" | grep -q "$mit_text"; then
        rm -f -- "$part"
        die "$f has no MIT notice in its first $notice_lines lines: not read"
    fi
    mv -- "$part" "$dest"
    echo "fetched: $f"
done
echo "ok: open-gpu-doc compute class headers at $commit in $out"
