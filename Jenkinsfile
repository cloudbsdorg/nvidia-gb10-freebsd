// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// nvidia-gb10-freebsd: the native NVIDIA stack suites (Track #2582, under
// #2228) on a native builder of the chosen architecture.
//
//   ARCH   amd64 -> a freebsd-amd64 node; arm64 -> amp001 (our Ampere Altra,
//          the native arm64 builder). There is no emulated path. The GB10
//          hardware target is the DGX Spark dgx004; it is a test-boot
//          host, not a Jenkins node.
//   BRANCH the branch of this repository to test (checked out here, so the
//          suites that run are the ones on that branch, whichever branch
//          the Jenkinsfile itself was read from).
//   ALLOW_ABSENT  off by default: a suite the tested branch does not carry
//          fails the run. Turn it on for a branch that predates a suite.
//
// Suites: tests/libnvrm_test.sh, tests/libcuda_test.sh,
// tests/libcudart_test.sh and tests/native_tools_kit_test.sh, run by
// scripts/run-suites.sh (its verdict logic is tested by
// tests/run_suites_test.sh). The NVIDIA MIT open-gpu-kernel-modules sources
// are fetched by scripts/fetch-sources.sh (pinned tag and commit in SOURCES,
// checked), and run-suites.sh refuses to start without them.
//
// The kernel sys/ tree the suites compile against is the node's own
// /usr/src/sys when it fits the running kernel, else the commit of
// cloudbsd-src pinned in SOURCES, fetched by scripts/fetch-sys.sh (sys/ only).
// A branch without the runner files fails at once and says so.
//
// Results: results/<suite>.log (the suite's own "ok"/"FAIL" lines) and
// results/summary.json (per suite: status, ok, fail, exit code; plus arch).
// No GitHub Actions: Jenkins is the only runner.
pipeline {
    agent none
    options {
        // Four suites at SUITE_TIMEOUT 1 hour each is 4 hours; the extra hour
        // is the fetch and the checkout. Add a suite, raise this.
        timeout(time: 5, unit: 'HOURS')
        timestamps()
    }
    parameters {
        choice(name: 'ARCH', choices: ['amd64', 'arm64'],
               description: 'Architecture to build and test natively. amd64 runs on a freebsd-amd64 node, arm64 on amp001.')
        string(name: 'BRANCH', defaultValue: 'main',
               description: 'Branch of nvidia-gb10-freebsd to test.')
        booleanParam(name: 'ALLOW_ABSENT', defaultValue: false,
                     description: 'Tolerate a suite the tested branch does not carry yet (recorded absent, never a pass). Off: an absent suite fails the run.')
    }
    stages {
        stage('Suites') {
            agent {
                label "${params.ARCH == 'arm64' ? 'amp001' : 'freebsd-amd64 && warm-objdir'}"
            }
            environment {
                // Per-run scratch under the workspace: never the system /tmp.
                TMPDIR = "${WORKSPACE}/scratch"
                GB10_WORK = "${WORKSPACE}/work"
            }
            steps {
                script {
                    if (!(params.ARCH in ['amd64', 'arm64'])) {
                        error("ARCH must be amd64 or arm64: refused")
                    }
                    if (!(params.BRANCH ==~ /[A-Za-z0-9._\/-]{1,120}/) || params.BRANCH.contains('..')) {
                        error("BRANCH is not a plain branch name: refused")
                    }
                }
                checkout([$class: 'GitSCM',
                          branches: [[name: "refs/heads/${params.BRANCH}"]],
                          userRemoteConfigs: [[url: 'git@github.com:cloudbsdorg/nvidia-gb10-freebsd.git',
                                               credentialsId: 'gh-nvidia-gb10-freebsd']],
                          extensions: [[$class: 'CleanBeforeCheckout']]])
                sh '''
                    set -eu
                    mkdir -p "$TMPDIR" "$GB10_WORK" results
                    for f in tests/run_suites_test.sh scripts/run-suites.sh scripts/fetch-sys.sh tests/fetch-sys_test.sh scripts/build-rm-cores.sh tests/build-rm-cores_test.sh scripts/build-lkpi-refs.sh tests/build-lkpi-refs_test.sh; do
                        [ -f "$f" ] || { echo "$f is missing: this branch predates the suite runner" >&2; exit 1; }
                    done
                    git rev-parse HEAD > results/commit.txt
                    sh scripts/fetch-sources.sh "$GB10_WORK/sources"
                '''
                // The kernel sys/ tree: the node's own /usr/src/sys when it
                // fits, else the pinned one fetched from cloudbsd-src with
                // its read-only deploy key. The log says which was used.
                sh 'sh tests/fetch-sys_test.sh'
                sh 'sh tests/build-rm-cores_test.sh'
                sh 'sh tests/build-lkpi-refs_test.sh'
                script {
                    // Exit 3: the pinned tree is needed and a deploy key is
                    // required. Only then is the credential bound, so a node
                    // that has a fitting tree never needs it.
                    def rc = sh(returnStatus: true,
                                script: 'sh scripts/fetch-sys.sh --work "$GB10_WORK" > "$GB10_WORK/sysdir"')
                    if (rc == 3) {
                        withCredentials([sshUserPrivateKey(credentialsId: 'gh-cloudbsd-src', keyFileVariable: 'GB10_SYS_KEY')]) {
                            sh 'sh scripts/fetch-sys.sh --work "$GB10_WORK" > "$GB10_WORK/sysdir"'
                        }
                    } else if (rc != 0) {
                        error("scripts/fetch-sys.sh failed (exit ${rc}): see its lines above")
                    }
                }
                sh 'sh tests/run_suites_test.sh'
                script {
                    env.SYSDIR = readFile("${env.GB10_WORK}/sysdir").trim()
                    if (!env.SYSDIR) {
                        error("scripts/fetch-sys.sh printed no SYSDIR: refusing to run the suites on a default tree")
                    }
                    echo "SYSDIR for the suites: ${env.SYSDIR}"
                }
                // The RM core objects the native tools kit test links its
                // kernel modules against, built here from the pinned sources
                // (never a stage from another machine).
                sh 'sh scripts/build-rm-cores.sh "$GB10_WORK"'
                sh "sh scripts/run-suites.sh ${params.ALLOW_ABSENT ? '--allow-absent' : ''} ${params.ARCH} results"
            }
            post {
                always {
                    archiveArtifacts artifacts: 'results/**', allowEmptyArchive: true
                }
            }
        }
    }
}
