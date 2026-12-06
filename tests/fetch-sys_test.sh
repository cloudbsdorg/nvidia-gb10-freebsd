#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# Offline tests for scripts/fetch-sys.sh (the kernel sys/ tree the suites
# compile against, Track #2582).  The "remote" is a real local git
# repository; the script reads it through a SOURCES file of its own and the
# test hooks FS_SOURCES, FS_NODE_SYS and FS_OSRELDATE, which it honours only
# with GB10_TEST_HOOKS=1.  Nothing touches the network.  Scratch files live
# under work/tmp in this checkout; /tmp is never used.
#
# Usage: sh tests/fetch-sys_test.sh
# Exit:  0 when every case passes, 1 otherwise.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
script=$repo/scripts/fetch-sys.sh
GIT=/usr/local/bin/git
mkdir -p "$repo/work/tmp"
W=$(mktemp -d "$repo/work/tmp/fetch-sys-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
FAILS=0
ok() { printf 'PASS %s\n' "$1"; }
bad() { FAILS=$((FAILS + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }
has() { grep -Fq -- "$2" "$1"; }

GB10_TEST_HOOKS=1
export GB10_TEST_HOOKS
OSREL=1600030

# mk_repo DIR VERSION|none: a one-commit repository; with a version it holds
# sys/sys/param.h, with "none" only a README (a commit with no sys tree).
mk_repo() {
	mkdir -p "$1"
	if [ "$2" = none ]; then
		printf 'no sys here\n' > "$1/README"
	else
		mkdir -p "$1/sys/sys"
		printf '#define __FreeBSD_version %s\n' "$2" > "$1/sys/sys/param.h"
	fi
	env GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL=/dev/null sh -c "
		$GIT -C '$1' init -q && $GIT -C '$1' add -A &&
		$GIT -C '$1' -c core.hooksPath=/dev/null -c user.email=t@example.invalid \
		    -c user.name=t -c commit.gpgsign=false commit -q --no-verify -m c" || exit 99
	$GIT -C "$1" rev-parse HEAD
}
# mk_sources FILE REPOURL COMMIT
mk_sources() { printf 'sys_repo %s\nsys_commit %s\n' "$2" "$3" > "$1"; }
# mk_node DIR VERSION: a node tree
mk_node() {
	mkdir -p "$1/sys"
	printf '#define __FreeBSD_version %s\n' "$2" > "$1/sys/param.h"
}
# run NAME ARGS...: stdout in $W/out.NAME, stderr in $W/err.NAME
run() {
	_n=$1
	shift
	"$@" > "$W/out.$_n" 2> "$W/err.$_n"
}

good=$(mk_repo "$W/remote" 1600032) || exit 99
nosys=$(mk_repo "$W/remote-nosys" none) || exit 99
mk_sources "$W/SRC.good" "file://$W/remote" "$good"
mk_sources "$W/SRC.nosys" "file://$W/remote-nosys" "$nosys"
mk_node "$W/node-fits/sys" $OSREL
mk_node "$W/node-old/sys" 1500000
none=$W/node-missing

# 1. The node's own tree is used when it fits; the remote is never touched
# (the pin points at a repository that does not exist).
mk_sources "$W/SRC.dead" "file://$W/no-such-remote" "$good"
run node env FS_NODE_SYS="$W/node-fits/sys" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.dead" sh "$script" --work "$W/w1"
expect_rc "a node tree that fits is used" $? 0
[ "$(cat "$W/out.node")" = "$W/node-fits/sys" ] && ok "node tree: stdout is its path" || bad "node tree stdout"
has "$W/err.node" "fetch-sys: using node tree $W/node-fits/sys" && ok "node tree: the log says it was used" || bad "node tree log"
[ ! -e "$W/w1/sys-src" ] && ok "node tree: nothing fetched" || bad "node tree: something was fetched"

# 2. No node tree: the pinned commit is fetched, sys/ only.
run fetch env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" sh "$script" --work "$W/w2"
expect_rc "no node tree: the pinned tree is fetched" $? 0
[ "$(cat "$W/out.fetch")" = "$W/w2/sys-src/sys" ] && ok "fetched: stdout is WORK/sys-src/sys" || bad "fetched stdout: $(cat "$W/out.fetch")"
has "$W/err.fetch" "using fetched tree" && has "$W/err.fetch" "commit $good" && ok "fetched: the log names the tree and the pin" || bad "fetched log"
[ -f "$W/w2/sys-src/sys/sys/param.h" ] && ok "fetched: sys/sys/param.h is there" || bad "fetched: no param.h"
[ "$($GIT -C "$W/w2/sys-src" rev-parse HEAD)" = "$good" ] && ok "fetched: HEAD is the pin" || bad "fetched: HEAD is not the pin"

# 3. A second run reuses the clean tree at the pin.
run cached env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" sh "$script" --work "$W/w2"
expect_rc "a cached tree at the pin is reused" $? 0
has "$W/err.cached" "cached tree at $good" && ok "cached: the log says so" || bad "cached log"

# 4. A modified cached tree is not the pin: it is fetched again.
printf '#define __FreeBSD_version 1\n' > "$W/w2/sys-src/sys/sys/param.h"
run dirty env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" sh "$script" --work "$W/w2"
expect_rc "a modified cached tree is replaced" $? 0
has "$W/err.dirty" "using fetched tree" && ! has "$W/err.dirty" "cached tree" && ok "dirty: re-fetched, not reused" || bad "dirty cache reused"

# 5. A node tree of another major does not fit: the pinned tree is fetched.
run old env FS_NODE_SYS="$W/node-old/sys" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" sh "$script" --work "$W/w3"
expect_rc "a node tree that does not fit falls through to the pin" $? 0
has "$W/err.old" "does not fit the running kernel" && has "$W/err.old" "using fetched tree" && ok "old node tree: the log says why" || bad "old node log"

# 6. Negative: a pin that is not on the remote.
mk_sources "$W/SRC.wrongpin" "file://$W/remote" 0123456789abcdef0123456789abcdef01234567
run wrongpin env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.wrongpin" sh "$script" --work "$W/w4"
expect_rc "a wrong pin fails" $? 1
has "$W/err.wrongpin" "fetch of 0123456789abcdef0123456789abcdef01234567" && ok "wrong pin: the message names the commit" || bad "wrong pin message"
[ ! -s "$W/out.wrongpin" ] && ok "wrong pin: no SYSDIR printed" || bad "wrong pin printed a path"

# 7. Negative: the fetch itself fails (the remote is gone).
run deadremote env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.dead" sh "$script" --work "$W/w5"
expect_rc "a failed fetch fails" $? 1
has "$W/err.deadremote" "failed" && [ ! -s "$W/out.deadremote" ] && ok "failed fetch: says so and prints no SYSDIR" || bad "failed fetch output"

# 8. Negative: the pinned commit holds no sys tree.
run nosys env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.nosys" sh "$script" --work "$W/w6"
expect_rc "a pinned commit with no sys tree fails" $? 1
has "$W/err.nosys" "is not a FreeBSD sys tree" && ok "no sys tree: the message says so" || bad "no sys tree message"

# 9. Negative: the fetched tree is another major than the running kernel.
run major env FS_NODE_SYS="$none" FS_OSRELDATE=1500000 FS_SOURCES="$W/SRC.good" sh "$script" --work "$W/w7"
expect_rc "a fetched tree of another major fails" $? 1
has "$W/err.major" "not the same major" && ok "other major: the message says so" || bad "other major message"

# 10. Negative: pins that are not what the format says; each refusal names
# its own reason, so a failed fetch cannot pass for it.
for pin in 0123 0123456789ABCDEF0123456789ABCDEF01234567 "g123456789abcdef0123456789abcdef01234567"; do
	mk_sources "$W/SRC.badpin" "file://$W/remote" "$pin"
	run badpin env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.badpin" sh "$script" --work "$W/w8"
	expect_rc "a malformed sys_commit is refused: $pin" $? 1
	has "$W/err.badpin" "sys_commit is not 40 lowercase hex digits" && ok "malformed sys_commit: the message names it ($pin)" || bad "malformed sys_commit message ($pin)"
done
printf 'sys_repo file://%s\n' "$W/remote" > "$W/SRC.nocommit"
run nocommit env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.nocommit" sh "$script" --work "$W/w8"
expect_rc "SOURCES without sys_commit is refused" $? 1
has "$W/err.nocommit" "SOURCES: no sys_commit" && ok "no sys_commit: the message says so" || bad "no sys_commit message"
printf 'sys_commit %s\n' "$good" > "$W/SRC.norepo"
run norepo env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.norepo" sh "$script" --work "$W/w8"
expect_rc "SOURCES without sys_repo is refused" $? 1
has "$W/err.norepo" "SOURCES: no sys_repo" && ok "no sys_repo: the message says so" || bad "no sys_repo message"
mk_sources "$W/SRC.badrepo" "ftp://example.invalid/x.git" "$good"
run badrepo env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.badrepo" sh "$script" --work "$W/w8"
expect_rc "a sys_repo that is not https, git@github.com or a test file URL is refused" $? 1
has "$W/err.badrepo" "neither https:// nor git@github.com" && ok "bad sys_repo scheme: the message says so" || bad "bad scheme message"
# A repository value that begins with a dash can never reach git: the scheme
# allowlist refuses it before any git command is built.
mk_sources "$W/SRC.dashrepo" "-oProxyCommand=x" "$good"
run dashrepo env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.dashrepo" sh "$script" --work "$W/w8"
expect_rc "a sys_repo that begins with a dash is refused by the scheme allowlist" $? 1
has "$W/err.dashrepo" "neither https:// nor git@github.com" && ok "dash sys_repo: refused by the scheme message" || bad "dash sys_repo message"

# 11. The deploy key. Negative: a relative path, a missing file, a path with a
# space; each says which.
run keyrel env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" GB10_SYS_KEY=key sh "$script" --work "$W/w9"
expect_rc "a relative GB10_SYS_KEY is refused" $? 1
has "$W/err.keyrel" "GB10_SYS_KEY must be an absolute path" && ok "relative key: the message says so" || bad "relative key message"
run keymissing env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" GB10_SYS_KEY="$W/no-such-key" sh "$script" --work "$W/w9"
expect_rc "a GB10_SYS_KEY that is not a file is refused" $? 1
has "$W/err.keymissing" "GB10_SYS_KEY is not a file" && ok "missing key: the message says so" || bad "missing key message"
run keyodd env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" GB10_SYS_KEY="/a b/key" sh "$script" --work "$W/w9"
expect_rc "a GB10_SYS_KEY with a space is refused" $? 1
has "$W/err.keyodd" "GB10_SYS_KEY is not one word" && ok "odd key path: the message says so" || bad "odd key path message"

# Positive: with a key file the fetch goes through git carrying the exact
# ssh command (the remote is a local file, so ssh itself is not run).
printf 'dummy key\n' > "$W/key"
cat > "$W/fake-git" <<'EOF2'
#!/bin/sh
printf '%s\n' "$*" >> "$FAKE_GIT_LOG"
exec /usr/local/bin/git "$@"
EOF2
chmod 755 "$W/fake-git"
FAKE_GIT_LOG=$W/git-calls.log
export FAKE_GIT_LOG
: > "$FAKE_GIT_LOG"
run keyok env FS_GIT="$W/fake-git" FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" GB10_SYS_KEY="$W/key" sh "$script" --work "$W/w11"
expect_rc "a valid GB10_SYS_KEY fetches" $? 0
want="core.sshCommand=ssh -F /dev/null -i $W/key -o IdentitiesOnly=yes -o BatchMode=yes -o GlobalKnownHostsFile=/dev/null -o UserKnownHostsFile=$repo/scripts/github_known_hosts -o StrictHostKeyChecking=yes"
grep -Fq -- "$want" "$FAKE_GIT_LOG" && ok "git carries the exact ssh command with the key and the pinned host keys" || bad "git did not get the ssh command"
[ -s "$repo/scripts/github_known_hosts" ] && ok "the pinned host key file exists" || bad "no github_known_hosts"
# Jenkins-shaped paths: a bound key lives under WORKSPACE@tmp/secretFiles/UUID/
# and a concurrent build runs in WORKSPACE@2; both hold an @.
mkdir -p "$W/ws@tmp/secretFiles/ab12" "$W/ws@2"
printf 'dummy key\n' > "$W/ws@tmp/secretFiles/ab12/key"
cp -R "$repo/scripts" "$W/ws@2/scripts"
: > "$FAKE_GIT_LOG"
run keyat env FS_GIT="$W/fake-git" FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" GB10_SYS_KEY="$W/ws@tmp/secretFiles/ab12/key" sh "$W/ws@2/scripts/fetch-sys.sh" --work "$W/w15"
expect_rc "a Jenkins-shaped key path and script directory (with @) work" $? 0
grep -Fq -- "core.sshCommand=ssh -F /dev/null -i $W/ws@tmp/secretFiles/ab12/key -o IdentitiesOnly=yes -o BatchMode=yes -o GlobalKnownHostsFile=/dev/null -o UserKnownHostsFile=$W/ws@2/scripts/github_known_hosts" "$FAKE_GIT_LOG" && ok "the ssh command carries the @ paths whole" || bad "ssh command with @ paths"
# The shell metacharacters stay refused in the key path.
for odd in 'k;id' 'k$x' 'k`id`' "k'x" 'k&x' 'k(x)'; do
	: > "$W/odd-key"
	cp "$W/odd-key" "$W/$odd" 2>/dev/null || continue
	run keymeta env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" GB10_SYS_KEY="$W/$odd" sh "$script" --work "$W/w16"
	expect_rc "a key path with a shell metacharacter is refused: $odd" $? 1
	has "$W/err.keymeta" "is not one word" && ok "metacharacter key path: the message says so ($odd)" || bad "metacharacter message ($odd)"
done
# Negative: a script directory with a space would split the ssh command.
mkdir -p "$W/a b"
cp -R "$repo/scripts" "$W/a b/scripts"
cp "$repo/SOURCES" "$W/a b/SOURCES"
run spacedir env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" GB10_SYS_KEY="$W/key" sh "$W/a b/scripts/fetch-sys.sh" --work "$W/w12"
expect_rc "a script directory with a space is refused" $? 1
has "$W/err.spacedir" "is not one word" && ok "space in the script directory: the message says so" || bad "space dir message"
# An ssh pin needs the key: exit 3 and no network; a node tree that fits needs none.
mk_sources "$W/SRC.ssh" "git@github.com:cloudbsdorg/cloudbsd-src.git" "$good"
run needkey env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.ssh" sh "$script" --work "$W/w13"
expect_rc "an ssh pin without a key exits 3" $? 3
has "$W/err.needkey" "needs the deploy key" && [ ! -e "$W/w13/sys-src" ] && ok "ssh pin without a key: says so, fetched nothing" || bad "ssh pin without key"
run nodenokey env FS_NODE_SYS="$W/node-fits/sys" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.ssh" sh "$script" --work "$W/w14"
expect_rc "a node tree that fits needs no key even for an ssh pin" $? 0

# -h prints the whole header, down to the last test hook line.
run help sh "$script" -h
expect_rc "-h exits 0" $? 0
tail -n 2 "$W/out.help" | has /dev/stdin "FS_SOURCES" && ok "-h prints the header through the test hooks" || bad "-h output is cut short"

# 12. Negative: the usage, and a hook that is not honoured without the switch.
run noargs sh "$script"
expect_rc "no --work is refused" $? 2
run relwork sh "$script" --work relative/dir
expect_rc "a relative --work is refused" $? 2
run dotwork sh "$script" --work "$W/a/../b"
expect_rc "a --work with .. is refused" $? 2
run unknown sh "$script" --bogus
expect_rc "an unknown argument is refused" $? 2
run nowork sh "$script" --work
expect_rc "--work with no value is refused" $? 2
mkdir -p "$W/real-work"
ln -s "$W/real-work" "$W/link-work"
run linkwork env FS_NODE_SYS="$none" FS_OSRELDATE=$OSREL FS_SOURCES="$W/SRC.good" sh "$script" --work "$W/link-work"
expect_rc "a symlink as --work is refused" $? 1
# Hooks are ignored without the switch: tested on test_hook itself, so no
# fetch is ever started.
got=$(env -u GB10_TEST_HOOKS FS_OSRELDATE=1 sh -c '. "$1"; test_hook fetch-sys FS_OSRELDATE fixed' sh "$repo/scripts/lib.sh" 2>"$W/err.nohooks")
[ "$got" = fixed ] && [ ! -s "$W/err.nohooks" ] && ok "test_hook ignores FS_OSRELDATE without GB10_TEST_HOOKS=1" || bad "a hook was honoured without GB10_TEST_HOOKS=1 (got $got)"
got=$(FS_OSRELDATE=1 sh -c '. "$1"; test_hook fetch-sys FS_OSRELDATE fixed' sh "$repo/scripts/lib.sh" 2>"$W/err.hooks")
[ "$got" = 1 ] && has "$W/err.hooks" "test hook FS_OSRELDATE in use" && ok "test_hook honours it with GB10_TEST_HOOKS=1 and says so" || bad "the hook was not honoured with the switch (got $got)"

# 13. The Jenkinsfile: the pre-check message, the fetch, the credential, and
# no remaining dependence on the node's /usr/src.
J=$repo/Jenkinsfile
has "$J" 'is missing: this branch predates the suite runner' && ok "Jenkinsfile: the missing-runner message" || bad "Jenkinsfile missing-runner message"
has "$J" 'tests/run_suites_test.sh scripts/run-suites.sh scripts/fetch-sys.sh tests/fetch-sys_test.sh' && ok "Jenkinsfile: the pre-check names the runner files" || bad "Jenkinsfile pre-check files"
has "$J" "sh 'sh tests/fetch-sys_test.sh'" && ok "Jenkinsfile: this test runs before the real fetch" || bad "Jenkinsfile does not run fetch-sys_test"
has "$J" 'if (rc == 3)' && ok "Jenkinsfile: the credential is bound only on exit 3" || bad "Jenkinsfile exit 3 handling"
has "$J" "credentialsId: 'gh-cloudbsd-src'" && ok "Jenkinsfile: the cloudbsd-src deploy key is bound" || bad "Jenkinsfile credential"
has "$J" 'printed no SYSDIR: refusing to run the suites on a default tree' && ok "Jenkinsfile: an empty SYSDIR stops the run" || bad "Jenkinsfile empty SYSDIR"
has "$J" 'env.SYSDIR' && ok "Jenkinsfile: SYSDIR reaches the suites" || bad "Jenkinsfile SYSDIR"
has "$J" 'no /usr/src/sys on this node' && bad "Jenkinsfile still refuses a node without /usr/src/sys" || ok "Jenkinsfile: no refusal for a node without /usr/src/sys"

echo "failures: $FAILS"
exit "$FAILS"
