/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _NVIDIA_CONSOLE_POLICY_H_
#define _NVIDIA_CONSOLE_POLICY_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stddef.h>
#include <stdint.h>
#endif

#define NCP_VERSION_MAJOR	1
#define NCP_VERSION_MINOR	0
#define NCP_VERSION_PATCH	0
#define NCP_VERSION_STRING	"1.0.0"
#define NCP_MODE_DIMENSION_MAX	16384	/* the largest width or height of a requested mode */
#define NCP_MODE_CAP_W		3840	/* auto mode prefers modes up to 4K */
#define NCP_MODE_CAP_H		2160
#define NCP_MAX_HEADS		32	/* head masks are 32 bits */
#define NCP_UINT_DIGITS		10	/* decimal digits of a 32 bit number */
#define NCP_RADIX		10
#define NCP_LOWEST_HEAD_BIT	1U	/* head 0 in a head mask */
#define NCP_PITCH_ALIGN_DEFAULT	256	/* bytes, when the GPU names none */

/* The enable knob: its words, in the order of the _values sysctl. */
enum ncp_enable {
	NCP_ENABLE_OFF,
	NCP_ENABLE_ON
};
#define NCP_ENABLE_VALUES	"off on"
#define NCP_ENABLE_TEXT_SIZE	16	/* far longer than a word, so a long value cannot truncate into one */

enum ncp_mode_kind {
	NCP_MODE_AUTO,
	NCP_MODE_NATIVE,
	NCP_MODE_FIRMWARE,
	NCP_MODE_REQUESTED
};

struct ncp_mode_req {
	enum ncp_mode_kind kind;
	uint32_t w, h;
};

struct ncp_mode {
	uint32_t w, h;
	uint32_t refresh_mhz;
	int valid;
	int preferred;
};

enum ncp_rescan_action {
	NCP_RESCAN_NONE,
	NCP_RESCAN_RETRY,
	NCP_RESCAN_RESTART,
	NCP_RESCAN_DEFER
};

/*
 * What a refused unload replays for one GPU: only work that was lost, that is
 * refused by the closed gate, or queued before the close and skipped while it
 * was closed (the gate's refusal count does not see that), or deferred while a
 * client owned NVKMS.  A GPU that lost nothing is left alone: a rescan
 * restarts the heads.  A reclaim is replayed only while a client holds NVKMS.
 */
#define NCP_REPLAY_NONE		0U
#define NCP_REPLAY_RESCAN	1U
#define NCP_REPLAY_RECLAIM	2U
unsigned int ncp_replay_plan(int have_device, unsigned int yielded,
    int lost_rescan, int lost_reclaim);
enum ncp_rescan_action ncp_rescan_plan(int have_device, int have_pci,
    unsigned int yielded);
int ncp_parse_enable(const char *s, enum ncp_enable *state);
int ncp_parse_mode(const char *s, struct ncp_mode_req *req);
int ncp_choose_mode(const struct ncp_mode_req *req,
    const struct ncp_mode *modes, unsigned int n, int fw_w, int fw_h,
    int is_fw_gpu, unsigned int *idx, const char **why);
int ncp_assign_heads(const uint32_t *head_masks, unsigned int ndisplays,
    unsigned int nheads, int *head_out);
int ncp_connector_name(char *buf, size_t len, const char *type,
    unsigned int physical_index, const char *dp_address);
uint32_t ncp_pitch(uint32_t width, uint32_t bytespp, uint32_t align);

/*
 * The head slots (see nvidia_console_policy.c); ops are the caller's.  The
 * lock is held while park and unpark run, so those two must not sleep (the
 * vt_share ones only set a flag and queue the rebuild).
 */
struct ncp_slots;
struct ncp_slot_ops {
	void	(*lock)(void *ctx);
	void	(*unlock)(void *ctx);
	void	**(*slot)(void *ctx, unsigned int index);
	void	(*park)(void *handle);
	void	(*unpark)(void *handle);
	int	(*unregister)(void *handle, unsigned int index);
};
struct ncp_slots {
	const struct ncp_slot_ops *ops;
	void *ctx;
	unsigned int n;
	int yielded;
};
void ncp_slots_yield(struct ncp_slots *slots);
void ncp_slots_reclaim(struct ncp_slots *slots);
void ncp_slots_attach(struct ncp_slots *slots, unsigned int index, void *handle);
int ncp_slots_retire(struct ncp_slots *slots);

#endif
