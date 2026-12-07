/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvuvm_memory.inc - RM-backed memory, channels and the page directory hand-over
 *
 * Part of nv-uvm-interface.c: it is included there, inside the one
 * translation unit, so the state stays static and the module exports the
 * same symbols.
 */

/* CPD-OFF -- RM gpu-ops wrappers of the same shape by design, to the end of this part */
/* ---- 3.3 RM-backed memory ---- */

NV_STATUS nvUvmInterfaceMemoryAllocSys(nvgpuAddressSpaceHandle_t vaSpace, NvLength length,
                                       UvmGpuPointer *gpuPointer, nvgpuAllocInfo_t allocInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_memory_alloc_sys(sp, vaSpace, length, (NvU64 *)gpuPointer, allocInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceMemoryAllocFB(nvgpuAddressSpaceHandle_t vaSpace, NvLength length,
                                      UvmGpuPointer *gpuPointer, nvgpuAllocInfo_t allocInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_memory_alloc_fb(sp, vaSpace, length, (NvU64 *)gpuPointer, allocInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceMemoryFree(nvgpuAddressSpaceHandle_t vaSpace, UvmGpuPointer gpuPointer)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    (void)rm_gpu_ops_memory_free(sp, vaSpace, (NvU64)gpuPointer);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceMemoryCpuMap(nvgpuAddressSpaceHandle_t vaSpace, UvmGpuPointer gpuPointer,
                                     NvLength length, void **cpuPtr, NvU64 pageSize)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_memory_cpu_map(sp, vaSpace, (NvU64)gpuPointer, length, cpuPtr, pageSize);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceMemoryCpuUnMap(nvgpuAddressSpaceHandle_t vaSpace, void *cpuPtr)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    (void)rm_gpu_ops_memory_cpu_ummap(sp, vaSpace, cpuPtr);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceDupAllocation(nvgpuAddressSpaceHandle_t srcVaSpace, NvU64 srcAddress,
                                      nvgpuAddressSpaceHandle_t dstVaSpace, NvU64 dstVaAlignment,
                                      NvU64 *dstAddress)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_dup_allocation(sp, srcVaSpace, srcAddress, dstVaSpace, dstVaAlignment, dstAddress);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

/* ---- 3.4 channels ---- */

NV_STATUS nvUvmInterfaceTsgAllocate(nvgpuAddressSpaceHandle_t vaSpace,
                                    const nvgpuTsgAllocParams_t *allocParams, nvgpuTsgHandle_t *tsg)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_tsg_allocate(sp, vaSpace, allocParams, tsg);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceTsgDestroy(nvgpuTsgHandle_t tsg)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    (void)rm_gpu_ops_tsg_destroy(sp, tsg);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceChannelAllocate(nvgpuTsgHandle_t tsg, const nvgpuChannelAllocParams_t *allocParams,
                                        nvgpuChannelHandle_t *channel, nvgpuChannelInfo_t channelInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_channel_allocate(sp, tsg, allocParams, channel, channelInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceChannelDestroy(nvgpuChannelHandle_t channel)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    (void)rm_gpu_ops_channel_destroy(sp, channel);
    NV_UVM_STACK_EXIT(sp);
}

/* ---- 3.5 page directory hand-over ---- */

NV_STATUS nvUvmInterfaceSetPageDirectory(nvgpuAddressSpaceHandle_t vaSpace, NvU64 physAddress,
                                         unsigned numEntries, NvBool bVidMemAperture, NvU32 pasid,
                                         NvU64 *dmaAddress)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_set_page_directory(sp, vaSpace, physAddress, numEntries, bVidMemAperture, pasid,
                                           dmaAddress);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceUnsetPageDirectory(nvgpuAddressSpaceHandle_t vaSpace)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_unset_page_directory(sp, vaSpace);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceDupAddressSpace(nvgpuDeviceHandle_t device, NvHandle hUserClient, NvHandle hUserVASpace,
                                        nvgpuAddressSpaceHandle_t *vaSpace, nvgpuAddressSpaceInfo_t vaSpaceInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_dup_address_space(sp, device, hUserClient, hUserVASpace, vaSpace, vaSpaceInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}


/* CPD-ON */
