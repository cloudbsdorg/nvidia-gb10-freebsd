#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 3 of 18: packaged drm
# Sourced by make_install_flow_test.sh; not a program of its own.
#


# (Track #2475) On amd64 the DRM modules of the target system come from
# FreeBSD's drm-kmod packages; this repository does not install them.  The
# packaged drm.ko which is already in the destination is left exactly as it
# is, and it is not claimed in our manifest or in the machine output.
if [ "$arch" = amd64 ]; then
	_mf=$D1/var/db/nvidia-gb10-freebsd/installed.manifest
	_drm_left=1
	[ "$(cat "$D1/boot/modules/drm.ko" 2>/dev/null)" = "$drm_standin" ] || _drm_left=0
	[ "$(cat "$D1/boot/modules/dmabuf.ko" 2>/dev/null)" = "$dmabuf_standin" ] || _drm_left=0
	if [ -f "$_mf" ]; then
		grep -Eq '(^|[^[:alnum:]_.-])drm\.ko' "$_mf" && _drm_left=0
		grep -Eq '(^|[^[:alnum:]_.-])dmabuf\.ko' "$_mf" && _drm_left=0
	fi
	grep -q '^installed /boot/modules/drm\.ko' "$S/installed.out" && _drm_left=0
	grep -q '^installed /boot/modules/dmabuf\.ko' "$S/installed.out" && _drm_left=0
	if [ "$_drm_left" = 1 ] && python3 -I - "$S/installed.json" <<'EOF'
import json, sys
d = json.loads(open(sys.argv[1]).read())
paths = [x["path"] for x in d["installed"]]
assert not any(p.endswith("/drm.ko") or p.endswith("/dmabuf.ko") for p in paths), paths
EOF
	then ok "amd64: the packaged drm.ko of the destination is left alone and is not in the manifest"
	else bad "amd64 DRM modules (manifest=[$(head -c 200 "$_mf" 2>/dev/null | tr '\n' ' ')] drm.ko=[$(head -c 40 "$D1/boot/modules/drm.ko" 2>/dev/null)]): the install touched the DRM modules of the destination"
	fi
	# The DRM policy on amd64 is a precondition of the install, not something
	# this repository provides: without a packaged drm.ko in the destination
	# the install is blocked and the block names the package which does.
	DND=$S/d-no-drm
	new_dest "$DND"
	rm -f -- "$DND/boot/modules/drm.ko" "$DND/boot/modules/dmabuf.ko"
	run_install "$W1" "$DND" "$S/nodrm.json" ACCEPT_NVIDIA_LICENSE=1 JSON=1
	rc=$?
	if [ "$rc" = 1 ] && python3 -I - "$S/nodrm.json" <<'EOF'
import json, sys
d = json.loads(open(sys.argv[1]).read().split('\n')[0])
assert d["outcome"] == "blocked", d
assert d["installed"] == [], d
b = [x for x in d["blockers"] if "drm" in (x["name"] + x["reason"] + x["fix"]).lower()]
assert b, d["blockers"]
EOF
	then ok "amd64: without a packaged drm.ko in the destination the install is blocked by the DRM policy"
	else bad "amd64 DRM policy (rc $rc): $(head -c 300 "$S/nodrm.json" | tr '\n' ' ')"
	fi
fi
