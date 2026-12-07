#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# find-drm-node.sh - print the DRM node of the NVIDIA card.  A step of tests/app-compat; not a user command.
#
# Usage: find-drm-node.sh
# The nodes are the device nodes of /dev/dri (APPC_DRI_DIR names another directory): an entry of the
# directory that is not a device node is not a DRM node, and it is never printed.  Two sources say
# which card is the NVIDIA one, and both are asked about every card:
#
#   the kernel   the sysctl hw.dri.N.name of the device N names its driver, for example
#                "nvidia-drm 0xa8".  The card node of that device is cardN: the kernel numbers the
#                card nodes and the devices in the same order (the DRM core gives the card minor
#                and the hw.dri.N unit of a device from the same free list, in the order the
#                devices register), so the number of the node is the number of the device.  The
#                kernel names at most ten devices (hw.dri.0.name to hw.dri.9.name); the step reads
#                them all and believes the mapping only when every device the kernel names is a
#                card of the directory and every card has its device named, which is the case when
#                every device of the host has a card node.
#   drm_info(1)  it names the driver of the node it is given.
#
# drm_info(1) has the last word: when the two name different drivers for the same node, or
# different nodes as the NVIDIA one, the number of the device is not the number of the card on that
# host, and drm_info(1) (which names the driver of the node itself) decides, as it did before.
# A source that cannot tell is not a source that says yes: the step refuses rather than guess, and
# only where it used to (one card and no drm_info at all is still that card).
# A card is never named by its PCI address and card0 is never assumed: a host with an Intel or AMD
# card next to the NVIDIA card gives the right node.
# Exit: 0 and the node on standard output; 1 no node, or no way to tell which one (the reason on standard error).

set -u
LC_ALL=C
export LC_ALL

dir=${APPC_DRI_DIR:-/dev/dri}
EXIT_NONE=1
STATUS_FALSE=1		# the status of a helper that answers no
DEVICES_MAX=10		# the kernel names at most this many DRM devices
nodes=
count=0
plain=
for n in "$dir"/card*; do
	[ -e "$n" ] || continue
	if [ -c "$n" ]; then
		nodes="$nodes $n"
		count=$((count + 1))
	else
		plain="$plain $n"
	fi
done
if [ "$count" -eq 0 ]; then
	if [ -n "$plain" ]; then
		echo "find-drm-node.sh: no DRM node in $dir: ${plain# } is not a device node" >&2
	else
		echo "find-drm-node.sh: no DRM node in $dir" >&2
	fi
	exit "$EXIT_NONE"
fi

# The driver a source names for a node: the kernel names the driver of the device of the node (the
# number of the node is the number of the device), drm_info(1) names the driver of the node.  The
# word is empty when the source says nothing.
kernel_driver() { # NUMBER
	sysctl -n "hw.dri.$1.name" 2> /dev/null | awk '{ print $1; exit }' | tr '[:upper:]' '[:lower:]'
}

drm_info_driver() { # NODE
	command -v drm_info > /dev/null 2>&1 || return 0
	# a drm_info(1) that failed names no driver, whatever it printed
	_out=$(drm_info "$1" 2> /dev/null) || return 0
	_out=$(printf '%s\n' "$_out" | tr '[:upper:]' '[:lower:]')
	# the driver is named by a label at the start of the line ("driver: nvidia-drm", "drm driver:
	# nvidia-drm", a tree drawing before the label); a word in the middle of a sentence ("failed to
	# query driver: ...") is not one
	_d=$(printf '%s\n' "$_out" | grep -E -m 1 '^[^[:alnum:]]*([a-z]+[[:space:]]+)?driver[[:space:]]*:' |
		sed -e 's/^[^:]*:[[:space:]]*//' | awk '{ print $1; exit }')
	if [ -z "$_d" ]; then
		# a label without a colon: "drm driver nvidia-drm"
		_d=$(printf '%s\n' "$_out" | grep -E -m 1 '^[^[:alnum:]]*([a-z]+[[:space:]]+)?driver[[:space:]]+[a-z0-9_-]+' |
			sed -e 's/.*driver[[:space:]]*//' | awk '{ print $1; exit }')
	fi
	case $_d in
	'' | *[!a-z0-9_-]*) _d= ;;
	esac
	printf '%s\n' "$_d"
}

# is_nvidia: whether the driver word names NVIDIA (the kernel names the driver nvidia-drm, and
# drm_info(1) names it nvidia)
is_nvidia() { # DRIVER
	case $1 in
	nvidia | nvidia-drm) return 0 ;;
	esac
	return "$STATUS_FALSE"
}

# same_driver: whether two driver words name the same driver (the NVIDIA one is named "nvidia" or
# "nvidia-drm", and one name may carry a suffix the other does not: "i915" and "i915kms")
same_driver() { # DRIVER-A DRIVER-B
	[ -n "$1" ] && [ -n "$2" ] || return "$STATUS_FALSE"
	[ "$1" != "$2" ] || return 0
	if is_nvidia "$1" && is_nvidia "$2"; then return 0; fi
	# one of them names NVIDIA and the other does not: that is a conflict
	if is_nvidia "$1" || is_nvidia "$2"; then return "$STATUS_FALSE"; fi
	# one name may carry a suffix the other does not ("i915" and "i915kms")
	case $1 in
	"$2"*) return 0 ;;
	esac
	case $2 in
	"$1"*) return 0 ;;
	esac
	return "$STATUS_FALSE"
}

# the devices the kernel names: the kernel numbers them from 0, and there are at most DEVICES_MAX.
# The mapping of the device number to the card number is only the one of the cards of the directory
# when every device the kernel names is a card of it, and every card has its device named.
devices_match=1
_i=0
while [ "$_i" -lt "$DEVICES_MAX" ]; do
	if [ -n "$(kernel_driver "$_i")" ]; then
		[ -c "$dir/card$_i" ] || devices_match=0
	fi
	_i=$((_i + 1))
done

drm_info_here=0
command -v drm_info > /dev/null 2>&1 && drm_info_here=1
kernel_nvidia=
kernel_nvidia_cards=		# the cards the kernel names nvidia-drm
drm_nvidia=
kernel_named=0		# the cards the kernel named
drm_named=0		# the cards drm_info(1) named
disagree=0
for n in $nodes; do
	number=${n##*/card}
	_d=$(drm_info_driver "$n")
	_k=$(kernel_driver "$number")
	if [ -n "$_d" ]; then
		drm_named=$((drm_named + 1))
		if is_nvidia "$_d"; then
			[ -n "$drm_nvidia" ] || drm_nvidia=$n
		fi
	fi
	if [ -n "$_k" ]; then
		kernel_named=$((kernel_named + 1))
		if is_nvidia "$_k"; then
			kernel_nvidia_cards="$kernel_nvidia_cards $n"
			[ -n "$kernel_nvidia" ] || kernel_nvidia=$n
		fi
	fi
	if [ -n "$_d" ] && [ -n "$_k" ] && ! same_driver "$_d" "$_k"; then
		disagree=1
	fi
done
if [ -n "$drm_nvidia" ]; then
	case " $kernel_nvidia_cards " in
	*" $drm_nvidia "*) ;;
	*) disagree=1 ;;
	esac
fi
if [ "$disagree" = 1 ]; then
	# the two sources do not agree about the NVIDIA card: the number of the device is not the
	# number of the card on this host, and drm_info(1) decides
	if [ -n "$drm_nvidia" ]; then
		echo "$drm_nvidia"
		exit 0
	fi
	echo "find-drm-node.sh: no node of $dir is driven by nvidia-drm: drm_info names no NVIDIA card, is it loaded? (pass -d to name a node)" >&2
	exit "$EXIT_NONE"
fi
if [ -n "$kernel_nvidia" ] && [ "$devices_match" -eq 1 ] && [ "$kernel_named" -eq "$count" ]; then
	# the kernel named the device of every card, and no other device, so its numbering is the
	# numbering of the cards, and it is believed
	echo "$kernel_nvidia"
	exit 0
fi
if [ -n "$drm_nvidia" ]; then
	echo "$drm_nvidia"
	exit 0
fi
if [ "$kernel_named" -eq "$count" ] && [ "$devices_match" -eq 1 ]; then
	# the kernel named every card and every device, and none of them is the NVIDIA one
	echo "find-drm-node.sh: no card of $dir is driven by nvidia-drm: the kernel names no NVIDIA card, is the module loaded? (pass -d to name a node)" >&2
	exit "$EXIT_NONE"
fi
if [ "$drm_named" -gt 0 ]; then
	# drm_info(1) named the driver of a card, and none of them is the NVIDIA one
	echo "find-drm-node.sh: no node of $dir is driven by nvidia-drm: drm_info names no NVIDIA card, is it loaded? (pass -d to name a node)" >&2
	exit "$EXIT_NONE"
fi
if [ "$drm_info_here" = 1 ]; then
	# drm_info(1) is there and named no driver: it cannot tell, and it is not guessed
	echo "find-drm-node.sh: no node of $dir is driven by nvidia-drm: drm_info cannot tell which card is NVIDIA, pass -d to name a node" >&2
	exit "$EXIT_NONE"
fi
if [ "$kernel_named" -gt 0 ]; then
	# the kernel named the card, and it is not the NVIDIA one: it is not guessed
	echo "find-drm-node.sh: no card of $dir is driven by nvidia-drm: the kernel names the card as another driver, pass -d to name a node" >&2
	exit "$EXIT_NONE"
fi
if [ "$count" -eq 1 ]; then
	echo "${nodes# }"
	exit 0
fi
echo "find-drm-node.sh: $count cards in $dir and no way to tell which is NVIDIA: pass -d NODE" >&2
exit "$EXIT_NONE"
