#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_contract_test.sh, part 3 of 6: manifest and deinstall
# Sourced by make_contract_test.sh; not a program of its own.
#

# (l) mutant: a wrong sha256 must be caught
sed '1,/ 444 [^ ]* [0-9a-f]/s/\( 444 [^ ]* \)[0-9a-f]*/\1deadbeef/' "$M" > "$S/mut.manifest"
[ -n "$(check_manifest "$S/mut.manifest" "$D")" ] && ok "mutant: wrong sha256 caught" || bad "mutant: wrong sha256 not caught"

# (e) reinstall over our own files
inst "$D" "$S/e.out" && ok "reinstall over the previous install" || bad "reinstall: $(tail -n 2 "$S/e.out")"

# (f) a foreign file is never replaced
D2=$S/dest2
mkdir -p "$D2/boot/modules"
plant_packaged_drm "$D2"
printf 'foreign\n' > "$D2/boot/modules/nvidia.ko"
inst "$D2" "$S/f.out"
rc=$?
if [ "$rc" != 0 ] && [ "$(cat "$D2/boot/modules/nvidia.ko")" = foreign ] && grep -q 'did not write it' "$S/f.out"; then
	ok "a file install did not write is not replaced"
else
	bad "foreign file (rc $rc)"
fi

# (g) a file changed since install is not replaced
cp "$D/usr/local/share/man/man4/nvidia.4" "$S/nvidia.4.orig"
chmod u+w "$D/usr/local/share/man/man4/nvidia.4"
printf 'changed\n' > "$D/usr/local/share/man/man4/nvidia.4"
inst "$D" "$S/g.out"
rc=$?
if [ "$rc" != 0 ] && [ "$(cat "$D/usr/local/share/man/man4/nvidia.4")" = changed ] && grep -q 'changed since' "$S/g.out"; then
	ok "a file changed since install is not replaced"
else
	bad "changed file on reinstall (rc $rc)"
fi

# (h) deinstall keeps the changed file and refuses a .. path
printf 'outside\n' > "$S/outside-file"
chmod u+w "$M"
printf '%s 444 %s %s\n' "/../../outside" "$me" "$(sha256 -q "$S/outside-file")" >> "$M"
deinst "$D" "$S/h.out"
rc=$?
# exit 1: a file was kept; it stays listed in the manifest
if [ "$rc" = 1 ] && [ "$(cat "$D/usr/local/share/man/man4/nvidia.4")" = changed ] && [ -f "$S/outside-file" ] \
    && grep -q 'kept .*nvidia.4' "$S/h.out" && grep -q 'refusing manifest path' "$S/h.out" \
    && grep -q '^/usr/local/share/man/man4/nvidia.4 ' "$M"; then
	ok "deinstall keeps a changed file, lists it, exits 1, and refuses a .. path"
else
	bad "deinstall changed/.. (rc $rc): $(tail -n 3 "$S/h.out")"
fi
# the user removes the changed file; a second deinstall finishes the job
rm -f "$D/usr/local/share/man/man4/nvidia.4"
deinst "$D" "$S/h2.out" || bad "second deinstall: $(tail -n 2 "$S/h2.out")"
snap "$D" > "$S/h.list"
cmp -s "$S/before.list" "$S/h.list" || bad "after (h): $(diff "$S/before.list" "$S/h.list" | head -5)"

# (i) interrupted install: lib/ read-only, then rerun, then deinstall
mkdir -p "$D/usr/local/lib"
snap "$D" > "$S/i.before"
chmod 555 "$D/usr/local/lib"
inst "$D" "$S/i1.out"
rc1=$?
chmod 755 "$D/usr/local/lib"
inst "$D" "$S/i2.out"
rc2=$?
deinst "$D" "$S/i3.out"
rc3=$?
snap "$D" > "$S/i.after"
if [ "$rc1" != 0 ] && [ "$rc2" = 0 ] && [ "$rc3" = 0 ] && cmp -s "$S/i.before" "$S/i.after"; then
	ok "an interrupted install reruns and deinstalls cleanly"
else
	bad "interrupted install (rc $rc1 $rc2 $rc3): $(tail -n 2 "$S/i2.out") $(diff "$S/i.before" "$S/i.after" | head -3)"
fi
rmdir "$D/usr/local/lib"

# (j) a smaller stage removes what it no longer has
inst "$D" "$S/j1.out" || bad "(j) install: $(tail -n 2 "$S/j1.out")"
# the two files must be there before, or the check below would pass vacuously
[ -f "$D/usr/local/share/man/man4/nvidia.4" ] && [ -L "$D/usr/local/share/man/man3/nvrm_enumerate.3" ] \
    || bad "(j) precondition: the files to drop were not installed"
cp -Rp "$W/stage" "$S/stage-small"
rm -f "$S/stage-small/usr/local/share/man/man4/nvidia.4" "$S/stage-small/usr/local/share/man/man3/nvrm_enumerate.3"
mk _install-stage "$S/stage-small" "$D" /usr/local > "$S/j2.out" 2>&1
rc=$?
if [ "$rc" = 0 ] && [ ! -e "$D/usr/local/share/man/man4/nvidia.4" ] && [ ! -L "$D/usr/local/share/man/man3/nvrm_enumerate.3" ] \
    && ! grep -q '^/usr/local/share/man/man4/nvidia.4 ' "$M"; then
	ok "a smaller stage removes the files it no longer has"
else
	bad "smaller stage (rc $rc): $(tail -n 2 "$S/j2.out")"
fi

# (k) deinstall restores the tree
deinst "$D" "$S/k.out"
rc=$?
snap "$D" > "$S/k.list"
if [ "$rc" = 0 ] && cmp -s "$S/before.list" "$S/k.list"; then
	ok "deinstall leaves the DESTDIR as it was"
else
	bad "deinstall (rc $rc): $(diff "$S/before.list" "$S/k.list" | head -5)"
fi

