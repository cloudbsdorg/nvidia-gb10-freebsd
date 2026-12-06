#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# fetch-sys.sh - choose the FreeBSD kernel source tree (sys/) the suites
# compile against, and fetch it when the machine has none that fits (Track
# #2582).  Usage: scripts/fetch-sys.sh --work WORK
#
#   1. The machine's own /usr/src/sys is used when it is a sys tree whose
#      __FreeBSD_version has the running kernel's major and is not newer
#      (the rule scripts/lib.sh tree_fits_osrel states).
#   2. Otherwise sys/ alone is fetched into WORK/sys-src from the repository
#      and the commit pinned in SOURCES (sys_repo, sys_commit): a shallow,
#      blob-filtered, sparse checkout of exactly that commit, never "latest".
#      A cached WORK/sys-src is reused only when it is at the pin and clean.
#      The fetched tree must be a sys tree of the running kernel's major; unlike
#      the node tree it may be newer: the suites only read headers, they
#      build no module, so the pin is a reproducible source, not a match.
#
# A private repository is read with the read-only deploy key named by
# GB10_SYS_KEY (a file; the Jenkinsfile binds it from the credential
# gh-cloudbsd-src), host key checked against scripts/github_known_hosts. A
# git@github.com: pin with no key exits 3 without touching the network, so the
# caller binds the credential only when the fetch is really needed.
#
# Output: stdout is one line, the directory to use as SYSDIR.  stderr says
# which tree was used and why ("fetch-sys: using node tree ..." or
# "fetch-sys: using fetched tree ...").  Exit 0 on success, 1 when a fetch
# or check failed, 2 on a usage error, 3 when the pinned tree is needed and
# the deploy key is not set.  Nothing is written outside WORK;
# /tmp is never used.
#
# Test hooks, honoured only with GB10_TEST_HOOKS=1 and announced on stderr:
# FS_GIT, FS_NODE_SYS (the node tree to look at), FS_OSRELDATE, FS_SOURCES.

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$script_dir/lib.sh"

die() {
	echo "fetch-sys: $*" >&2
	exit 1
}

work=
while [ $# -gt 0 ]; do
	case $1 in
	--work) [ $# -ge 2 ] || { echo "fetch-sys: --work needs a directory" >&2; exit 2; }; work=$2; shift ;;
	-h|--help) sed -n '2,/^$/p' "$0"; exit 0 ;;
	*) echo "fetch-sys: unknown argument $1" >&2; exit 2 ;;
	esac
	shift
done
case $work in
/*) ;;
*) echo "fetch-sys: --work must be an absolute path" >&2; exit 2 ;;
esac
case "$work/" in
*/./* | */../* | *//*) echo "fetch-sys: --work must not hold . or .. components" >&2; exit 2 ;;
esac

GIT=$(test_hook fetch-sys FS_GIT /usr/local/bin/git) || exit 1
node_sys=$(test_hook fetch-sys FS_NODE_SYS /usr/src/sys) || exit 1
osreldate=$(test_hook fetch-sys FS_OSRELDATE "$(sysctl -n kern.osreldate)") || exit 1
sources=$(test_hook fetch-sys FS_SOURCES "$script_dir/../SOURCES") || exit 1
case $osreldate in
'' | *[!0-9]*) die "kern.osreldate is not a number: $osreldate" ;;
esac

# 1. The machine's own tree.
if [ -f "$node_sys/sys/param.h" ]; then
	if tree_fits_osrel "$node_sys" "$osreldate"; then
		echo "fetch-sys: using node tree $node_sys (__FreeBSD_version $(tree_version "$node_sys"), kernel $osreldate)" >&2
		printf '%s\n' "$node_sys"
		exit 0
	fi
	echo "fetch-sys: node tree $node_sys does not fit the running kernel (__FreeBSD_version $(tree_version "$node_sys"), kernel $osreldate)" >&2
else
	echo "fetch-sys: no sys tree at $node_sys" >&2
fi

# 2. The pinned tree.
[ -f "$sources" ] || die "missing SOURCES file: $sources"
repo=$(sources_get "$sources" sys_repo) || die "SOURCES: no sys_repo"
commit=$(sources_get "$sources" sys_commit) || die "SOURCES: no sys_commit"
case $commit in
*[!0-9a-f]*) die "SOURCES: sys_commit is not 40 lowercase hex digits" ;;
esac
[ ${#commit} -eq 40 ] || die "SOURCES: sys_commit is not 40 lowercase hex digits"
case $repo in
https://?* | git@github.com:?*) ;;
file:///?*)
	# A local repository is for the tests only.
	[ "${GB10_TEST_HOOKS:-0}" = 1 ] || die "SOURCES: sys_repo is a file:// URL and test hooks are off: $repo"
	;;
*) die "SOURCES: sys_repo is neither https:// nor git@github.com: $repo" ;;
esac

# The deploy key, when there is one: a file, never an option. The ssh command
# is a string a shell evaluates, so every path in it is checked first.
ssh_cfg=
if [ -n "${GB10_SYS_KEY:-}" ]; then
	if [ -n "$(printf '%s' "$script_dir" | tr -d 'A-Za-z0-9_./@+-')" ]; then
		die "the script directory $script_dir is not one word of [A-Za-z0-9_./@+-]: it goes into the ssh command"
	fi
	case $GB10_SYS_KEY in
	/*) ;;
	*) die "GB10_SYS_KEY must be an absolute path" ;;
	esac
	if [ -n "$(printf '%s' "$GB10_SYS_KEY" | tr -d 'A-Za-z0-9_./@+-')" ]; then
		die "GB10_SYS_KEY is not one word of [A-Za-z0-9_./@+-]"
	fi
	[ -f "$GB10_SYS_KEY" ] || die "GB10_SYS_KEY is not a file: $GB10_SYS_KEY"
	ssh_cfg="ssh -F /dev/null -i $GB10_SYS_KEY -o IdentitiesOnly=yes -o BatchMode=yes -o GlobalKnownHostsFile=/dev/null -o UserKnownHostsFile=$script_dir/github_known_hosts -o StrictHostKeyChecking=yes"
fi
# An ssh remote is read only with the pinned host keys and the deploy key; the
# machine's own ssh configuration is never used. Exit 3 tells the caller (the
# Jenkinsfile) to bind the credential and run again.
case $repo in
git@*)
	if [ -z "$ssh_cfg" ]; then
		echo "fetch-sys: the pinned tree needs the deploy key: set GB10_SYS_KEY (exit 3)" >&2
		exit 3
	fi
	;;
esac

# g DIR ARGS...: git on DIR with the environment git_safe leaves, plus the
# deploy key when there is one.
g() {
	_g_dir=$1
	shift
	if [ -n "$ssh_cfg" ]; then
		git_safe "$GIT" -C "$_g_dir" -c "core.sshCommand=$ssh_cfg" "$@"
	else
		git_safe "$GIT" -C "$_g_dir" "$@"
	fi
}

dest=$work/sys-src
sysdir=$dest/sys
[ ! -L "$work" ] || die "refusing WORK $work: symlink"
mkdir -p -- "$work"
[ ! -L "$dest" ] || die "refusing $dest: symlink"

have=
if [ -d "$dest/.git" ]; then
	have=$(git_safe "$GIT" -C "$dest" rev-parse HEAD 2>/dev/null || true)
fi
if [ "$have" = "$commit" ] && git_tree_is_clean fetch-sys "$GIT" "$dest" 2>/dev/null; then
	echo "fetch-sys: cached tree at $commit" >&2
else
	rm -rf -- "$dest"
	mkdir -p -- "$dest"
	git_safe "$GIT" -C "$dest" init -q --template= || die "git init failed in $dest"
	g "$dest" remote add origin "$repo" || die "git remote add failed"
	# The exact commit, one level deep, no blobs until checkout, only sys/.
	g "$dest" fetch -q --depth 1 --filter=blob:none origin "$commit" \
	    || die "fetch of $commit from $repo failed (pin not on the remote, or no access)"
	g "$dest" sparse-checkout set --cone sys || die "sparse-checkout failed"
	g "$dest" -c advice.detachedHead=false checkout -q --detach "$commit" \
	    || die "checkout of $commit failed"
	got=$(g "$dest" rev-parse HEAD) || die "rev-parse failed in $dest"
	[ "$got" = "$commit" ] || die "commit mismatch: expected $commit got $got"
fi
[ -f "$sysdir/sys/param.h" ] || die "$sysdir is not a FreeBSD sys tree (no sys/param.h at $commit)"
v=$(tree_version "$sysdir")
[ -n "$v" ] || die "no __FreeBSD_version in $sysdir/sys/param.h"
[ $((v / 100000)) -eq $((osreldate / 100000)) ] \
    || die "fetched tree is __FreeBSD_version $v, the running kernel $osreldate: not the same major"
git_tree_is_clean fetch-sys "$GIT" "$dest" || exit 1
echo "fetch-sys: using fetched tree $sysdir (commit $commit, __FreeBSD_version $v, kernel $osreldate)" >&2
printf '%s\n' "$sysdir"
