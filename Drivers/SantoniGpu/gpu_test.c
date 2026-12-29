//
// gpu_test.c — Stage 1 Adreno 505 Hardware Bring-Up & Live PM4 IB1 Execution Tester (v1.0.2)
//

#include <windows.h>
#include <stdio.h>
#include "SantoniGpu.h"

static ULONG Pm4Parity(ULONG Val)
{
    return (0x9669UL >> (0xFUL & (Val ^ (Val >> 4) ^ (Val >> 8) ^ (Val >> 12) ^
                                  (Val >> 16) ^ (Val >> 20) ^ (Val >> 24) ^ (Val >> 28)))) & 1UL;
}

static ULONG Pkt7(UCHAR Opcode, ULONG Cnt)
{
    return 0x70000000UL | (Cnt & 0x7FFFUL) | (Pm4Parity(Cnt) << 15) |
           (((ULONG)Opcode & 0x7FUL) << 16) | (Pm4Parity(Opcode) << 23);
}

int main(void)
{
    printf("=== Santoni Adreno 505 GPU Bring-Up Tester (v1.0.2) ===\n\n");

    HANDLE h = CreateFileW(SANTONI_GPU_WIN32_NAME, GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        printf("[FAIL] Cannot open \\\\.\\SantoniGpu (err=%lu)\n", GetLastError());
        return 1;
    }

    SANTONI_GPU_INFO info;
    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_SANTONI_GPU_GET_INFO, NULL, 0, &info, sizeof(info), &ret, NULL)) {
        printf("[FAIL] IOCTL_SANTONI_GPU_GET_INFO failed (err=%lu)\n", GetLastError());
        CloseHandle(h);
        return 1;
    }

    printf("Version/Stage : 0x%08lX | Stage %lu / 7 (Err=%lu) | SmmuMode=%lu\n",
           info.Version, info.Stage, info.LastError, info.SmmuModeUsed);
    printf("GCC GDSC/Clks : CX=%08lX GX=%08lX CLAMP=%08lX->%08lX GFX3D=%08lX AHB=%08lX\n",
           info.GccCxGdsc, info.GccGxGdsc, info.GccClampIoBefore, info.GccClampIoAfter, info.GccGfx3dCbcr, info.GccAhbCbcr);
    printf("GCC BIMC/SMMU : BGfx=%08lX BGpu=%08lX Tmr=%08lX Vote=%08lX TBU=%08lX TCU=%08lX ATCU=%08lX CFG=%08lX GTCU=%08lX\n",
           info.GccBimcGfxCbcr, info.GccBimcGpuCbcr, info.GccTimerCbcr, info.GccSmmuVote,
           info.GccGfxTbuCbcr, info.GccGfxTcuCbcr, info.GccApssTcuCbcr, info.GccSmmuCfgCbcr, info.GccGtcuAhbCbcr);
    printf("SMMU Global   : IDR0=%08lX IDR1=%08lX IDR2=%08lX CR0=%08lX->%08lX GFSR=%08lX SYNR0=%08lX\n",
           info.SmmuIdr0, info.SmmuIdr1, info.SmmuIdr2, info.SmmuCr0Before, info.SmmuCr0After, info.SmmuGfsr, info.SmmuGfsynr0);
    printf("SMMU CB0/Ctrl : MICRO=%08lX->%08lX SMR0=%08lX S2CR0=%08lX CBAR0=%08lX CBA2R0=%08lX\n",
           info.SmmuMicroCtrlBefore, info.SmmuMicroCtrlAfter, info.SmmuSmr0, info.SmmuS2cr0, info.SmmuCbar0, info.SmmuCba2r0);
    printf("SMMU CB0 Live : SCTLR=%08lX FSR=%08lX SYNR0=%08lX FAR=0x%llX ATS_PAR=0x%llX\n",
           info.SmmuCb0Sctlr, info.SmmuCb0Fsr, info.SmmuCb0Fsynr0, info.SmmuCb0Far, info.SmmuAtsPar);
    printf("AlwaysOn/VBIF : delta=%llu | VBIF_VER=0x%08lX | SECVID_CFG=%08lX TRUST=%08lX->%08lX\n",
           info.AlwaysOnAfter - info.AlwaysOnBefore, info.VbifVersion, info.SecvidTrustConfig,
           info.SecvidTrustBefore, info.SecvidTrustAfter);
    printf("DMA PhysAddrs : PM4=0x%llX (%lu B) PFP=0x%llX (%lu B) RB=0x%llX MP=0x%llX\n",
           info.Pm4FwPa, info.Pm4FwSize, info.PfpFwPa, info.PfpFwSize, info.RbPa, info.MemPtrsPa);
    printf("RBBM / CP     : STAT=%08lX STAT3=%08lX INT0=%08lX AHBERR=%08lX CPINT=%08lX HWFLT=%08lX PROT=%08lX\n",
           info.RbbmStatus, info.RbbmStatus3, info.RbbmInt0Status, info.RbbmAhbErrStatus,
           info.CpIntStatus, info.CpHwFault, info.CpProtectStatus);
    printf("CP Ptrs/PC    : ME_CNTL_INIT=%08lX RPTR=%lu WPTR=%lu PFP_PC=%08lX ME_PC=%08lX\n",
           info.CpMeCntlBefore, info.CpRbRptr, info.CpRbWptr, info.CpPfpStat0, info.CpMeStat0);
    printf("Kernel Test   : Expected=0x%08lX Actual=0x%08lX Fence=%lu\n\n",
           info.SelfTestExpected, info.SelfTestActual, info.SelfTestFence);

    if (info.Stage < 7) {
        printf("[!] GPU did not reach Stage 7 yet. Send a photo of the output above!\n");
        CloseHandle(h);
        return 2;
    }

    printf("[PASS] KERNEL SELF-TEST PASSED! Adreno 505 is ALIVE and executing PM4 DMA!\n\n");
    printf("--- Testing User-Space BO Alloc + PM4 IB1 Execution ---\n");

    SANTONI_GPU_BO_ALLOC_REQ aReq = { 4096, 0, 0 };
    SANTONI_GPU_BO_ALLOC_RSP ibBo = { 0 }, dstBo = { 0 };
    if (!DeviceIoControl(h, IOCTL_SANTONI_GPU_BO_ALLOC, &aReq, sizeof(aReq), &ibBo, sizeof(ibBo), &ret, NULL) ||
        !DeviceIoControl(h, IOCTL_SANTONI_GPU_BO_ALLOC, &aReq, sizeof(aReq), &dstBo, sizeof(dstBo), &ret, NULL)) {
        printf("[FAIL] BO allocation failed (err=%lu)\n", GetLastError());
        CloseHandle(h);
        return 3;
    }
    printf("IB1 BO : handle=%lu iova=0x%llX cpu=0x%llX\n", ibBo.Handle, ibBo.GpuIova, ibBo.CpuUserVa);
    printf("DST BO : handle=%lu iova=0x%llX cpu=0x%llX\n", dstBo.Handle, dstBo.GpuIova, dstBo.CpuUserVa);

    volatile ULONG *ib  = (volatile ULONG *)(ULONG_PTR)ibBo.CpuUserVa;
    volatile ULONG *dst = (volatile ULONG *)(ULONG_PTR)dstBo.CpuUserVa;
    dst[0] = 0x11111111UL;
    dst[1] = 0x22222222UL;

    ib[0] = Pkt7(0x3D, 4); // CP_MEM_WRITE
    ib[1] = (ULONG)(dstBo.GpuIova & 0xFFFFFFFFULL);
    ib[2] = (ULONG)(dstBo.GpuIova >> 32);
    ib[3] = 0xDEADBEEFUL;
    ib[4] = 0x1337CAFEUL;

    SANTONI_GPU_SUBMIT_REQ sReq;
    ZeroMemory(&sReq, sizeof(sReq));
    sReq.NrCmds = 1;
    sReq.Cmds[0].Iova     = ibBo.GpuIova;
    sReq.Cmds[0].SizeDw   = 5;
    sReq.Cmds[0].BoHandle = ibBo.Handle;

    SANTONI_GPU_SUBMIT_RSP sRsp = { 0 };
    if (!DeviceIoControl(h, IOCTL_SANTONI_GPU_SUBMIT, &sReq, sizeof(sReq), &sRsp, sizeof(sRsp), &ret, NULL)) {
        printf("[FAIL] Submit failed (err=%lu)\n", GetLastError());
        CloseHandle(h);
        return 4;
    }

    SANTONI_GPU_WAIT_FENCE_REQ wReq = { sRsp.Fence, 1000 };
    if (!DeviceIoControl(h, IOCTL_SANTONI_GPU_WAIT_FENCE, &wReq, sizeof(wReq), NULL, 0, &ret, NULL)) {
        printf("[FAIL] WaitFence(%lu) timed out (err=%lu)\n", sRsp.Fence, GetLastError());
    } else {
        printf("IB1 Fence %lu completed! dst[0]=0x%08lX dst[1]=0x%08lX\n", sRsp.Fence, dst[0], dst[1]);
        if (dst[0] == 0xDEADBEEFUL && dst[1] == 0x1337CAFEUL) {
            printf("\n*** 100%% SUCCESS! USER-SPACE PM4 IB1 EXECUTED ON REAL ADRENO 505 GPU! ***\n");
            printf("*** READY FOR STAGE 2: MESA FREEDRENO 3D OPENGL / DIRECTX ACCELERATION! ***\n");
        } else {
            printf("[FAIL] Memory mismatch after fence!\n");
        }
    }

    SANTONI_GPU_BO_FREE_REQ f1 = { ibBo.Handle }, f2 = { dstBo.Handle };
    DeviceIoControl(h, IOCTL_SANTONI_GPU_BO_FREE, &f1, sizeof(f1), NULL, 0, &ret, NULL);
    DeviceIoControl(h, IOCTL_SANTONI_GPU_BO_FREE, &f2, sizeof(f2), NULL, 0, &ret, NULL);
    CloseHandle(h);
    return 0;
}
