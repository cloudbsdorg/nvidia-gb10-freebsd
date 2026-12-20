/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_fake_profile_none.c - the fixtures of the installed library: none.
 * The made-up display is test data (tests/libnvkms/fixtures/
 * nvkms_fake_profiles.c) linked into test builds only, so the fake backend of
 * the installed library has no GPU to report and no version to speak.
 */
#include "nvkms_fake_priv.h"

const nvkms_fake_gpu *const nvkms_fake_gpus = NULL;
const unsigned nvkms_fake_gpu_total = 0;
const char *const nvkms_fake_driver_version = "";
