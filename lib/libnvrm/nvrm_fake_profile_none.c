/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_profile_none.c - the table of fake profiles of the installed
 * library: empty.  The made-up profiles are test data (tests/libnvrm/fixtures/
 * nvrm_fake_profiles.c) linked into test builds only, so a fake backend of
 * the installed library has no GPU to report: NVRM_FAKE_PROFILE names no
 * profile and the backend refuses it.
 */
#include "nvrm_fake_priv.h"

const fake_profile *const nvrm_fake_profiles = NULL;
const unsigned nvrm_fake_profile_total = 0;
const char *const nvrm_fake_profile_default = "";
