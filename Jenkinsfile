// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// nvidia-gb10-freebsd: the native NVIDIA stack suites (Track #2582, under
// #2228) on a native builder of the chosen architecture.
//
//   ARCH   amd64 -> a freebsd-amd64 node; arm64 -> amp001 (our Ampere Altra,
//          the native arm64 builder). There is no emulated path.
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
                    [ -d /usr/src/sys ] || { echo "no /usr/src/sys on this node" >&2; exit 1; }
                    git rev-parse HEAD > results/commit.txt
                    sh scripts/fetch-sources.sh "$GB10_WORK/sources"
                '''
                sh 'sh tests/run_suites_test.sh'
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
