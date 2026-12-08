#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# install-prereqs.sh - the NVIDIA licence, the packages, the sources and the trees make install-prereqs fetches.

# --- install-prereqs ------------------------------------------------------

# licence_explain: why we ask, and how to answer without a terminal.
licence_explain() {
	cat <<EOF
make.sh: NVIDIA's driver licence must be accepted before this install uses NVIDIA's
make.sh: files (the GSP firmware and the driver sources come from NVIDIA's driver
make.sh: tarball).  NVIDIA's terms ask everyone who installs the driver to read and
make.sh: agree to them first, so we cannot accept them for you, and YES=1 alone does
make.sh: not do it.  The licence is in $1
make.sh: To accept it:
make.sh:   on a terminal: run make install-prereqs without YES=1 and answer the question;
make.sh:   or add ACCEPT_NVIDIA_LICENSE=1 (this licence only), for example
make.sh:     make install-prereqs YES=1 ACCEPT_NVIDIA_LICENSE=1
make.sh:   or add ACCEPT_ALL_LICENSES=1: you accept every licence this install meets
make.sh:   (today the NVIDIA driver licence is the only one) and it never asks.
EOF
}

licence_setting() {
	if [ "${MK_ACCEPT_ALL_LICENSES:-0}" = 1 ]; then
		echo ACCEPT_ALL_LICENSES=1
	elif [ "${MK_ACCEPT_NVIDIA_LICENSE:-0}" = 1 ]; then
		echo ACCEPT_NVIDIA_LICENSE=1
	fi
}

# install_settings: the settings the user gave that change where the install
# goes, as they would be typed on the command line, shell-quoted so the line
# can be pasted.  A PREFIX of /usr/local is the default: it changes nothing,
# so it is left out.
install_settings() {
	_is=
	if [ -n "${MK_DESTDIR:-}" ]; then
		_is="$_is DESTDIR=$(sh_quote "$MK_DESTDIR")"
	fi
	if [ -n "${MK_PREFIX:-}" ] && [ "$MK_PREFIX" != /usr/local ]; then
		_is="$_is PREFIX=$(sh_quote "$MK_PREFIX")"
	fi
	printf '%s' "$_is"
}

# licence_fix: the fix for a licence that is not accepted: one command, the
# one the user ran with the accept setting and the settings that change
# where the install goes, so the line the user pastes is the one they ran.
# The other ways to accept the licence are prose (licence_alternatives), not
# part of the command: the fix is a command that can be pasted as it stands.
# The command accepts the licence the blocker named: the one in the tarball
# now, which the blocker names with its hash (licence_identity).  It never
# accepts an older licence: the acceptance it records is the one for the
# licence now required, never the one an older record carried (show_licence).
licence_fix() {
	printf '%s%s ACCEPT_NVIDIA_LICENSE=1' "$licence_run" "$licence_settings"
}

# licence_alternatives: the other ways to accept the licence, as prose for
# the reason of the licence item: accept every licence this install meets,
# or read the licence and answer the question on a terminal.  Both name the
# command the user ran with the settings that change where the install goes,
# so following one installs where the install was going to install.
licence_alternatives() {
	printf '; to accept every licence instead run %s ACCEPT_ALL_LICENSES=1, or run %s on a terminal and answer the licence question' \
	    "$licence_run$licence_settings" "$licence_run$licence_settings"
}

# licence_name: the name of NVIDIA's driver licence.  A licence is named by
# its name and by the hash of its text (licence_identity): the text is the
# version of the licence, so a new text is a new licence.
licence_name() {
	printf '%s\n' "NVIDIA driver licence"
}

# licence_text_hash: the sha256 of the licence text in the tarball now, or
# nothing when there is no tarball yet.  It is the version of the licence
# text: a new tarball can bring a new text, which is a new licence.
licence_text_hash() {
	[ -f "$tarball" ] || return 1
	_lth=$(basename "$tarball" .tar.xz)
	tar -xOf "$tarball" "$_lth/doc/license.txt" 2>/dev/null | sha256 -q
}

# licence_identity HASH: the identity of a licence: its name and the hash of
# its text.  Two licences are the same licence only when both parts are the
# same, so an acceptance of another text is never carried over to this one.
# Without a hash the name is all there is to say.
licence_identity() {
	if [ -n "$1" ]; then
		printf '%s sha256:%s' "$(licence_name)" "$1"
	else
		printf '%s' "$(licence_name)"
	fi
}

# licence_current: 0 when the recorded acceptance is for the licence in
# the tarball now in WORK/sources (a new tarball brings a new licence text,
# which must be accepted again).  The record names the licence it accepted
# by the hash of its text, so a record for another text is not an acceptance
# of this one.
licence_current() {
	[ -f "$licence_ok" ] && [ -f "$tarball" ] || return 1
	_now=$(licence_text_hash) || return 1
	[ "$(sed -n 1p "$licence_ok")" = "$_now" ]
}

# show_licence: NVIDIA's driver licence (doc/license.txt of the fetched
# tarball) must be accepted before the build uses NVIDIA's files (skill
# firmware-shipping-policy: the GSP firmware is fetched, not shipped, and
# the licence asks to be read and agreed first).  Accepted by
# ACCEPT_NVIDIA_LICENSE=1 or ACCEPT_ALL_LICENSES=1, or by answering on a
# terminal after it is shown; YES=1 alone never accepts it.  The acceptance
# is recorded with the licence's sha256, so a changed licence asks again.
show_licence() {
	_lic=$WORK/sources/nvidia-license.txt
	_top=$(basename "$tarball" .tar.xz)
	tar -xOf "$tarball" "$_top/doc/license.txt" > "$_lic.new" || die "cannot read $_top/doc/license.txt from $tarball"
	mv -f -- "$_lic.new" "$_lic"
	_sum=$(sha256 -q "$_lic")
	if [ -f "$licence_ok" ] && [ "$(sed -n 1p "$licence_ok")" = "$_sum" ]; then
		note "NVIDIA driver licence: accepted earlier ($_lic)"
		return 0
	fi
	# The acceptance on record, when there is one, is for another licence
	# text: it is never carried over to this one, and the note says which
	# licence the record named and which one is required now.
	_old=$(sed -n 1p "$licence_ok" 2>/dev/null || true)
	_set=$(licence_setting)
	if [ -n "$_set" ]; then
		# The record names the licence it accepted: the hash of its text
		# and, with it, the identity of the licence.
		printf '%s\n%s\n%s\n' "$_sum" "accepted by $_set" "$(licence_identity "$_sum")" > "$licence_ok"
		if [ -n "$_old" ]; then
			note "NVIDIA driver licence ($_lic) accepted by $_set; the acceptance on record was for sha256:$_old, and the licence now required is $(licence_identity "$_sum")"
		else
			note "NVIDIA driver licence ($_lic) accepted by $_set"
		fi
		return 0
	fi
	if yes_set || [ ! -t 0 ]; then
		licence_explain "$_lic" >&2
		die "stopped: the NVIDIA driver licence is not accepted yet; the licence now required is $(licence_identity "$_sum")"
	fi
	# The explanation and the question go to the terminal itself: the
	# standard streams of a make install phase are captured in a log the
	# user would not see until the phase ended.  install_run_phase hands
	# over the real standard output (fd 3) and standard error (fd 4).
	_lic_answer=
	if [ -t 3 ]; then
		licence_ask_terminal "$_lic" >&3
	elif [ -t 4 ]; then
		licence_ask_terminal "$_lic" >&4
	elif ( : > /dev/tty ) 2>/dev/null; then
		licence_ask_terminal "$_lic" > /dev/tty
	else
		licence_ask_terminal "$_lic"
	fi
	case $_lic_answer in
	y|Y|yes|YES|Yes) ;;
	*)
		licence_explain "$_lic" >&2
		die "the NVIDIA driver licence was not accepted; nothing NVIDIA ships is used; the licence now required is $(licence_identity "$_sum")"
		;;
	esac
	# The record names the licence it accepted, like the setting does.
	printf '%s\n%s\n%s\n' "$_sum" "accepted on a terminal by $(id -un)" "$(licence_identity "$_sum")" > "$licence_ok"
	return 0
}

# licence_ask_terminal LICENCE: show why we ask, the licence, and the question
# on this function's standard output (the caller points it at the terminal);
# the answer is left in _lic_answer.  It runs in the calling shell.
licence_ask_terminal() {
	licence_explain "$1"
	printf 'Press Enter to read the licence.' && read -r _x
	${PAGER:-more} "$1" || true
	printf 'Do you accept the NVIDIA driver licence? [yes/no] '
	read -r _lic_answer || _lic_answer=
}

do_install_prereqs() {
	_auto=${1:-}
	setup
	# The package step runs as root on the live system, whatever DESTDIR is:
	# no test hook takes effect here, and the one that names a package stops
	# the run before anything is asked or installed.
	if [ "${GB10_TEST_HOOKS:-0}" = 1 ] && [ -n "${GB10_TEST_PKG_NEEDED:-}" ]; then
		die "refusing test hook GB10_TEST_PKG_NEEDED: the package step runs as root on the live system"
	fi
	_root_steps=1
	ensure_work
	_need=$(pkgs_needed_list) || die "$(pkg_blocker_reason "$_need")"
	if [ -n "$_need" ]; then
		note "packages to install: $_need"
		# The one-command install has already asked for the installation by
		# being invoked.  Its automatic package step never accepts a licence;
		# show_licence below still requires its own explicit answer.
		if [ "$_auto" != auto ]; then
			ask "Install these packages with pkg(8) as root?" || die "packages not installed: $_need"
		fi
		if [ ! -x /usr/local/sbin/pkg ]; then
			note "pkg(8) is not bootstrapped yet: bootstrapping it first"
			as_root env ASSUME_ALWAYS_YES=yes /usr/sbin/pkg bootstrap -f
		fi
		# shellcheck disable=SC2086
		as_root env ASSUME_ALWAYS_YES=yes /usr/local/sbin/pkg install -y $_need
	else
		note "packages: all present"
	fi
	sh "$repo/scripts/fetch-sources.sh" "$WORK/sources"
	show_licence
	sh "$repo/scripts/fetch-trees.sh" --work "$WORK" --sysdir "$SYSDIR" --drmkmoddir "$DRMKMODDIR"
	if [ ! -d "$BSDSRCTOP/include" ]; then
		die "no FreeBSD source top at $BSDSRCTOP (include/ is missing): set BSDSRCTOP= to the tree SYSDIR lives in"
	fi
	note "install-prereqs: done; next: make install"
}
