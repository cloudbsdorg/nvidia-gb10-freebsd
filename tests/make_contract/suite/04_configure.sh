#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_contract_test.sh, part 4 of 6: configure
# Sourced by make_contract_test.sh; not a program of its own.
#

# (m) configure into a DESTDIR: refused without YES, applied with it (an
# existing rc.conf is backed up), "nothing to configure" the second time,
# and deinstall puts both files back exactly and removes the backup
D3=$S/dest3
mkdir -p "$D3/boot" "$D3/etc" "$D3/var/db"
printf 'hostname="h"\n' > "$D3/etc/rc.conf"
cp "$D3/etc/rc.conf" "$S/rc.conf.orig"
snap "$D3" > "$S/m.before"
(MK_WORK=$W MK_DESTDIR=$D3 mk configure < /dev/null) > "$S/m0.out" 2>&1
[ $? != 0 ] && cmp -s "$D3/etc/rc.conf" "$S/rc.conf.orig" && [ ! -e "$D3/boot/loader.conf" ] \
    && ok "configure without YES and without a terminal is refused" || bad "configure without YES"
MK_WORK=$W MK_DESTDIR=$D3 MK_YES=1 mk configure > "$S/m1.out" 2>&1 < /dev/null
if [ $? = 0 ] && grep -q '^nvidia_gb10_autoload="YES"' "$D3/etc/rc.conf" && grep -q '^hostname="h"' "$D3/etc/rc.conf" \
    && grep -q '^hw.nvidia.registry.EnableGpuFirmware="1"' "$D3/boot/loader.conf" \
    && ls "$D3"/etc/rc.conf.bak-* > /dev/null 2>&1 && grep -q '^proposed: ' "$S/m1.out"; then
	ok "configure YES=1 shows, backs up and applies"
else
	bad "configure YES=1: $(tail -n 3 "$S/m1.out")"
fi
MK_WORK=$W MK_DESTDIR=$D3 MK_YES=1 mk configure > "$S/m2.out" 2>&1 < /dev/null
grep -q 'nothing to configure' "$S/m2.out" && ok "configure twice: nothing to configure" || bad "configure twice: $(tail -n 2 "$S/m2.out")"
MK_WORK=$W MK_DESTDIR=$D3 MK_YES=1 mk deinstall > "$S/m3.out" 2>&1 < /dev/null
rc=$?
snap "$D3" > "$S/m.after"
if [ "$rc" = 0 ] && cmp -s "$S/m.before" "$S/m.after" && cmp -s "$D3/etc/rc.conf" "$S/rc.conf.orig"; then
	ok "deinstall takes out what configure set, restores rc.conf, removes the backup"
else
	bad "unconfigure: $(diff "$S/m.before" "$S/m.after" | head -4) $(tail -n 2 "$S/m3.out")"
fi

# (w) the configured file is unchanged but its backup has been removed:
# deinstall must still undo the key instead of skipping the record
D8=$S/dest8
mkdir -p "$D8/boot" "$D8/etc" "$D8/var/db"
printf 'hostname="h"\n' > "$D8/etc/rc.conf"
MK_WORK=$W MK_DESTDIR=$D8 MK_YES=1 mk configure > "$S/w1.out" 2>&1 < /dev/null
rc1=$?
rm -f "$D8"/etc/rc.conf.bak-*
MK_WORK=$W MK_DESTDIR=$D8 MK_YES=1 mk deinstall > "$S/w2.out" 2>&1 < /dev/null
rc2=$?
if [ "$rc1" = 0 ] && [ "$rc2" = 0 ] && ! grep -q '^nvidia_gb10_autoload=' "$D8/etc/rc.conf" \
    && grep -q '^hostname="h"' "$D8/etc/rc.conf" && grep -q 'backup .* missing' "$S/w2.out"; then
	ok "unconfigure undoes a key when the unchanged file's backup is missing"
else
	bad "(w) missing backup (rc $rc1 $rc2): $(tail -n 3 "$S/w2.out")"
fi

# (n) a path planted in the stage is refused, and nothing is written
D4=$S/dest4
mkdir -p "$D4"
plant_packaged_drm "$D4"
cp -Rp "$W/stage" "$S/stage-evil"
mkdir -p "$S/stage-evil/etc/rc.d"
printf '#!/bin/sh\n' > "$S/stage-evil/etc/rc.d/evil"
snap "$D4" > "$S/n.before"
mk _install-stage "$S/stage-evil" "$D4" /usr/local > "$S/n.out" 2>&1
rc=$?
rm -rf "$D4/var/db/nvidia-gb10-freebsd/.install."* 2>/dev/null
if [ "$rc" != 0 ] && [ ! -e "$D4/etc/rc.d/evil" ] && grep -q 'refusing staged path /etc/rc.d/evil' "$S/n.out" \
    && [ ! -e "$D4/boot/modules/nvidia.ko" ]; then
	ok "a path planted in the stage is refused before anything is copied"
else
	bad "planted stage path (rc $rc): $(tail -n 2 "$S/n.out")"
fi

# (o) preflight and configure resolve paths only: no WORK is created
MK_WORK=$S/nowork mk preflight > /dev/null 2>&1
[ ! -e "$S/nowork" ] && ok "preflight creates no WORK" || bad "preflight created $S/nowork"

# (p) a WORK writable by group or other is refused and left alone
mkdir -m 775 "$S/gw"
MK_WORK=$S/gw MK_DESTDIR=$D4 MK_YES=1 mk install > "$S/p.out" 2>&1 < /dev/null
rc=$?
[ "$rc" != 0 ] && [ "$(stat -f '%Lp' "$S/gw")" = 775 ] && grep -q 'writable by group or other' "$S/p.out" \
    && ok "a group-writable WORK is refused and keeps its mode" || bad "group-writable WORK (rc $rc): $(tail -n 1 "$S/p.out")"

