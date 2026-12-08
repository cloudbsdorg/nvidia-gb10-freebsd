#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make.sh - the logic behind the root Makefile (skill
# project-makefile-contract).  The Makefile passes its switches as MK_*
# variables and one target name; this script does the work in sh(1), so the
# Makefile stays portable between bmake and GNU make.  It is written for any
# user on a stock FreeBSD arm64 or amd64 install: nothing on the machine is
# assumed beyond the base system.
#
# Usage: sh scripts/make.sh TARGET
#   preflight [--json] [--purpose NAME]
#                    report what is missing (--json or MK_JSON=1: the JSON
#                    contract, schema/make-preflight-2.schema.json); exit 1
#                    when something is missing.  Each NVIDIA display device
#                    also gets a support verdict (nvidia.ko attaches to
#                    GA10x (RTX 30) and later only); a card below that is
#                    reported, never counted as missing
#   install-prereqs  install the missing packages (pkg), fetch the NVIDIA
#                    sources (showing the NVIDIA licence first), the FreeBSD
#                    source tree of the running kernel and drm-kmod
#   configure        show the boot configuration change (loader.conf and
#                    rc.conf), back the files up, ask, apply
#   build            build every module, drm.ko and dmabuf.ko when no other
#                    drm.ko is installed, libnvrm and nvrm-info; every
#                    module must be one LLD linked, and the build refuses
#                    one it cannot prove that of
#   test             run the repository unit tests; a test that skips says
#                    so, and one that exits 77 without saying so fails
#   install          block before writing when a prerequisite cannot be fixed;
#                    otherwise ask once, up front, for everything that runs as
#                    root (YES=1 answers; no terminal and no YES=1 is a
#                    blocker), then install prerequisites, build if needed,
#                    stage, then install; English, JSON=1 or JSONL=1 output.
#                    Outcome: installed, blocked, or interrupted (a signal
#                    during the install step: exit 1, and the rollback result
#                    is stated, never assumed)
#   deinstall        remove exactly what install wrote and what configure set
#   test-install     the stock-install end-to-end run (tests/install-e2e)
#   clean            remove WORK/build and WORK/stage (keeps the downloads)
#
# Environment (set by the Makefile; all optional):
#   MK_WORK       downloads and build; default <repo>/work
#   MK_PREFIX     user-space install root; default /usr/local
#   MK_DESTDIR    staging root for install, configure and deinstall
#   MK_SYSDIR MK_BSDSRCTOP MK_DRMKMODDIR   trees to use instead of the
#                 detected or fetched ones
#   MK_YES MK_ASSUME_YES   1: do not ask (never accepts a licence)
#   MK_ACCEPT_NVIDIA_LICENSE  1: accept NVIDIA's driver licence
#   MK_ACCEPT_ALL_LICENSES    1: accept every licence the install meets
#   MK_JSON       1: preflight or install prints one JSON summary object
#   MK_JSONL      1: install prints one JSON object per event, then a summary;
#                 with MK_JSON=1 as well, JSONL wins and one line on stderr
#                 says JSON=1 is ignored
#   MK_PURPOSE    the Makefile REPO_PURPOSE, echoed by preflight
#
# Kernel modules install to $DESTDIR/boot/modules, everything else under
# $DESTDIR$PREFIX.  install records every file it wrote (path, mode, owner,
# sha256) and every directory it created in
# $DESTDIR/var/db/nvidia-gb10-freebsd/installed.manifest; deinstall removes
# those and nothing else.  Nothing uses /tmp.
#
# Test hooks.  Each one needs GB10_TEST_HOOKS=1 and is refused (nothing in
# use, a message on stderr) when the effective uid is 0, while installing
# when there is no DESTDIR, and always in the package step (install-prereqs),
# which runs as root on the live system whatever DESTDIR says: there
# GB10_TEST_PKG_NEEDED stops the run.  A hook value is one word of
# [A-Za-z0-9_./-].  An accepted hook says so on stderr, and so does a refused
# one (pkgs_needed_list passes those notices on; they are never part of a
# package list or a failure reason).  Only the tests set them:
#   GB10_TEST_OS            the operating system the run reports, instead of
#                           the one uname -s names
#   GB10_TEST_ARCH          the architecture the run reports, instead of the
#                           one uname -p names
#   GB10_TEST_ROOT_METHOD   root, doas, sudo, su or none: the root method
#   GB10_TEST_PKG_NEEDED    a package name added to the packages to install
#   GB10_TEST_PKG_FAIL      one word: the package query fails with that reason
#   GB10_TEST_INSTALL       the program that writes each file, instead of
#                           /usr/bin/install
#   GB10_TEST_KLDXREF       the program run instead of /usr/sbin/kldxref
#   GB10_TEST_LN            the program that writes a staged link, instead of
#                           /bin/ln
#   GB10_TEST_MKTEMP        the program that names a temporary neighbour,
#                           instead of /usr/bin/mktemp
#   GB10_TEST_PCICONF       the program that lists the PCI devices (the GB10
#                           probe and preflight), instead of /usr/sbin/pciconf
#   GB10_TEST_SYSCTL        the program preflight runs instead of sysctl to ask
#                           a loaded nvidia.ko about its GPUs
#   GB10_TEST_MACHINE_ARCH  the machine architecture (amd64, aarch64) preflight
#                           uses for the GSP image check, instead of uname -p
#
# Exit status: 0 done, 1 failed or something is missing, 2 usage.

set -eu

# Base tools first: /usr/local/bin may hold GNU ld, which links a .ko that
# builds but does not load (skill freebsd-kmod-base-toolchain).
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
LC_ALL=C
LD=/usr/bin/ld
OBJCOPY=/usr/bin/objcopy
export PATH LC_ALL LD OBJCOPY

repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
name=nvidia-gb10-freebsd
# lib.sh holds the version rule fetch-trees.sh uses too (tree_version,
# tree_fits_osrel); sourcing it only defines functions
. "$repo/scripts/lib.sh"
STATEDIR=/var/db/$name

# The JSON contract of make preflight: schema/make-preflight-2.schema.json.
# The version of the document is published three ways, so no consumer has to
# parse the string: the string, and the two integers.  Keep the three in
# step with the schema file (tests/preflight_support_test.sh checks that).
PREFLIGHT_SCHEMA_VERSION=2.0
PREFLIGHT_SCHEMA_MAJOR=2
PREFLIGHT_SCHEMA_MINOR=0

# The steps of the contract, one file each, in the order they are defined.
. "$repo/scripts/make/common.sh"
. "$repo/scripts/make/archfloor.sh"
. "$repo/scripts/make/preflight.sh"
. "$repo/scripts/make/install-prereqs.sh"
. "$repo/scripts/make/configure.sh"
. "$repo/scripts/make/build.sh"
. "$repo/scripts/make/test.sh"
. "$repo/scripts/make/stage.sh"
. "$repo/scripts/make/install.sh"
. "$repo/scripts/make/transaction.sh"
. "$repo/scripts/make/deinstall.sh"
. "$repo/scripts/make/clean.sh"
. "$repo/scripts/make/test-install.sh"

# The one registration point of the platform this tree builds.
register_platform gb10 driver/platform/nvidia/gb10

target=${1:-}
case $target in
preflight)
	shift
	while [ $# -gt 0 ]; do
		case $1 in
		--json) MK_JSON=1 ;;
		--purpose)
			[ $# -ge 2 ] || { echo "make.sh: --purpose needs a value" >&2; exit 2; }
			MK_PURPOSE=$2
			shift
			;;
		*) echo "make.sh: preflight: unknown argument $1" >&2; exit 2 ;;
		esac
		shift
	done
	do_preflight
	;;
install-prereqs) do_install_prereqs ;;
_install-prereqs-auto) do_install_prereqs auto ;;
_stage)
	setup
	stage
	;;
configure) do_configure ;;
build) do_build ;;
test) do_test ;;
install) do_install ;;
deinstall) do_deinstall ;;
test-install) do_test_install ;;
clean) do_clean ;;
_install-stage)
	# as root: the install step of make install; as a user: only into a
	# DESTDIR, the files keeping this user as owner (the tests use this)
	[ $# = 4 ] || die "usage: make.sh _install-stage STAGE DESTDIR PREFIX"
	if [ "$(id -u)" = 0 ]; then
		install_stage "$2" "$3" "$4"
	elif [ -n "$3" ]; then
		install_stage "$2" "$3" "$4" user
	else
		die "_install-stage without a DESTDIR runs as root"
	fi
	;;
_deinstall)
	[ $# = 3 ] || die "usage: make.sh _deinstall DESTDIR PREFIX"
	[ "$(id -u)" = 0 ] || die "_deinstall runs as root"
	deinstall_manifest "$2" root "$3"
	;;
_configure)
	[ $# = 2 ] || die "usage: make.sh _configure DESTDIR"
	[ "$(id -u)" = 0 ] || die "_configure runs as root"
	apply_config "$2"
	;;
_module-list) module_list ;;
_install-module-list) DESTDIR=$(destdir); install_module_list ;;
_next-steps)
	setup
	install_next_steps
	;;
_next-note)
	setup
	install_next_list installed
	install_next_note
	;;
_licence)
	setup
	ensure_work
	show_licence
	;;
_build-stamp)
	setup
	build_stamp
	;;
*)
	printf 'usage: sh scripts/make.sh preflight|install-prereqs|configure|build|test|install|deinstall|test-install|clean\n' >&2
	exit 2
	;;
esac
