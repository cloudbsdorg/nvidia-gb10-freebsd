/* SPDX-License-Identifier: BSD-3-Clause */
/* The fake nvkms-ioctl.h for seat_policy_test.sh: the seat control ioctl
 * the OS layer of nvidia-modeset.ko carries.
 */
#ifndef _FAKE_NVKMS_IOCTL_H_
#define _FAKE_NVKMS_IOCTL_H_

#define NVKMS_CBSD_SEAT_GRANT		1
#define NVKMS_CBSD_SEAT_REVOKE		2
#define NVKMS_CBSD_SEAT_HAS_GID		0x00000001

struct NvKmsCbsdSeatParams {
	unsigned int op;
	unsigned int uid;
	unsigned int gid;
	unsigned int flags;
};

#endif /* _FAKE_NVKMS_IOCTL_H_ */
