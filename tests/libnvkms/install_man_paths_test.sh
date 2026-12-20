#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause

set -eu
repo=$1
prefix=/usr/local
man3=$prefix/share/man/man3
# Load the shared staging/manifest predicate without running the installer.
eval "$(sed -n '/^nvkms_manual_aliases() {/,/^}/p' "$repo/scripts/make.sh")"
eval "$(sed -n '/^allowed_path() {/,/^}/p' "$repo/scripts/make.sh")"
name=nvidia-gb10-freebsd

allowed_path "$man3/nvkms.3" "$prefix"
allowed_path "$man3/nvkms_open.3" "$prefix"
rc=0
multiline=$(printf '%s\n%s' nvkms_unlisted nvkms_open.3)
for path in nvkms_unlisted.3 nvkms_dir/nvkms_open.3 "$multiline"; do
	if allowed_path "$man3/$path" "$prefix"; then
		echo "FAIL approved ungenerated NVKMS manual path $path"
		rc=1
	else
		echo "ok rejected ungenerated NVKMS manual path $path"
	fi
done
# Syntactically invalid paths must be rejected before matching alias records.
nvkms_manual_aliases() {
	echo 'alias lookup called' >&2
}
if output=$(allowed_path "$man3/nvkms_invalid name.3" "$prefix" 2>&1) ||
    [ -n "$output" ]; then
	echo 'FAIL an invalid manual basename reached alias matching'
	rc=1
else
	echo 'ok rejected an invalid manual basename before alias matching'
fi
exit "$rc"
