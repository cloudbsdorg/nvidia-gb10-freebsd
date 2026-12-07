/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_drm_seat_own_harness.c - user-space harness for the display
 * ownership of nvidia-drm.ko (Track #2375).
 *
 * The real master_set, master_drop and ownership code is cut out of the
 * patched nvidia-drm-drv.c by tests/drm_seat_own_test.sh (spans.inc) and
 * compiled here against fakes of the DRM core and of the NVKMS KAPI table.
 * Two kinds of scenario run:
 *
 *   C*  characterization: what a caller the seat allows sees today.  They
 *       pass on the code before the change (ownership taken at master_set)
 *       and after it (ownership taken by the first permitted display write).
 *   N*  the new rules: master_set takes nothing, a caller the seat refuses
 *       takes nothing, a revoke gives the display up, and a revoke that runs
 *       between the seat answer and the grab does not leave it owned.
 *
 * The harness is built with NV_HARNESS_NEW when the extracted code has the
 * new functions; the N* scenarios exist only then.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvkms-kapi.h"
#include "nvidia-drm-ioctl.h"
#include "nv_drm_seat.h"

/* ------------------------------------------------------------------ */
/* fakes of the DRM core and of the driver structures                  */
/* ------------------------------------------------------------------ */

#define NV_TRUE  1
#define NV_FALSE 0
#undef EINVAL
#define EINVAL 22

struct mutex {
	int locked;
	int violations;
};

struct drm_mode_config {
	void *acquire_ctx;
};

struct drm_file {
	int is_master;
};

struct nv_drm_device;

struct drm_device {
	struct drm_mode_config mode_config;
	struct nv_drm_device *nv_dev;
};

struct nv_drm_device {
	struct drm_device *dev;
	struct NvKmsKapiDevice *pDevice;
	struct mutex cbsdOwnLock;
	NvBool cbsdOwnsModeset;
	NvU32 cbsdOwnEpoch;
	NvBool hasFramebufferConsole;
};

#define to_nv_device(d) ((d)->nv_dev)

static void mutex_lock(struct mutex *m)
{
	if (m->locked)
		m->violations++;
	m->locked = 1;
}

static void mutex_unlock(struct mutex *m)
{
	if (!m->locked)
		m->violations++;
	m->locked = 0;
}

/* The seat is asked once before the grab and once after it. */
#define SEAT_ASKS_AROUND_GRAB 2

/* What the harness counts. */
static struct {
	int grabs;
	int releases;
	int disables;
	int modeset_locked;
	int log_errors;
	int log_warns;
	int revoke_permissions;
	int revoke_sub_ownership;
	int reset_input_colorspace;
	int seat_asked[NVKMS_KAPI_CBSD_SEAT_OP_COUNT];
	int grab_without_lock;
	int release_without_lock;
	int disable_without_lock;
	int modeset_lock_held_while_taking_own_lock;
} cnt;

static struct nv_drm_device *the_dev;

static int fake_seat_answer[NVKMS_KAPI_CBSD_SEAT_OP_COUNT];
static int fake_seat_flip_after_grab;	/* the seat revokes between the check and the grab */
static int fake_grab_result;
static int fake_master;
static int fake_disable_result;
static int owned_by_nvkms;
static NvU32 fake_epoch;	/* the epoch of the seat grant now */

static NvU32
fake_seat_epoch(void)
{
	return fake_epoch;
}

static NvBool
fake_seat_allowed(enum NvKmsKapiCbsdSeatOp op)
{
	cnt.seat_asked[op]++;
	return fake_seat_answer[op];
}

static NvBool
fake_grab(struct NvKmsKapiDevice *d)
{
	(void)d;
	cnt.grabs++;
	if (!the_dev->cbsdOwnLock.locked)
		cnt.grab_without_lock++;
	if (fake_grab_result)
		owned_by_nvkms = 1;
	if (fake_seat_flip_after_grab) {
		/* the seat daemon revokes now: the callback runs and finds nothing held yet */
		fake_seat_answer[NVKMS_KAPI_CBSD_SEAT_OP_MASTER] = 0;
		fake_seat_answer[NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE] = 0;
		fake_epoch++;	/* the revoke moved the epoch */
	}
	return fake_grab_result;
}

static void
fake_release(struct NvKmsKapiDevice *d)
{
	(void)d;
	cnt.releases++;
	if (!the_dev->cbsdOwnLock.locked)
		cnt.release_without_lock++;
	owned_by_nvkms = 0;
}

static struct NvKmsKapiFunctionsTable fake_table;
static struct NvKmsKapiFunctionsTable *nvKms = &fake_table;

static void
drm_modeset_lock_all(struct drm_device *dev)
{
	(void)dev;
	cnt.modeset_locked++;
}

static void
drm_modeset_unlock_all(struct drm_device *dev)
{
	(void)dev;
	cnt.modeset_locked--;
}

static int
nv_drm_atomic_helper_disable_all(struct drm_device *dev, void *ctx)
{
	(void)dev;
	(void)ctx;
	cnt.disables++;
	if (!the_dev->cbsdOwnLock.locked)
		cnt.disable_without_lock++;
	return fake_disable_result;
}

static bool
drm_is_current_master(struct drm_file *file)
{
	(void)file;
	return fake_master;
}

#define NV_DRM_DEV_LOG_ERR(nv_dev, ...)  do { (void)(nv_dev); cnt.log_errors++; } while (0)
#define NV_DRM_DEV_LOG_WARN(nv_dev, ...) do { (void)(nv_dev); cnt.log_warns++; } while (0)

static int
nv_drm_revoke_modeset_permission(struct drm_device *dev, struct drm_file *filep, int x)
{
	(void)dev; (void)filep; (void)x;
	cnt.revoke_permissions++;
	return 0;
}

static int
nv_drm_revoke_sub_ownership(struct drm_device *dev)
{
	(void)dev;
	cnt.revoke_sub_ownership++;
	return 0;
}

static int
nv_drm_reset_input_colorspace(struct drm_device *dev)
{
	(void)dev;
	cnt.reset_input_colorspace++;
	return 0;
}

/* the code under test */
#include "spans.inc"

/* ------------------------------------------------------------------ */
/* scenarios                                                           */
/* ------------------------------------------------------------------ */

static int failures;
static int checks;

#define CHECK(cond, msg) do {						\
	checks++;							\
	if (!(cond)) {							\
		fprintf(stderr, "FAIL line %d: %s\n", __LINE__, msg);	\
		failures++;						\
	}								\
} while (0)

static struct drm_device dev;
static struct nv_drm_device nvdev;
static struct drm_file file;

static void
setup(int seat_allows)
{
	memset(&cnt, 0, sizeof(cnt));
	memset(&nvdev, 0, sizeof(nvdev));
	memset(&dev, 0, sizeof(dev));
	memset(&file, 0, sizeof(file));
	memset(fake_seat_answer, 0, sizeof(fake_seat_answer));
	fake_table.cbsdSeatAllowed = fake_seat_allowed;
	fake_table.cbsdSeatEpoch = fake_seat_epoch;
	fake_epoch = 1;
	fake_table.grabOwnership = fake_grab;
	fake_table.releaseOwnership = fake_release;
	fake_seat_answer[NVKMS_KAPI_CBSD_SEAT_OP_MASTER] = seat_allows;
	fake_seat_answer[NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE] = seat_allows;
	fake_seat_answer[NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE] = seat_allows;
	fake_seat_answer[NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ] = seat_allows;
	fake_seat_flip_after_grab = 0;
	fake_grab_result = NV_TRUE;
	fake_master = 1;
	fake_disable_result = 0;
	owned_by_nvkms = 0;
	dev.nv_dev = &nvdev;
	nvdev.dev = &dev;
	nvdev.pDevice = (struct NvKmsKapiDevice *)&nvdev;
	the_dev = &nvdev;
}

/* one display write by the caller of the current ioctl */
static void
display_write(unsigned int cmd)
{
#ifdef NV_HARNESS_NEW
	nv_drm_cbsd_take_display(&dev, &file, cmd);
#else
	(void)cmd;	/* the display was taken when the file became master */
#endif
}

static void
become_master(void)
{
	nv_drm_master_set(&dev, &file, false);
}

/* C1/C3: the seat allows the caller (the granted session, root) */
static void
characterize_allowed(const char *who)
{
	setup(1);
	become_master();
	display_write(DRM_IOCTL_MODE_ATOMIC);
	CHECK(owned_by_nvkms == 1, who);
	CHECK(nvdev.pDevice != NULL, who);
	nv_drm_master_drop(&dev, &file);
	CHECK(owned_by_nvkms == 0, who);
	CHECK(cnt.disables == 1, who);
	CHECK(cnt.releases == 1, who);
	CHECK(cnt.revoke_permissions == 1 && cnt.revoke_sub_ownership == 1, who);
	CHECK(cnt.reset_input_colorspace == 0, who);
	CHECK(cnt.modeset_locked == 0, who);
	CHECK(nvdev.cbsdOwnLock.violations == 0, who);
}

/* C2: the device drives the firmware console framebuffer: no grab, colorspace reset */
static void
characterize_framebuffer_console(void)
{
	setup(1);
	nvdev.hasFramebufferConsole = NV_TRUE;
	become_master();
	display_write(DRM_IOCTL_MODE_ATOMIC);
	CHECK(cnt.grabs == 0, "a device that owns the display for the console never grabs");
	nv_drm_master_drop(&dev, &file);
	CHECK(cnt.reset_input_colorspace == 1, "the console path resets the input colorspace");
	CHECK(cnt.releases == 0 && cnt.disables == 0, "and releases nothing");
}

#ifdef NV_HARNESS_NEW
/* The epoch of the grant: a notice of an earlier grant leaves the display alone. */
static void
epoch_rules(void)
{
	/* N3b: a notice of an earlier epoch is about an earlier grant and leaves the display alone */
	setup(1);
	become_master();
	display_write(DRM_IOCTL_MODE_SETCRTC);
	CHECK(nvdev.cbsdOwnEpoch == fake_epoch, "the display records the epoch read after the grab");
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch);
	CHECK(owned_by_nvkms == 1 && cnt.releases == 0, "a notice of the epoch the display was taken at is stale");
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch - 1);
	CHECK(owned_by_nvkms == 1 && cnt.releases == 0, "a notice of an earlier epoch is stale");
	CHECK(cnt.revoke_sub_ownership == 0, "a stale notice leaves the sub-ownership alone");

	/* N3c: a late notice of session A's revoke does not release session B's display */
	setup(1);
	become_master();
	display_write(DRM_IOCTL_MODE_SETCRTC);
	fake_epoch++;					/* the seat revokes A: epoch 2 */
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch);
	CHECK(owned_by_nvkms == 0, "the revoke of A released the display");
	fake_epoch++;					/* the seat grants B: epoch 3 */
	display_write(DRM_IOCTL_MODE_SETCRTC);
	CHECK(owned_by_nvkms == 1 && nvdev.cbsdOwnEpoch == fake_epoch, "B took the display at the new epoch");
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch - 1);	/* A's notice, late */
	CHECK(owned_by_nvkms == 1 && cnt.releases == 1, "the late notice of A does not release B's display");
	fake_epoch++;					/* the seat revokes B */
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch);
	CHECK(owned_by_nvkms == 0, "the revoke of B releases it");

}

static void
new_rules(void)
{
	/* N1: becoming master takes nothing, for anybody */
	setup(1);
	become_master();
	CHECK(cnt.grabs == 0 && owned_by_nvkms == 0, "master_set takes no ownership");
	CHECK(nvdev.cbsdOwnsModeset == NV_FALSE, "and sets no flag");

	/* N2: a caller the seat refuses takes nothing, whatever it sends */
	setup(0);
	become_master();
	display_write(DRM_IOCTL_MODE_ATOMIC);
	display_write(DRM_IOCTL_MODE_CREATE_LEASE);
	CHECK(cnt.grabs == 0 && owned_by_nvkms == 0, "a refused caller never grabs");
	nv_drm_master_drop(&dev, &file);
	CHECK(cnt.releases == 0 && cnt.disables == 0, "and its drop of master releases nothing");

	/* N3: a revoke gives the display up once, and a second revoke does nothing */
	setup(1);
	become_master();
	display_write(DRM_IOCTL_MODE_SETCRTC);
	CHECK(owned_by_nvkms == 1, "the first permitted write takes the display");
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch + 1);
	CHECK(owned_by_nvkms == 0 && cnt.releases == 1 && cnt.disables == 1,
	    "a revoke blanks the heads and releases ownership");
	CHECK(cnt.revoke_sub_ownership == 1, "a revoke takes sub-ownership back first");
	CHECK(nvdev.cbsdOwnsModeset == NV_FALSE, "and clears the flag");
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch + 1);
	CHECK(cnt.releases == 1 && cnt.disables == 1, "a second revoke releases nothing");
	nv_drm_master_drop(&dev, &file);
	CHECK(cnt.releases == 1, "the master drop after a revoke releases nothing either");

	epoch_rules();

	/* N4: a revoke between the seat answer and the grab: the second answer gives it back */
	setup(1);
	fake_seat_flip_after_grab = 1;
	become_master();
	display_write(DRM_IOCTL_MODE_PAGE_FLIP);
	CHECK(cnt.grabs == 1, "the grab ran (the first answer was yes)");
	CHECK(owned_by_nvkms == 0 && cnt.releases == 1, "the second answer gives the display back");
	CHECK(nvdev.cbsdOwnsModeset == NV_FALSE, "and the flag is clear");
	CHECK(cnt.seat_asked[NVKMS_KAPI_CBSD_SEAT_OP_MASTER] == SEAT_ASKS_AROUND_GRAB, "the seat was asked before and after the grab");

	/* N5: a grab the core refuses is logged and leaves no flag */
	setup(1);
	fake_grab_result = NV_FALSE;
	display_write(DRM_IOCTL_MODE_ATOMIC);
	CHECK(cnt.grabs == 1 && cnt.log_errors == 1, "a refused grab is logged once");
	CHECK(nvdev.cbsdOwnsModeset == NV_FALSE, "and leaves no flag");
	fake_grab_result = NV_TRUE;
	display_write(DRM_IOCTL_MODE_ATOMIC);
	CHECK(owned_by_nvkms == 1, "the next write tries again");

	/* N6: a second permitted write does not grab twice */
	setup(1);
	display_write(DRM_IOCTL_MODE_ATOMIC);
	display_write(DRM_IOCTL_MODE_CURSOR);
	CHECK(cnt.grabs == 1, "the display is taken once");

	/* N7: a file that is not DRM master takes nothing (a lessee) */
	setup(1);
	fake_master = 0;
	display_write(DRM_IOCTL_MODE_ATOMIC);
	CHECK(cnt.grabs == 0, "a file that is not master takes nothing");

	/* N8: the console framebuffer device never grabs */
	setup(1);
	nvdev.hasFramebufferConsole = NV_TRUE;
	display_write(DRM_IOCTL_MODE_ATOMIC);
	CHECK(cnt.grabs == 0, "a device that owns the display for the console never grabs lazily");

	/* N9: no NVKMS device, nothing to grab */
	setup(1);
	nvdev.pDevice = NULL;
	display_write(DRM_IOCTL_MODE_ATOMIC);
	CHECK(cnt.grabs == 0, "without an NVKMS device nothing is grabbed");

	/* N10: delegations take the display, reads and unknown commands do not */
	setup(1);
	display_write(DRM_IOCTL_NVIDIA_GRANT_PERMISSIONS);
	CHECK(cnt.grabs == 1, "a delegation takes the display");
	setup(1);
	display_write(DRM_IOCTL_NVIDIA_GET_CRTC_CRC32);
	display_write(DRM_IOCTL_SET_MASTER);
	display_write(DRM_IOCTL_MODE_GETRESOURCES);
	CHECK(cnt.grabs == 0, "a read of the scanout, SET_MASTER and a query take nothing");

	/* the ownership calls always run under the ownership lock; no lock is left behind */
	setup(1);
	display_write(DRM_IOCTL_MODE_ATOMIC);
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch + 1);
	display_write(DRM_IOCTL_MODE_ATOMIC);
	nv_drm_master_drop(&dev, &file);
	CHECK(cnt.grab_without_lock == 0 && cnt.release_without_lock == 0 && cnt.disable_without_lock == 0,
	    "every ownership call runs under cbsdOwnLock");
	CHECK(nvdev.cbsdOwnLock.violations == 0 && nvdev.cbsdOwnLock.locked == 0,
	    "the ownership lock is balanced");
	CHECK(cnt.modeset_locked == 0, "the modeset locks are balanced");

	/* a failed blank still releases the display */
	setup(1);
	fake_disable_result = -EINVAL;
	display_write(DRM_IOCTL_MODE_ATOMIC);
	nv_drm_cbsd_seat_revoked(&nvdev, fake_epoch + 1);
	CHECK(cnt.log_errors == 1 && owned_by_nvkms == 0, "a blank that fails is logged and the display is released anyway");
}
#endif

int
main(void)
{
	characterize_allowed("the granted session");
	characterize_allowed("root");
	characterize_framebuffer_console();
#ifdef NV_HARNESS_NEW
	new_rules();
#endif
	if (failures != 0) {
		printf("drm seat own harness: %d of %d checks failed\n", failures, checks);
		return 1;
	}
	printf("drm seat own harness: %d checks passed\n", checks);
	return 0;
}
