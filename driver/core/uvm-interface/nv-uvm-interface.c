/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nv-uvm-interface.c - the UVM interface of NVIDIA's FreeBSD kernel glue
 * (uvm-spec r1, 02-rm-interface.md section 6).  nvidia.ko exports every
 * nvUvmInterface* function defined here (patches/freebsd/core/01-os-layer.diff,
 * EXPORT_SYMS) and nvidia-uvm.ko links against them.
 *
 * Three kinds of function live here:
 *
 *   1. wrappers: allocate an RM stack from the glue's UMA zone, call the
 *      RM gpu-ops function the core already contains, free the stack and
 *      return its status;
 *   2. glue-level entry points: the RM session's platform info, the
 *      callback table (install, remove with a wait for in-flight
 *      callbacks), GPU lookup by UUID with an open-reference on the
 *      device and RM's external-kernel-client count;
 *   3. hooks for the rest of the OS layer: the interrupt top half that
 *      nvidia_intr() calls BEFORE rm_isr(), the hook RM itself calls to
 *      schedule UVM's interrupt service (nv_schedule_uvm_isr), suspend and
 *      resume, and the P2P drain and resume notifications.
 *
 * Locking.  nv_uvm_mtx (MTX_DEF) protects the callback table and the
 * registered-GPU table and is held only briefly; it is taken from the
 * interrupt thread (nvidia_intr runs in an ithread, never in a filter), so
 * a default mutex is right.  A callback runs outside the mutex, counted in
 * nv_uvm_inflight, so deregistration can wait for the last one.
 * nv_uvm_reg_sx serialises RegisterGpu/UnregisterGpu, which call into RM
 * and sleep.
 *
 * GC6 (deep idle) blocking: NVIDIA's FreeBSD OS layer has no runtime power
 * management (nvidia_subr.c never initialises RM's dynamic power
 * management), so a GPU stays powered while a device reference is held;
 * the open reference RegisterGpu takes is that block.
 *
 * Register windows handed to UVM (fault GET/PUT, interrupt registers,
 * doorbells, channel RAM, the GPU time registers) are mapped by RM through
 * os_map_kernel_space(), which on arm64 applies the port's BAR policy
 * (driver/core/memattr/nv_memattr.h): Device-nGnRE, as 02 section 6 item 7
 * requires.  Nothing here maps registers itself.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sx.h>

#include "os-interface.h"
#include "nv.h"
#include "nv-freebsd.h"
#include "nv-uvm-interface.h"

/* a GPU UVM has registered: the device and the UUID RM reported for it */
struct nv_uvm_gpu {
    nv_state_t *nv;
    NvProcessorUuid uuid;
    NvU32 refs;
};

static struct mtx nv_uvm_mtx;
static struct sx nv_uvm_reg_sx;
static nv_uvm_events_t nv_uvm_ops;
static NvBool nv_uvm_ops_installed;
static volatile u_int nv_uvm_inflight;
static struct nv_uvm_gpu nv_uvm_gpus[NV_MAX_DEVICES];

/*
 * Every wrapper below follows one shape: allocate a stack (M_WAITOK: all of
 * them run in thread context), call, free.  NV_UMA_ZONE_ALLOC_STACK leaves
 * NULL only when the zone is gone, which cannot happen while nvidia.ko is
 * loaded, but the check keeps the "fail closed" shape the rest of the OS
 * layer uses.
 */
#define NV_UVM_STACK_ENTER(sp)                                           \
    nvidia_stack_t *sp;                                                  \
    NV_UMA_ZONE_ALLOC_STACK(sp);                                         \
    if ((sp) == NULL)                                                    \
        return NV_ERR_NO_MEMORY

#define NV_UVM_STACK_ENTER_VOID(sp)                                      \
    nvidia_stack_t *sp;                                                  \
    NV_UMA_ZONE_ALLOC_STACK(sp);                                         \
    if ((sp) == NULL)                                                    \
        return

#define NV_UVM_STACK_EXIT(sp) NV_UMA_ZONE_FREE_STACK(sp)

/*
 * The parts of this file, one concern each.  They are included here, in
 * order, because the state above is static and shared by all of them.
 */
#include "nvuvm_hooks.inc"
#include "nvuvm_session.inc"
#include "nvuvm_memory.inc"
#include "nvuvm_faults.inc"
#include "nvuvm_peers.inc"
