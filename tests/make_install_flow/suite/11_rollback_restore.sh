#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 11 of 18: rollback restore
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# ---- rollback restore proof -----------------------------------------------

# Exercise the real transaction functions with command stubs for failures which
# cannot be induced portably as a normal user.  No installer or reboot runs here.
awk '/^txn_backup\(\) \{/{copy=1} /^install_stage\(\) \{/{copy=0} copy' \
    "$repo/scripts/make/transaction.sh" > "$S/txn-functions.sh"
cat > "$S/txn-test-lib.sh" <<'XEOF'
. "$S/txn-functions.sh"
note() { printf 'make.sh: %s\n' "$*"; }
txn_fixture() {
	_txn_root=$1
	_w=$1-work
	_txn_dir=$_w/backups
	_txn_records=$_w/backup.list
	_txn_intents=$_w/intents
	_txn_hints=0
	_txn_n=0
	_txn_active=1
	_newdirs=
	mkdir -p -- "$_txn_root" "$_txn_dir"
	: > "$_txn_records"
	: > "$_txn_intents"
}
XEOF
# The functions are cut out of make.sh by name; a missing one must fail loudly
# here, not look like a rollback failure below.
for _fn in txn_exit txn_state txn_orig_state txn_backup txn_created txn_put_back txn_rollback_fail; do
	( . "$S/txn-test-lib.sh"; command -v "$_fn" > /dev/null ) \
	    || bad "the transaction function $_fn is missing from the extracted range"
done

# A failed removal of a directory this run created is not a proven restore.
TH=$S/txn-directory
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	mkdir -- "$_txn_root/newdir"
	_newdirs=/newdir
	rmdir() { return 1; }
	false
	txn_exit
) > "$TH.out" 2>&1
rc=$?
if [ "$rc" = 1 ] && grep -q 'rollback-failed /newdir:' "$TH.out" \
    && ! grep -q '^rollback: restored$' "$TH.out"; then
	ok "a failed directory restore is listed, not reported restored"
else
	bad "directory restore failure: $(tr '\n' ' ' < "$TH.out")"
fi

# sha256/readlink (and reading an original link) failures all produce U.  A
# pair of failed hashes must never compare equal and prove rollback restored.
TH=$S/txn-unknown
_unknown=$(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	printf 'current\n' > "$_txn_root/file"
	ln -s current "$_txn_root/link"
	printf 'original\n' > "$_txn_dir/7.file"
	printf 'original-target\n' > "$_txn_dir/8.target"
	sha256() { return 1; }
	readlink() { return 1; }
	cat() { return 1; }
	txn_state "$_txn_root/file"
	txn_state "$_txn_root/link"
	txn_orig_state 7 file
	txn_orig_state 8 link
)
if [ "$_unknown" = "$(printf 'U\nU\nU\nU')" ]; then
	ok "failed hashes and link reads have unknown state"
else
	bad "failed state reads: $(printf '%s' "$_unknown" | tr '\n' ' ')"
fi
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/hash-root"
	printf 'current\n' > "$_txn_root/file"
	printf 'original\n' > "$_txn_dir/0.file"
	printf '0 file /file\n' > "$_txn_records"
	sha256() { return 1; }
	false
	txn_exit
) > "$TH.hash.out" 2>&1
rc=$?
if [ "$rc" = 1 ] && grep -q 'rollback-failed /file:' "$TH.hash.out" \
    && ! grep -q '^rollback: restored$' "$TH.hash.out"; then
	ok "unknown states are never accepted as restore proof"
else
	bad "unknown-state rollback: $(tr '\n' ' ' < "$TH.hash.out")"
fi

# A link which is gone without a recorded removal is never restored over: the
# only absence this run intends is an A intent, and a failed or unknown state
# check is never "ours".  Another process may have removed it on purpose.
TH=$S/txn-link
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	ln -s original-target "$_txn_root/link"
	txn_backup /link
	rm -f -- "$_txn_root/link"
	printf '/link L:replacement-target\n' > "$_txn_intents"
	false
	txn_exit
) > "$TH.out" 2>&1
rc=$?
if [ "$rc" = 1 ] && [ ! -e "$TH/root/link" ] && [ ! -L "$TH/root/link" ] \
    && grep -q 'rollback-failed /link: .*changed by another process' "$TH.out" \
    && ! grep -q '^rollback: restored$' "$TH.out"; then
	ok "a link removed without a recorded removal is not recreated over another process"
else
	bad "missing link treated as ours: $(tr '\n' ' ' < "$TH.out")"
fi
# the link this run replaced is put back
TH=$S/txn-link2
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	ln -s original-target "$_txn_root/link"
	txn_backup /link
	rm -f -- "$_txn_root/link"
	ln -s replacement-target "$_txn_root/link"
	printf '/link L:replacement-target\n' > "$_txn_intents"
	false
	txn_exit
) > "$TH.out" 2>&1
rc=$?
if [ "$rc" = 1 ] && [ "$(readlink "$TH/root/link" 2>/dev/null)" = original-target ] \
    && grep -q '^rollback: restored$' "$TH.out" && [ ! -e "$TH/root-work" ]; then
	ok "a link this run replaced is restored and the transaction directory removed"
else
	bad "link restore: $(tr '\n' ' ' < "$TH.out")"
fi

# A restore which fails keeps the backup in place, names it and says how to
# restore by hand: the original is never deleted before it is verified back.
for _kcase in move copy; do
	TH=$S/txn-keep-$_kcase
	(
		. "$S/txn-test-lib.sh"
		txn_fixture "$TH/root"
		printf 'original\n' > "$_txn_root/f"
		txn_backup /f
		printf 'replacement\n' > "$_txn_root/f"
		printf '/f F:%s\n' "$(/sbin/sha256 -q "$_txn_root/f")" > "$_txn_intents"
		if [ "$_kcase" = move ]; then mv() { return 1; }; else cp() { for _a; do _last=$_a; done; printf 'garbage\n' > "$_last"; }; fi
		false
		txn_exit
	) > "$TH.out" 2>&1
	rc=$?
	if [ "$rc" = 1 ] && [ "$(cat "$TH/root-work/backups/0.file" 2>/dev/null)" = original ] \
	    && grep -qF "$TH/root-work/backups/0.file" "$TH.out" \
	    && grep -q 'restore it by hand with: cp -p' "$TH.out" \
	    && [ "$(cat "$TH/root/f")" = replacement ] \
	    && ! grep -q '^rollback: restored$' "$TH.out"; then
		ok "a failed restore ($_kcase) keeps the backup, names it and says how to restore by hand"
	else
		bad "failed restore ($_kcase) lost or hid the original: $(tr '\n' ' ' < "$TH.out")"
	fi
done
if [ -f "$S/txn-unknown/hash-root-work/backups/0.file" ] \
    && grep -qF "$S/txn-unknown/hash-root-work/backups/0.file" "$S/txn-unknown.hash.out"; then
	ok "an unknown state keeps the backup and names it"
else
	bad "unknown state deleted the backup: $(tr '\n' ' ' < "$S/txn-unknown.hash.out")"
fi

# Rollback never follows a symbolic link: a replacement link to a directory is
# replaced by the original file, and nothing lands in the directory.
TH=$S/txn-linkdir
mkdir -p -- "$TH/elsewhere"
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	printf 'original\n' > "$_txn_root/f"
	txn_backup /f
	rm -f -- "$_txn_root/f"
	ln -s "$TH/elsewhere" "$_txn_root/f"
	printf '/f L:%s\n' "$TH/elsewhere" > "$_txn_intents"
	false
	txn_exit
) > "$TH.out" 2>&1
rc=$?
if [ "$rc" = 1 ] && [ -f "$TH/root/f" ] && [ ! -L "$TH/root/f" ] \
    && [ "$(cat "$TH/root/f")" = original ] && [ -z "$(ls -A "$TH/elsewhere")" ] \
    && grep -q '^rollback: restored$' "$TH.out"; then
	ok "rollback replaces a link to a directory and never moves a file into the directory"
else
	bad "rollback followed a link (elsewhere: $(ls -A "$TH/elsewhere" | tr '\n' ' ')): $(tr '\n' ' ' < "$TH.out")"
fi

# A partial temporary file of this run is its own write: removed, not blamed
# on another process.  The same bytes without a recorded intent stay put.
TH=$S/txn-partial
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	txn_created /x.new.abc123
	printf '/x.new.abc123 W\n' > "$_txn_intents"
	printf 'half' > "$_txn_root/x.new.abc123"
	false
	txn_exit
) > "$TH.out" 2>&1
rc=$?
if [ "$rc" = 1 ] && [ ! -e "$TH/root/x.new.abc123" ] \
    && ! grep -q 'another process' "$TH.out" && grep -q '^rollback: restored$' "$TH.out"; then
	ok "a partial temporary file of this run is removed, not reported as tampering"
else
	bad "partial temporary file: $(tr '\n' ' ' < "$TH.out")"
fi
TH=$S/txn-partial2
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	txn_created /x.new.abc123
	printf 'half' > "$_txn_root/x.new.abc123"
	false
	txn_exit
) > "$TH.out" 2>&1
if [ "$(cat "$TH/root/x.new.abc123" 2>/dev/null)" = half ] && grep -q 'another process' "$TH.out"; then
	ok "a file which this run never recorded writing is left alone and reported"
else
	bad "unrecorded file removed: $(tr '\n' ' ' < "$TH.out")"
fi

# A backup record of an unknown kind is named as such.
TH=$S/txn-kind
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	printf 'x\n' > "$_txn_root/file"
	printf '0 bogus /file\n' > "$_txn_records"
	false
	txn_exit
) > "$TH.out" 2>&1
if grep -q 'rollback-failed /file: .*unknown kind' "$TH.out"; then
	ok "a backup record of an unknown kind is reported as an unknown kind"
else
	bad "unknown kind: $(tr '\n' ' ' < "$TH.out")"
fi

# The kldxref advice names the boot/modules of the tree it concerns.
_h_live=$(. "$S/txn-test-lib.sh"; _txn_root=; _txn_hints=1; txn_rollback_fail /boot/modules/linker.hints "not restored: x")
_h_dest=$(. "$S/txn-test-lib.sh"; _txn_root=/stage; _txn_hints=1; txn_rollback_fail /boot/modules/linker.hints "not restored: x")
if printf '%s\n' "$_h_live" | grep -qF 'kldxref /boot/modules needs to run' \
    && printf '%s\n' "$_h_live" | grep -qF 'not restored: x' \
    && printf '%s\n' "$_h_dest" | grep -qF 'kldxref /stage/boot/modules needs to run' \
    && ! printf '%s\n' "$_h_dest" | grep -qF 'kldxref /boot/modules'; then
	ok "the kldxref advice names the staged boot/modules under DESTDIR and the live one without"
else
	bad "kldxref advice: $_h_live / $_h_dest"
fi
