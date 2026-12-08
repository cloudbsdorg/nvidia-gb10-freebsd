#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 13 of 13: install layout
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- install layout -------------------------------------------------------------
D=$W/dest
U=$(id -un); G=$(id -gn)
OWN="LIBOWN=$U LIBGRP=$G SHLIBOWN=$U SHLIBGRP=$G SHAREOWN=$U SHAREGRP=$G MANOWN=$U MANGRP=$G BINOWN=$U BINGRP=$G INCOWN=$U INCGRP=$G FILESOWN=$U FILESGRP=$G DIROWN=$U DIRGRP=$G"
mkdir -p "$D/usr/include/nvrm" "$D/usr/lib" "$D/usr/sbin" "$D/usr/share/nvrm/schema" "$D/usr/share/man/man3" "$D/usr/share/man/man7" "$D/usr/share/man/man8"
(cd "$L" && MAKEOBJDIR=$O/shipped make install DESTDIR=$D $OWN >"$W/inst1.log" 2>&1)
rc=$?
expect_rc "libnvrm installs" $rc 0
(cd "$L/nvrm-info" && MAKEOBJDIR=$O/info LIBNVRM_OBJ=$O/shipped make install DESTDIR=$D $OWN >"$W/inst2.log" 2>&1)
rc=$?
expect_rc "nvrm-info installs" $rc 0
for f in usr/lib/libnvrm.so.1 usr/lib/libnvrm.a usr/sbin/nvrm-info usr/include/nvrm/nvrm.h usr/include/nvrm/nvrm_info.h usr/include/nvrm/nvrm_device.h usr/include/nvrm/nvrm_mem.h usr/include/nvrm/nvrm_fields.h usr/include/nvrm/nvrm_version.h usr/include/nvrm/nvrm_chan.h usr/include/nvrm/nvrm_compute.h usr/include/nvrm/nvrm_sem.h usr/include/nvrm/nvrm_event.h usr/share/nvrm/schema/nvrm-info-2.schema.json usr/share/nvrm/schema/nvrm-info-1.schema.json usr/share/man/man3/nvrm.3.gz usr/share/man/man3/nvrm_chan.3.gz usr/share/man/man3/nvrm_compute.3.gz usr/share/man/man3/nvrm_sem.3.gz usr/share/man/man3/nvrm_event.3.gz usr/share/man/man7/nvrm.7.gz usr/share/man/man8/nvrm-info.8.gz; do
	[ -f "$D/$f" ]; rc=$?
	expect_rc "installed: $f" $rc 0
done
cmp -s "$D/usr/share/nvrm/schema/nvrm-info-2.schema.json" "$SCHEMA"; rc=$?
expect_rc "installed schema is the checked-in schema" $rc 0

printf '\nlibnvrm_test: %d ok, %d FAILED\n' "$PASS" "$FAIL"
exit $FAIL
