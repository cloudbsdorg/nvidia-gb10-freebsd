#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# find-drm-node.sh - print the DRM node of the NVIDIA card.  A step of tests/app-compat; not a user command.
#
# Usage: find-drm-node.sh
# The nodes are the cards of /dev/dri (APPC_DRI_DIR names another directory).  drm_info(1) says which driver
# each node has; the first one that is nvidia-drm is printed.  A card is never named by its PCI address and
# card0 is never assumed: a host with an Intel or AMD card next to the NVIDIA card gives the right node.
# Without drm_info, one card is that card; with more, the step says to pass -d.
# Exit: 0 and the node on standard output; 1 no node, or no way to tell which one (the reason on standard error).

set -u
LC_ALL=C
export LC_ALL

dir=${APPC_DRI_DIR:-/dev/dri}
EXIT_NONE=1
nodes=
count=0
for n in "$dir"/card*; do
	[ -e "$n" ] || continue
	nodes="$nodes $n"
	count=$((count + 1))
done
if [ "$count" -eq 0 ]; then
	echo "find-drm-node.sh: no DRM node in $dir" >&2
	exit "$EXIT_NONE"
fi
if command -v drm_info > /dev/null 2>&1; then
	for n in $nodes; do
		if drm_info "$n" 2> /dev/null | grep -i -E -m 1 'driver.*nvidia' > /dev/null; then
			echo "$n"
			exit 0
		fi
	done
	echo "find-drm-node.sh: no node of $dir is driven by nvidia-drm: is it loaded? (pass -d to name a node)" >&2
	exit "$EXIT_NONE"
fi
if [ "$count" -eq 1 ]; then
	echo "${nodes# }"
	exit 0
fi
echo "find-drm-node.sh: $count cards in $dir and no drm_info to tell which is NVIDIA: pass -d NODE" >&2
exit "$EXIT_NONE"
