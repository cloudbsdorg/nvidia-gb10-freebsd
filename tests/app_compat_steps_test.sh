#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_steps_test.sh - the steps of tests/app-compat (Track #2375), with stub servers and tools: no module, no
# root, no display.  Case (g): with-xorg.sh, with-sway.sh, vt-return.sh and find-drm-node.sh as the runner calls them.
# Shared fixtures: tests/lib/app_compat_fakes.sh.  The runner itself is tests/app_compat_run_test.sh.
# Run: sh tests/app_compat_steps_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

# ---- (g) the steps -----------------------------------------------------------------------------------------
STUBS=$W/stubs
mkdir -p "$STUBS" "$W/out-g"
cat > "$STUBS/Xorg" <<'EOF'
#!/bin/sh
# a stub server: writes the display number to the descriptor it was given, then waits
echo 7 >&3
exec sleep 30
EOF
cat > "$STUBS/Xorg-dies" <<'EOF'
#!/bin/sh
echo "(EE) no screens found" >> "$APPC_XORG_LOG_DIR/Xorg.0.log"
exit 1
EOF
chmod 755 "$STUBS"/*
mkdir -p "$W/bin-x" "$W/bin-xd" "$W/run-g"
cp "$STUBS/Xorg" "$W/bin-x/Xorg"
cp "$STUBS/Xorg-dies" "$W/bin-xd/Xorg"
export APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX
sh "$KIT/steps/with-xorg.sh" > "$W/g1.out" 2>&1
expect_rc "g: with-xorg.sh without a command exits 2" $? 2
PATH=$W/bin-x:$PATH sh "$KIT/steps/with-xorg.sh" sh -c 'echo "display is $DISPLAY"; exit 5' > "$W/g2.out" 2>&1
expect_rc "g: with-xorg.sh passes the exit status of the command" $? 5
expect_in "g: it says the server is ready" "$W/g2.out" '^xorg-ready display=:7$'
expect_in "g: the command ran with DISPLAY set" "$W/g2.out" '^display is :7$'
cat > "$W/bin-x/Xorg" <<'EOF2'
#!/bin/sh
echo "$*" > "$FK_MARK"
echo 7 >&3
exec sleep 30
EOF2
chmod 755 "$W/bin-x/Xorg"
rm -f "$W/mark.log"
PATH=$W/bin-x:$PATH sh "$KIT/steps/with-xorg.sh" true > "$W/g2b.out" 2>&1
CONF=$(sed -n 's/.*-config \([^ ]*\).*/\1/p' "$W/mark.log")
if [ -n "$CONF" ] && grep -q 'Driver "nvidia"' "$CONF" && ! grep -qi 'BusID' "$CONF"; then
	ok "g: Xorg is given a config that names the nvidia driver and no PCI address"
else
	bad "g: the Xorg config is wrong or missing: '$CONF'"
fi
PATH=$W/bin-xd:$PATH sh "$KIT/steps/with-xorg.sh" true > "$W/g3.out" 2>&1
expect_rc "g: with-xorg.sh exits 1 when the server did not start" $? 1
expect_in "g: and prints the error of the log" "$W/g3.out" '\(EE\) no screens found'
# the setuid wrapper accepts only a -config path relative to the X server's search directories:
# the step passes the relative name the runner placed, and it reports the server's fatal message
mkdir -p "$W/bin-xs" "$W/etc/X11/app-compat"
printf 'Section "Device"\n' > "$W/etc/X11/app-compat/test.conf"
make_wrapper_xorg
rm -f "$W/xorg-conf" "$W/xorg-file"
FK_XORG_SETUID=1 FK_XORG_CONF=$W/xorg-conf FK_XORG_BASE=$W/etc/X11 FK_XORG_FILE=$W/xorg-file \
	APPC_XORG_CONF_REL=app-compat/test.conf APPC_XORG_CONFIG_BASE=$W/etc/X11 \
	PATH=$W/bin-xs:$PATH sh "$KIT/steps/with-xorg.sh" sh -c 'echo "display is $DISPLAY"; exit 6' > "$W/g2c.out" 2>&1
expect_rc "g: with-xorg.sh passes the relative config and the command's status" $? 6
expect_in "g: it says the server is ready" "$W/g2c.out" '^xorg-ready display=:7$'
expect_in "g: the command ran with DISPLAY set" "$W/g2c.out" '^display is :7$'
expect_in "g: Xorg was given the relative path" "$W/xorg-conf" '^app-compat/test.conf$'
expect_in "g: the relative config file was there" "$W/xorg-file" '^yes$'
rm -f "$W/xorg-conf"
FK_XORG_SETUID=1 FK_XORG_CONF=$W/xorg-conf FK_XORG_BASE=$W/etc/X11 FK_XORG_FILE=$W/xorg-file \
	PATH=$W/bin-xs:$PATH sh "$KIT/steps/with-xorg.sh" true > "$W/g3b.out" 2>&1
expect_rc "g: with-xorg.sh exits 1 when the setuid server refuses the absolute config" $? 1
expect_in "g: the fatal message is reported, not only the (EE) lines" "$W/g3b.out" 'With elevated privileges -config must specify a relative path'
if tail -n 1 "$W/g3b.out" | grep -q 'With elevated privileges'; then
	ok "g: the fatal message is the last line, so it is the detail of the harness error"
else
	bad "g: the fatal message is not the last line: $(tail -n 1 "$W/g3b.out")"
fi
if [ "$(grep -c 'With elevated privileges' "$W/g3b.out")" -eq 1 ] && ! grep -q '(EE)' "$W/g3b.out"; then
	ok "g: the fatal message is printed once, and the (EE) lines are not repeated"
else
	bad "g: the fatal message is repeated or an (EE) line is printed beside it"
fi
unset APPC_OUT XDG_RUNTIME_DIR APPC_DRM_NODE
# the DRM node of the NVIDIA card (the step finds it with the kernel's hw.dri sysctl and with
# drm_info(1)): its own cases are in app_compat_host_prep_test.sh

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat steps: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
