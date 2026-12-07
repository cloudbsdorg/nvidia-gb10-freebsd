/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvuvm_faults.inc - fault buffers, interrupt ownership and user objects
 *
 * Part of nv-uvm-interface.c: it is included there, inside the one
 * translation unit, so the state stays static and the module exports the
 * same symbols.
 */

/* CPD-OFF -- RM gpu-ops wrappers of the same shape by design, to the end of this part */
/* ---- 3.6 fault buffers ---- */

/*
 * nvUvmInterfaceInitFaultInfo - RM allocates and maps the fault buffers;
 * the glue then allocates the two RM stacks the lock-free calls use (02
 * section 6 item 6).  If a stack cannot be had the RM state is torn down
 * again so the caller never sees a half-initialised structure.
 */
NV_STATUS nvUvmInterfaceInitFaultInfo(nvgpuDeviceHandle_t device, nvgpuFaultInfo_t pFaultInfo)
{
    NV_STATUS status;
    nvidia_stack_t *isr_sp = NULL, *isr_bh_sp = NULL;
    NV_UVM_STACK_ENTER(sp);

    status = rm_gpu_ops_init_fault_info(sp, device, pFaultInfo);
    if (status != NV_OK)
        goto out;

    NV_UMA_ZONE_ALLOC_STACK(isr_sp);
    NV_UMA_ZONE_ALLOC_STACK(isr_bh_sp);
    if (isr_sp == NULL || isr_bh_sp == NULL) {
        if (isr_sp != NULL)
            NV_UMA_ZONE_FREE_STACK(isr_sp);
        if (isr_bh_sp != NULL)
            NV_UMA_ZONE_FREE_STACK(isr_bh_sp);
        (void)rm_gpu_ops_destroy_fault_info(sp, device, pFaultInfo);
        status = NV_ERR_NO_MEMORY;
        goto out;
    }
    pFaultInfo->nonReplayable.isr_sp = isr_sp;
    pFaultInfo->nonReplayable.isr_bh_sp = isr_bh_sp;

out:
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceDestroyFaultInfo(nvgpuDeviceHandle_t device, nvgpuFaultInfo_t pFaultInfo)
{
    NV_STATUS status;
    nvidia_stack_t *s;
    NV_UVM_STACK_ENTER(sp);

    s = pFaultInfo->nonReplayable.isr_sp;
    if (s != NULL) {
        NV_UMA_ZONE_FREE_STACK(s);
        pFaultInfo->nonReplayable.isr_sp = NULL;
    }
    s = pFaultInfo->nonReplayable.isr_bh_sp;
    if (s != NULL) {
        NV_UMA_ZONE_FREE_STACK(s);
        pFaultInfo->nonReplayable.isr_bh_sp = NULL;
    }
    status = rm_gpu_ops_destroy_fault_info(sp, device, pFaultInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

/* lock free: the pre-allocated stacks, no allocation, no RM locks inside */
NV_STATUS nvUvmInterfaceHasPendingNonReplayableFaults(nvgpuFaultInfo_t pFaultInfo, NvBool *hasPending)
{
    nvidia_stack_t *sp = pFaultInfo->nonReplayable.isr_sp;

    if (sp == NULL)
        return NV_ERR_INVALID_STATE;
    return rm_gpu_ops_has_pending_non_replayable_faults(sp, pFaultInfo, hasPending);
}

NV_STATUS nvUvmInterfaceGetNonReplayableFaults(nvgpuFaultInfo_t pFaultInfo, void *pFaultBuffer, NvU32 *numFaults)
{
    nvidia_stack_t *sp = pFaultInfo->nonReplayable.isr_bh_sp;

    if (sp == NULL)
        return NV_ERR_INVALID_STATE;
    return rm_gpu_ops_get_non_replayable_faults(sp, pFaultInfo, pFaultBuffer, numFaults);
}

NV_STATUS nvUvmInterfaceFlushReplayableFaultBuffer(nvgpuFaultInfo_t pFaultInfo, NvBool bCopyAndFlush)
{
    nvidia_stack_t *sp = pFaultInfo->nonReplayable.isr_bh_sp;

    if (sp == NULL)
        return NV_ERR_INVALID_STATE;
    return rm_gpu_ops_flush_replayable_fault_buffer(sp, pFaultInfo, bCopyAndFlush);
}

NV_STATUS nvUvmInterfaceTogglePrefetchFaults(nvgpuFaultInfo_t pFaultInfo, NvBool bEnable)
{
    nvidia_stack_t *sp = pFaultInfo->nonReplayable.isr_bh_sp;

    if (sp == NULL)
        return NV_ERR_INVALID_STATE;
    return rm_gpu_ops_toggle_prefetch_faults(sp, pFaultInfo, bEnable);
}

NV_STATUS nvUvmInterfaceReportNonReplayableFault(nvgpuDeviceHandle_t device, const void *pFaultPacket)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_report_non_replayable_fault(sp, device, pFaultPacket);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

/* ---- 3.7 interrupt ownership ---- */

NV_STATUS nvUvmInterfaceOwnPageFaultIntr(nvgpuDeviceHandle_t device, NvBool bOwnInterrupts)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_own_page_fault_intr(sp, device, bOwnInterrupts);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceServiceDeviceInterruptsRM(nvgpuDeviceHandle_t device)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_service_device_interrupts_rm(sp, device);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

/* ---- 3.8 user objects ---- */

NV_STATUS nvUvmInterfaceRetainChannel(nvgpuAddressSpaceHandle_t vaSpace, NvHandle hClient, NvHandle hChannel,
                                      void **retainedChannel, nvgpuChannelInstanceInfo_t channelInstanceInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_retain_channel(sp, vaSpace, hClient, hChannel, retainedChannel, channelInstanceInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceReleaseChannel(void *retainedChannel)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    rm_gpu_ops_release_channel(sp, retainedChannel);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceGetChannelResourcePtes(nvgpuAddressSpaceHandle_t vaSpace, NvP64 resourceDescriptor,
                                               NvU64 offset, NvU64 size,
                                               nvgpuExternalMappingInfo_t pExternalMappingInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_get_channel_resource_ptes(sp, vaSpace, resourceDescriptor, offset, size,
                                                  pExternalMappingInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceBindChannelResources(void *retainedChannel,
                                             nvgpuChannelResourceBindParams_t channelResourceBindParams)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_bind_channel_resources(sp, retainedChannel, channelResourceBindParams);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceStopChannel(void *retainedChannel, NvBool bImmediate)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    rm_gpu_ops_stop_channel(sp, retainedChannel, bImmediate);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceDupMemory(nvgpuDeviceHandle_t device, NvHandle hClient, NvHandle hPhysMemory,
                                  NvHandle *hDupMemory, nvgpuMemoryInfo_t pGpuMemoryInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_dup_memory(sp, device, hClient, hPhysMemory, hDupMemory, pGpuMemoryInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceFreeDupedHandle(nvgpuDeviceHandle_t device, NvHandle hPhysHandle)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_free_duped_handle(sp, device, hPhysHandle);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceGetExternalAllocPtes(nvgpuAddressSpaceHandle_t vaSpace, NvHandle hDupedMemory,
                                             NvU64 offset, NvU64 size,
                                             nvgpuExternalMappingInfo_t pExternalMappingInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_get_external_alloc_ptes(sp, vaSpace, hDupedMemory, offset, size, pExternalMappingInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}


/* CPD-ON */
