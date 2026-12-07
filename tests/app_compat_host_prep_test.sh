#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_host_prep_test.sh - the host preparation of the application compatibility run
# (Track #2375): the NVIDIA DRM node the rows run on.  Fake programs and fake files only: no
# module, no root, no display, no real DRM node.
#   (a) find-drm-node.sh: the card the kernel names nvidia-drm (a fake hw.dri sysctl): one card,
#       two cards with the NVIDIA one second, no NVIDIA card, another spelling of the driver name,
#       a card whose number is not zero
#   (b) find-drm-node.sh: what the step does when the kernel cannot tell: the drm_info fallback, a
#       plain file that is not a DRM node, no card at all, a name that is not a number, a drm_info
#       that cannot tell, and the case where the two sources disagree
# Run: sh tests/app_compat_host_prep_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KIT=$REPO/tests/app-compat

[ "$(id -u)" -ne 0 ] || { echo "app_compat_host_prep_test.sh: run as a normal user" >&2; exit 99; }
base=${TMPDIR:-$REPO/tmp}
mkdir -p "$base" || exit 99
W=$(mktemp -d "$base/app-compat-host-prep.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT TERM

# the tally is a file: the helpers may run in a subshell
TALLY=$W/tally
: > "$TALLY"
ok() { echo ok >> "$TALLY"; printf 'ok   %s\n' "$1"; }
bad() { echo bad >> "$TALLY"; printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }
expect_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2" 2> /dev/null; then ok "$1"; else bad "$1 (no line of $2 matches: $3)"; fi
}
expect_not_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2" 2> /dev/null; then bad "$1 (a line of $2 matches: $3)"; else ok "$1"; fi
}
# expect_out NAME FILE TEXT: the file holds exactly that text
expect_out() { # NAME FILE TEXT
	if [ "$(cat "$2")" = "$3" ]; then ok "$1"; else bad "$1 (got '$(cat "$2")', want '$3')"; fi
}

# ---- the fakes ------------------------------------------------------------------------------------
mkdir -p "$W/bin" "$W/bin-f" "$W/bin-d" "$W/bin-w" "$W/bin-n" "$W/bin-s" "$W/bin-i" "$W/bin-v" "$W/bin-x" "$W/bin-p" "$W/bin-t" "$W/bin-y" "$W/bin-u" "$W/bin-c" "$W/bin-q" "$W/bin-m" "$W/bin-e" "$W/bin-g"
# the fake kernel: it names the DRM devices of the fixture and nothing else, and it leaves a trace
# of every name it was asked for
cat > "$W/bin/sysctl" <<'EOF'
#!/bin/sh
# the fake sysctl: it knows the DRM devices of the fixture (hw.dri.N.name) and nothing else
echo "$2" >> "$FK_SYSCTL_LOG"
case $2 in
hw.dri.0.name) [ -n "$FK_DRI0" ] || exit 1; echo "$FK_DRI0" ;;
hw.dri.1.name) [ -n "$FK_DRI1" ] || exit 1; echo "$FK_DRI1" ;;
hw.dri.2.name) [ -n "$FK_DRI2" ] || exit 1; echo "$FK_DRI2" ;;
*) exit 1 ;;
esac
EOF
# the drm_info that cannot tell: it leaves a trace of every node it was asked about, and names no
# driver
cat > "$W/bin-f/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that cannot tell: it leaves a trace and names no driver
echo "$1" >> "$FK_DRM_INFO_LOG"
exit 1
EOF
# the drm_info that can tell: it leaves a trace and names the driver of a card
cat > "$W/bin-d/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that can tell: it leaves a trace and names the driver of a card
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card1) echo "DRM driver: nvidia-drm" ;;
*) echo "DRM driver: i915" ;;
esac
EOF
# the drm_info that warns before it names the driver
cat > "$W/bin-w/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that warns before it names the driver
echo "$1" >> "$FK_DRM_INFO_LOG"
echo "WARNING: cannot query driver for $1"
case $1 in
*card1) echo "DRM driver: nvidia-drm" ;;
*) echo "DRM driver: i915" ;;
esac
EOF
# the drm_info that warns with a colon and then names the driver
cat > "$W/bin-v/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that warns with a colon and then names the driver
echo "$1" >> "$FK_DRM_INFO_LOG"
echo "Warning: cannot query driver version: ENOTSUP"
case $1 in
*card1) echo "Driver: nvidia-drm (NVIDIA DRM driver) version 0.0.0" ;;
*) echo "Driver: i915 (Intel Graphics) version 1.6.0" ;;
esac
EOF
# the drm_info whose only line is a warning with a colon
cat > "$W/bin-x/drm_info" <<'EOF'
#!/bin/sh
# the drm_info whose only line is a warning with a colon: it names no driver
echo "$1" >> "$FK_DRM_INFO_LOG"
echo "Warning: cannot query driver version: ENOTSUP"
exit 1
EOF
# the drm_info that fails with a sentence: the word driver in it is not a label
cat > "$W/bin-p/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that fails with a sentence: the word driver in it is not a label
echo "$1" >> "$FK_DRM_INFO_LOG"
echo "Failed to query driver: Permission denied"
exit 1
EOF
# the drm_info that draws a tree before the label
cat > "$W/bin-t/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that draws a tree before the label
echo "$1" >> "$FK_DRM_INFO_LOG"
echo "Node: $1"
case $1 in
*card1) printf '\342\224\224\342\224\200Driver: nvidia-drm (NVIDIA DRM driver) version 0.0.0\n' ;;
*) printf '\342\224\224\342\224\200Driver: i915 (Intel Graphics) version 1.6.0\n' ;;
esac
EOF
# the drm_info whose driver line holds a second colon
cat > "$W/bin-y/drm_info" <<'EOF'
#!/bin/sh
# the drm_info whose driver line holds a second colon
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card1) echo "Driver: nvidia-drm (NVIDIA DRM driver: rev 1)" ;;
*) echo "Driver: i915 (Intel Graphics) version 1.6.0" ;;
esac
EOF
# the drm_info that names the driver in capitals, and the one whose label has no colon
cat > "$W/bin-u/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that names the driver in capitals
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card1) echo "Driver: NVIDIA-DRM" ;;
*) echo "Driver: I915" ;;
esac
EOF
cat > "$W/bin-c/drm_info" <<'EOF'
#!/bin/sh
# the drm_info whose label has no colon
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card1) echo "DRM Driver nvidia-drm" ;;
*) echo "DRM Driver i915" ;;
esac
EOF
# the drm_info that fails and prints a label anyway: a failed query names no driver
cat > "$W/bin-q/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that fails and prints a label anyway: a failed query names no driver
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card1) echo "Failed driver: nvidia-drm" ;;
*) echo "Failed driver: i915" ;;
esac
exit 1
EOF
# the drm_info that names another driver for one card and says nothing about the other
cat > "$W/bin-m/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that names another driver for one card and says nothing about the other
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card0) echo "Driver: amdgpu" ;;
*) exit 1 ;;
esac
EOF
# the drm_info that names the Intel driver for one card and says nothing about the other
cat > "$W/bin-e/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that names the Intel driver for one card and says nothing about the other
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card0) echo "Driver: i915" ;;
*) exit 1 ;;
esac
EOF
# the drm_info that names a driver that only begins with nvidia
cat > "$W/bin-g/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that names a driver that only begins with nvidia
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card0) echo "Driver: nvidiafoo" ;;
*) exit 1 ;;
esac
EOF
# the drm_info that only warns: it names no driver at all
cat > "$W/bin-n/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that only warns: it names no driver at all
echo "$1" >> "$FK_DRM_INFO_LOG"
echo "WARNING: NVIDIA driver query failed"
exit 1
EOF
# the drm_info that is silent about one card and names the other
cat > "$W/bin-s/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that is silent about one card and names the driver of the other
echo "$1" >> "$FK_DRM_INFO_LOG"
case $1 in
*card1) echo "DRM driver: nvidia-drm" ;;
*) exit 1 ;;
esac
EOF
# the drm_info that names another driver for every card
cat > "$W/bin-i/drm_info" <<'EOF'
#!/bin/sh
# the drm_info that names another driver for every card
echo "$1" >> "$FK_DRM_INFO_LOG"
echo "DRM driver: i915"
EOF
chmod 755 "$W/bin/sysctl" "$W/bin-f/drm_info" "$W/bin-d/drm_info" "$W/bin-w/drm_info" \
	"$W/bin-n/drm_info" "$W/bin-s/drm_info" "$W/bin-i/drm_info" "$W/bin-v/drm_info" \
	"$W/bin-x/drm_info" "$W/bin-p/drm_info" "$W/bin-t/drm_info" "$W/bin-y/drm_info" "$W/bin-u/drm_info" "$W/bin-c/drm_info" "$W/bin-q/drm_info" "$W/bin-m/drm_info" "$W/bin-e/drm_info" "$W/bin-g/drm_info"
# a PATH of its own: the fake kernel, the shell and the tools it needs, and no drm_info at all (a
# host that has one must not change what the step does)
mkdir -p "$W/iso"
cp "$W/bin/sysctl" "$W/iso/sysctl"
for _u in awk grep sed tr sh; do ln -sf "$(command -v "$_u")" "$W/iso/$_u"; done
FK_SYSCTL_LOG=$W/sysctl.log
FK_DRM_INFO_LOG=$W/drm_info.log
: > "$FK_SYSCTL_LOG"
: > "$FK_DRM_INFO_LOG"
export FK_SYSCTL_LOG FK_DRM_INFO_LOG

# the DRM nodes of the fixture: a card node is a device node, so it is a symlink to one
DRI=$W/dri
mkdir -p "$DRI"
ln -sf /dev/null "$DRI/card0"

# ---- (a) the card the kernel names ----------------------------------------------------------------
# one card, and the kernel says it is the NVIDIA one
FK_DRI0="nvidia-drm 0xa8" APPC_DRI_DIR=$DRI PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/a1.out" 2> "$W/a1.err"
expect_rc "a: with one card the kernel names it nvidia-drm" $? 0
expect_out "a: and the step prints that card" "$W/a1.out" "$DRI/card0"
expect_in "a: and the kernel was asked which card it is" "$FK_SYSCTL_LOG" '^hw\.dri\.0\.name$'
expect_in "a: and drm_info was asked about it too, to check the kernel" "$FK_DRM_INFO_LOG" 'card0'
# one card, and the kernel says it is not the NVIDIA one: the step must not print it
: > "$FK_SYSCTL_LOG"
FK_DRI0="i915 0xa7" APPC_DRI_DIR=$DRI PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/a2.out" 2> "$W/a2.err"
RC=$?
expect_rc "a: with one card the kernel names it another driver the step exits 1" "$RC" 1
expect_in "a: and says which card it wants" "$W/a2.err" 'the kernel names no NVIDIA card'
if [ -s "$W/a2.out" ]; then bad "a: and prints no card"; else ok "a: and prints no card"; fi
# two cards, and the NVIDIA one is the second
ln -sf /dev/null "$DRI/card1"
: > "$FK_SYSCTL_LOG"
FK_DRI0="i915 0xa7" FK_DRI1="nvidia-drm 0xa8" APPC_DRI_DIR=$DRI PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/a3.out" 2> "$W/a3.err"
expect_rc "a: with two cards the kernel names the NVIDIA one" $? 0
expect_out "a: and the step prints the second card, not the first" "$W/a3.out" "$DRI/card1"
# two cards, and the kernel names no NVIDIA one
FK_DRI0="i915 0xa7" FK_DRI1="i915 0xa6" APPC_DRI_DIR=$DRI PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/a4.out" 2> "$W/a4.err"
expect_rc "a: with no NVIDIA card the step exits 1" $? 1
expect_in "a: and says which card it wants" "$W/a4.err" 'the kernel names no NVIDIA card'
# the kernel names the driver in another spelling
FK_DRI0="NVIDIA-DRM 0xa8" FK_DRI1="i915 0xa6" APPC_DRI_DIR=$DRI PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/a5.out" 2> "$W/a5.err"
expect_rc "a: with the driver named in another spelling the step finds it" $? 0
expect_out "a: and prints that card" "$W/a5.out" "$DRI/card0"
# a card whose number is not zero: the kernel is asked about that number, and about the other card
DRI2=$W/dri2
mkdir -p "$DRI2"
ln -sf /dev/null "$DRI2/card1"
ln -sf /dev/null "$DRI2/card2"
: > "$FK_SYSCTL_LOG"
FK_DRI0= FK_DRI1="nvidia-drm 0xa8" FK_DRI2="i915 0xa7" APPC_DRI_DIR=$DRI2 PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/a6.out" 2> "$W/a6.err"
expect_rc "a: with a card whose number is not zero the step finds it" $? 0
expect_out "a: and prints that card, not card0" "$W/a6.out" "$DRI2/card1"

# the kernel names a driver whose name begins with nvidia: it is not the NVIDIA one
DRI9=$W/dri9
mkdir -p "$DRI9"
ln -sf /dev/null "$DRI9/card0"
FK_DRI0="nvidiafoo 0xa8" FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI9 PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/a7.out" 2> "$W/a7.err"
expect_rc "a: with a driver whose name begins with nvidia the step exits 1" $? 1
if [ -s "$W/a7.out" ]; then bad "a: and prints no card"; else ok "a: and prints no card"; fi

# ---- (b) what the step does when the kernel cannot tell --------------------------------------------
# a plain file is not a DRM node: the step says so and prints nothing
DRI3=$W/dri3
mkdir -p "$DRI3"
: > "$DRI3/card0"
FK_DRI0= APPC_DRI_DIR=$DRI3 PATH=$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b1.out" 2> "$W/b1.err"
expect_rc "b: with only a plain file the step exits 1" $? 1
expect_in "b: and says it is not a device node" "$W/b1.err" 'not a device node'
if [ -s "$W/b1.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# no card at all
DRI4=$W/dri4
mkdir -p "$DRI4"
FK_DRI0= APPC_DRI_DIR=$DRI4 PATH=$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b2.out" 2> "$W/b2.err"
expect_rc "b: with no card the step exits 1" $? 1
expect_in "b: and says there is none" "$W/b2.err" 'no DRM node'
# a plain file beside a device node: the device node is the card, and the plain file is not asked
# about
DRI5=$W/dri5
mkdir -p "$DRI5"
: > "$DRI5/card0"
ln -sf /dev/null "$DRI5/card1"
: > "$FK_SYSCTL_LOG"
: > "$FK_DRM_INFO_LOG"
FK_DRI0= FK_DRI1= APPC_DRI_DIR=$DRI5 PATH=$W/iso \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b3.out" 2> "$W/b3.err"
expect_rc "b: with one device node and no source to tell the step prints it" $? 0
expect_out "b: and prints the device node, not the plain file" "$W/b3.out" "$DRI5/card1"
# the same, with a drm_info that cannot tell: the step refuses, and does not ask about the file
: > "$FK_SYSCTL_LOG"
: > "$FK_DRM_INFO_LOG"
FK_DRI0= FK_DRI1= APPC_DRI_DIR=$DRI5 PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b4.out" 2> "$W/b4.err"
expect_rc "b: with a drm_info that cannot tell the step exits 1" $? 1
expect_not_in "b: and drm_info was not asked about the plain file" "$FK_DRM_INFO_LOG" 'card0'
# drm_info(1) names the NVIDIA card
: > "$FK_DRM_INFO_LOG"
FK_DRI0= FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/bin-d:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b5.out" 2> "$W/b5.err"
expect_rc "b: with drm_info to tell the step uses it" $? 0
expect_out "b: and prints the card drm_info names" "$W/b5.out" "$DRI/card1"
expect_in "b: and drm_info was asked about it" "$FK_DRM_INFO_LOG" 'card1'
# drm_info(1) warns before it names the driver
: > "$FK_DRM_INFO_LOG"
FK_DRI0= FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/bin-w:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6.out" 2> "$W/b6.err"
expect_rc "b: with a drm_info that warns before it names the driver the step finds it" $? 0
expect_out "b: and prints the card drm_info names" "$W/b6.out" "$DRI/card1"
# drm_info(1) warns with a colon and then names the driver
FK_DRI0= FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/bin-v:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6b.out" 2> "$W/b6b.err"
expect_rc "b: with a drm_info that warns with a colon the step finds the card" $? 0
expect_out "b: and prints the card drm_info names" "$W/b6b.out" "$DRI/card1"
# a drm_info whose only line is a warning: it names no driver
FK_DRI0= FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/bin-x:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6c.out" 2> "$W/b6c.err"
expect_rc "b: with a drm_info that only warns the step exits 1" $? 1
if [ -s "$W/b6c.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# a drm_info that fails with a sentence: the word driver in it is not a label, and the kernel's
# answer stands
DRI8=$W/dri8
mkdir -p "$DRI8"
ln -sf /dev/null "$DRI8/card0"
FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI8 PATH=$W/bin:$W/bin-p:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6d.out" 2> "$W/b6d.err"
expect_rc "b: with a drm_info that fails with a sentence the kernel's answer stands" $? 0
expect_out "b: and the step prints the card the kernel names" "$W/b6d.out" "$DRI8/card0"
# the kernel names the only card as another driver, and names another device: the step refuses
FK_DRI0="i915 0xa7" FK_DRI1="nvidia-drm 0xa8" FK_DRI2= APPC_DRI_DIR=$DRI8 PATH=$W/iso \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6e.out" 2> "$W/b6e.err"
expect_rc "b: with the kernel naming the only card as another driver the step exits 1" $? 1
if [ -s "$W/b6e.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# a drm_info that draws a tree before the label: the label is still a label
FK_DRI0= FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI PATH=$W/bin-t:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6f.out" 2> "$W/b6f.err"
expect_rc "b: with a drm_info that draws a tree before the label the step finds the card" $? 0
expect_out "b: and prints the card drm_info names" "$W/b6f.out" "$DRI/card1"
# a drm_info whose driver line holds a second colon: the driver is the word after the first one
FK_DRI0= FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI PATH=$W/bin-y:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6h.out" 2> "$W/b6h.err"
expect_rc "b: with a drm_info whose driver line holds a second colon the step finds the card" $? 0
expect_out "b: and prints the card drm_info names" "$W/b6h.out" "$DRI/card1"
# a drm_info that names the driver in capitals: the name is the driver
FK_DRI0= FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI PATH=$W/bin-u:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6i.out" 2> "$W/b6i.err"
expect_rc "b: with a drm_info that names the driver in capitals the step finds the card" $? 0
expect_out "b: and prints the card drm_info names" "$W/b6i.out" "$DRI/card1"
# a drm_info whose label has no colon
FK_DRI0= FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI PATH=$W/bin-c:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6j.out" 2> "$W/b6j.err"
expect_rc "b: with a drm_info whose label has no colon the step finds the card" $? 0
expect_out "b: and prints the card drm_info names" "$W/b6j.out" "$DRI/card1"
# a drm_info that fails and prints a label anyway: a failed query names no driver
FK_DRI0= FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI PATH=$W/bin-q:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6k.out" 2> "$W/b6k.err"
expect_rc "b: with a drm_info that failed the step exits 1" $? 1
if [ -s "$W/b6k.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# the two sources name different drivers for the same card: drm_info decides, and it names no
# NVIDIA card, so the step refuses
FK_DRI0="i915 0xa7" FK_DRI1="nvidia-drm 0xa8" APPC_DRI_DIR=$DRI PATH=$W/bin-m:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6l.out" 2> "$W/b6l.err"
expect_rc "b: with the two sources naming different drivers for a card the step exits 1" $? 1
if [ -s "$W/b6l.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# the two sources name the same card with a suffix the other does not: that is not a conflict
FK_DRI0="i915kms 0xa7" FK_DRI1="nvidia-drm 0xa8" APPC_DRI_DIR=$DRI PATH=$W/bin-e:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6m.out" 2> "$W/b6m.err"
expect_rc "b: with the two sources naming a card with a suffix the step exits 0" $? 0
expect_out "b: and prints the card the kernel names" "$W/b6m.out" "$DRI/card1"
# the two sources name a driver that only begins with nvidia and the NVIDIA one: that is a conflict
FK_DRI0="nvidia-drm 0xa8" FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/bin-g:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6n.out" 2> "$W/b6n.err"
expect_rc "b: with the two sources naming nvidia and nvidiafoo the step exits 1" $? 1
if [ -s "$W/b6n.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# the kernel names devices that are not the cards of the directory: the step does not print a card
FK_DRI0="i915 0xa7" FK_DRI1="nvidia-drm 0xa8" FK_DRI2= APPC_DRI_DIR=$DRI2 PATH=$W/iso \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b6g.out" 2> "$W/b6g.err"
expect_rc "b: with the kernel naming devices that are not the cards the step exits 1" $? 1
if [ -s "$W/b6g.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# the kernel names one card and not the other: drm_info decides
FK_DRI0="i915 0xa7" FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/bin-d:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b7.out" 2> "$W/b7.err"
expect_rc "b: with one card the kernel does not name drm_info decides" $? 0
expect_out "b: and prints the card drm_info names" "$W/b7.out" "$DRI/card1"
# the kernel names no card: drm_info decides
FK_DRI0= FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/bin-d:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b8.out" 2> "$W/b8.err"
expect_rc "b: with no sysctl the step falls back to drm_info" $? 0
expect_out "b: and prints the card drm_info names" "$W/b8.out" "$DRI/card1"
# a name that is not a number: the kernel cannot answer, drm_info decides
DRI6=$W/dri6
mkdir -p "$DRI6"
ln -sf /dev/null "$DRI6/cardX"
: > "$FK_DRM_INFO_LOG"
FK_DRI0= FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI6 PATH=$W/bin-d:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b9.out" 2> "$W/b9.err"
expect_rc "b: with a card whose name is not a number the step exits 1" $? 1
expect_in "b: and says which card it wants" "$W/b9.err" 'drm_info names no NVIDIA card'
expect_in "b: and drm_info was asked about it" "$FK_DRM_INFO_LOG" 'cardX'
# drm_info(1) is there and cannot tell: the step does not guess
DRI7=$W/dri7
mkdir -p "$DRI7"
ln -sf /dev/null "$DRI7/card0"
FK_DRI0= FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI7 PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b10.out" 2> "$W/b10.err"
expect_rc "b: with a drm_info that cannot tell the step exits 1" $? 1
expect_in "b: and says it cannot tell" "$W/b10.err" 'drm_info cannot tell which card is NVIDIA'
if [ -s "$W/b10.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# a drm_info that only warns: the word NVIDIA in the warning is not the driver of the card
FK_DRI0= FK_DRI1= FK_DRI2= APPC_DRI_DIR=$DRI7 PATH=$W/bin:$W/bin-n:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b10b.out" 2> "$W/b10b.err"
expect_rc "b: with a drm_info that only warns the step exits 1" $? 1
if [ -s "$W/b10b.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# the kernel names only one of the two cards: the step cannot tell, and says so
FK_DRI0="i915 0xa7" FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/bin:$W/bin-f:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b11.out" 2> "$W/b11.err"
expect_rc "b: with the kernel naming one card of two the step exits 1" $? 1
expect_not_in "b: and does not say the kernel names no NVIDIA card" "$W/b11.err" 'the kernel names no NVIDIA card'
expect_in "b: and says to pass -d" "$W/b11.err" 'pass -d'
# more than one card and no source to tell: the step says to pass -d
FK_DRI0= FK_DRI1= APPC_DRI_DIR=$DRI PATH=$W/iso \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b12.out" 2> "$W/b12.err"
expect_rc "b: with two cards and no source to tell the step exits 1" $? 1
expect_in "b: and says to pass -d" "$W/b12.err" 'pass -d'
# the two sources name different drivers for the same node: drm_info decides, and it names no
# NVIDIA card, so the step refuses
: > "$FK_DRM_INFO_LOG"
FK_DRI0="nvidia-drm 0xa8" FK_DRI1="i915 0xa7" APPC_DRI_DIR=$DRI PATH=$W/bin-i:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b13.out" 2> "$W/b13.err"
expect_rc "b: with the two sources disagreeing about a card the step exits 1" $? 1
expect_in "b: and says which card it wants" "$W/b13.err" 'drm_info names no NVIDIA card'
if [ -s "$W/b13.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi
# the two sources name different cards as the NVIDIA one: drm_info decides
FK_DRI0="nvidia-drm 0xa8" FK_DRI1="i915 0xa7" APPC_DRI_DIR=$DRI PATH=$W/bin-s:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b14.out" 2> "$W/b14.err"
expect_rc "b: with the two sources naming different cards the step exits 0" $? 0
expect_out "b: and prints the card drm_info names" "$W/b14.out" "$DRI/card1"
# the kernel names both cards as NVIDIA and drm_info names one of them: the kernel's answer stands
FK_DRI0="nvidia-drm 0xa8" FK_DRI1="nvidia-drm 0xa9" APPC_DRI_DIR=$DRI PATH=$W/bin-s:$W/bin:$PATH \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b15.out" 2> "$W/b15.err"
expect_rc "b: with the kernel naming both cards the step exits 0" $? 0
expect_out "b: and prints the card the kernel names" "$W/b15.out" "$DRI/card0"

# the kernel names more devices than there are cards: the mapping is not the one of the cards, and
# the step does not print a card
FK_DRI0="nvidia-drm 0xa8" FK_DRI1="i915 0xa7" FK_DRI2="i915 0xa6" APPC_DRI_DIR=$DRI PATH=$W/iso \
    sh "$KIT/steps/find-drm-node.sh" > "$W/b15.out" 2> "$W/b15.err"
expect_rc "b: with the kernel naming more devices than cards the step exits 1" $? 1
if [ -s "$W/b15.out" ]; then bad "b: and prints no card"; else ok "b: and prints no card"; fi

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat host prep: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
