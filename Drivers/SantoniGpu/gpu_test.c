//
// gpu_test.c — Stage 1 Adreno 505 Hardware Bring-Up & Deep Telemetry Tester (v1.0.3)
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
    printf("=== Santoni Adreno 505 GPU Tester (v1.2.0) ===\n\n");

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

    printf("Ver/Stage : 0x%08lX | Stage %lu/7 (Err=%lu) | Attempt=%lu (%lu MHz)\n",
           info.Version, info.Stage, info.LastError, info.AttemptUsed, info.MaxFreqMhz);
    printf("SMMU CB0  : CR0=%08lX GFSR=%08lX SCTLR=%08lX FSR=%08lX FAR=0x%llX ATS=0x%llX L3_ATS=0x%llX\n",
           info.SmmuCr0After, info.SmmuGfsr, info.SmmuCb0Sctlr, info.SmmuCb0Fsr, info.SmmuCb0Far,
           info.SmmuAtsPar, info.SmmuL3AtsPar);
    printf("VBIF Bus  : VER=%08lX CLKON=%08lX HALT=%08lX/%08lX | AXI RdReq=%lu RdBeats=%lu WrReq=%lu TotBeats=%lu\n",
           info.VbifVersion, info.VbifClkon, info.VbifHalt0, info.VbifHalt1,
           info.VbifAxiRdReq, info.VbifAxiRdBeats, info.VbifAxiWrReq, info.VbifAxiTotalBeats);
    printf("DMA/RBack : PM4=%llX(rb=%08lX) PFP=%llX(rb=%08lX) RB=%llX(rb=%08lX) RBCNTL=%08lX\n",
           info.Pm4FwPa, info.MeBaseReadback, info.PfpFwPa, info.PfpBaseReadback,
           info.RbPa, info.RbBaseReadback, info.RbCntlReadback);
    printf("RBBM / CP : STAT=%08lX STAT3=%08lX INT0=%08lX CPINT=%08lX HWFLT=%08lX PROT=%08lX TRUST=%08lX->%08lX\n",
           info.RbbmStatus, info.RbbmStatus3, info.RbbmInt0Status, info.CpIntStatus,
           info.CpHwFault, info.CpProtectStatus, info.SecvidTrustBefore, info.SecvidTrustAfter);
    printf("CP Ctrl   : CPCNTL=%08lX ME_CNTL=%08lX->%08lX Cyc=%lu->%lu RPTR=%lu(sh=%lu) WPTR=%lu\n",
           info.CpCntl, info.CpMeCntlBefore, info.CpMeCntlAfter,
           info.CpCyclesBefore, info.CpCyclesAfter, info.CpRbRptr, info.MemRptrShadow, info.CpRbWptr);
    printf("PFP_STAT  : %08lX %08lX %08lX %08lX %08lX %08lX %08lX %08lX\n",
           info.PfpStat[0], info.PfpStat[1], info.PfpStat[2], info.PfpStat[3],
           info.PfpStat[4], info.PfpStat[5], info.PfpStat[6], info.PfpStat[7]);
    printf("ME_STAT   : %08lX %08lX %08lX %08lX %08lX %08lX %08lX %08lX\n",
           info.MeStat[0], info.MeStat[1], info.MeStat[2], info.MeStat[3],
           info.MeStat[4], info.MeStat[5], info.MeStat[6], info.MeStat[7]);
    printf("ROQ/UCODE : ROQ=%08lX %08lX %08lX %08lX | PFP_UC0=%08lX ME_UC0=%08lX\n",
           info.RoqDbg[0], info.RoqDbg[1], info.RoqDbg[2], info.RoqDbg[3],
           info.PfpUcode0, info.MeUcode0);
    printf("SelfTest  : Expected=0x%08lX Actual=0x%08lX Fence=%lu\n\n",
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

    int exitCode = 5;
    SANTONI_GPU_WAIT_FENCE_REQ wReq = { sRsp.Fence, 1000 };
    if (!DeviceIoControl(h, IOCTL_SANTONI_GPU_WAIT_FENCE, &wReq, sizeof(wReq), NULL, 0, &ret, NULL)) {
        printf("[FAIL] WaitFence(%lu) timed out (err=%lu)\n", sRsp.Fence, GetLastError());
    } else {
        printf("IB1 Fence %lu completed! dst[0]=0x%08lX dst[1]=0x%08lX\n", sRsp.Fence, dst[0], dst[1]);
        if (dst[0] == 0xDEADBEEFUL && dst[1] == 0x1337CAFEUL) {
            printf("\n*** 100%% SUCCESS! USER-SPACE PM4 IB1 EXECUTED ON REAL ADRENO 505 GPU! ***\n");
            // Also verify SMMU L1->L2->L3 4 KB UVA import (zero-copy WDDM surface path)
            SANTONI_GPU_BO_IMPORT_UVA_REQ iReq = { dstBo.CpuUserVa, 4096, 0, 0 };
            SANTONI_GPU_BO_ALLOC_RSP impBo = { 0 };
            if (DeviceIoControl(h, IOCTL_SANTONI_GPU_BO_IMPORT_UVA, &iReq, sizeof(iReq), &impBo, sizeof(impBo), &ret, NULL)) {
                dst[2] = 0x00000000UL;
                ib[0] = Pkt7(0x3D, 3);
                ib[1] = (ULONG)((impBo.GpuIova + 8ULL) & 0xFFFFFFFFULL);
                ib[2] = (ULONG)((impBo.GpuIova + 8ULL) >> 32);
                ib[3] = 0x5A170505UL;
                sReq.NrCmds = 1;
                sReq.Cmds[0].Iova = ibBo.GpuIova; sReq.Cmds[0].SizeDw = 4; sReq.Cmds[0].BoHandle = ibBo.Handle;
                if (DeviceIoControl(h, IOCTL_SANTONI_GPU_SUBMIT, &sReq, sizeof(sReq), &sRsp, sizeof(sRsp), &ret, NULL)) {
                    wReq.Fence = sRsp.Fence;
                    if (DeviceIoControl(h, IOCTL_SANTONI_GPU_WAIT_FENCE, &wReq, sizeof(wReq), NULL, 0, &ret, NULL)) {
                        printf("SMMU L3 UVA Import (IOVA=0x%llX): dst[2]=0x%08lX (%s)\n",
                               impBo.GpuIova, dst[2], dst[2] == 0x5A170505UL ? "PASS!" : "MISMATCH");
                        if (dst[2] == 0x5A170505UL) exitCode = 0;
                    }
                }
                SANTONI_GPU_BO_FREE_REQ fImp = { impBo.Handle };
                DeviceIoControl(h, IOCTL_SANTONI_GPU_BO_FREE, &fImp, sizeof(fImp), NULL, 0, &ret, NULL);
            } else {
                printf("[FAIL] IOCTL_SANTONI_GPU_BO_IMPORT_UVA failed (err=%lu)\n", GetLastError());
            }
        } else {
            printf("[FAIL] Memory mismatch after fence!\n");
        }
    }

    SANTONI_GPU_BO_FREE_REQ f1 = { ibBo.Handle }, f2 = { dstBo.Handle };
    DeviceIoControl(h, IOCTL_SANTONI_GPU_BO_FREE, &f1, sizeof(f1), NULL, 0, &ret, NULL);
    DeviceIoControl(h, IOCTL_SANTONI_GPU_BO_FREE, &f2, sizeof(f2), NULL, 0, &ret, NULL);
    CloseHandle(h);
    return exitCode;
}
