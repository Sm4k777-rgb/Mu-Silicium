//
// gpu_test.c — Stage 1 Adreno 505 Hardware Bring-Up & Live PM4 IB1 Execution Tester
// Tests:
//   1. Queries SantoniGpu.sys hardware bring-up stage, clocks, GDSC, SMMU, AlwaysOn, SelfTest
//   2. Allocates 2 user-space GPU BOs (IB1 command buffer + target DMA output buffer)
//   3. Builds a PM4 CP_MEM_WRITE command stream in user space writing 0xDEADBEEF + 0x1337CAFE
//   4. Submits IB1 to the REAL Adreno 505 hardware GPU, waits for hardware fence, verifies output!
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
    printf("=== Santoni Adreno 505 GPU Bring-Up Tester (Stage 1) ===\n\n");

    HANDLE h = CreateFileW(SANTONI_GPU_WIN32_NAME, GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        printf("[FAIL] Cannot open \\\\.\\SantoniGpu (err=%lu)\n", GetLastError());
        printf("Run install_gpu.bat as Administrator first!\n");
        return 1;
    }

    SANTONI_GPU_INFO info;
    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_SANTONI_GPU_GET_INFO, NULL, 0, &info, sizeof(info), &ret, NULL)) {
        printf("[FAIL] IOCTL_SANTONI_GPU_GET_INFO failed (err=%lu)\n", GetLastError());
        CloseHandle(h);
        return 1;
    }

    printf("Driver Version   : 0x%08lX\n", info.Version);
    printf("Bring-Up Stage   : %lu / 7  (LastError=%lu)\n", info.Stage, info.LastError);
    printf("GPU / ChipID     : Adreno %lu (0x%08llX), GMEM=%lu KB @ 0x%llX\n",
           info.GpuId, info.ChipId, info.GmemSize / 1024, info.GmemBase);
    printf("GCC Clocks/GDSC  : CX_GDSC=0x%08lX GX_GDSC=0x%08lX GFX3D=0x%08lX AHB=0x%08lX AON=0x%08lX BIMC=0x%08lX\n",
           info.GccCxGdsc, info.GccGxGdsc, info.GccGfx3dCbcr, info.GccAhbCbcr, info.GccAonCbcr, info.GccBimcGfxCbcr);
    printf("SMMU (0x01C40000): IDR0=0x%08lX IDR1=0x%08lX CR0=%08lX->%08lX S2CR0=0x%08lX CB0_SCTLR=0x%08lX FSR=0x%08lX\n",
           info.SmmuIdr0, info.SmmuIdr1, info.SmmuCr0Before, info.SmmuCr0After, info.SmmuS2cr0, info.SmmuCb0Sctlr, info.SmmuCb0Fsr);
    printf("AlwaysOn Counter : 0x%llX -> 0x%llX (delta=%llu)\n",
           info.AlwaysOnBefore, info.AlwaysOnAfter, info.AlwaysOnAfter - info.AlwaysOnBefore);
    printf("Microcode Loaded : PM4=%lu B, PFP=%lu B\n", info.Pm4FwSize, info.PfpFwSize);
    printf("SECVID_TRUST     : 0x%08lX -> 0x%08lX\n", info.SecvidTrustBefore, info.SecvidTrustAfter);
    printf("RBBM / CP State  : RBBM_STAT=0x%08lX INT0=0x%08lX HW_FAULT=0x%08lX PROT=0x%08lX RPTR=%lu WPTR=%lu\n",
           info.RbbmStatus, info.RbbmInt0Status, info.CpHwFault, info.CpProtectStatus, info.CpRbRptr, info.CpRbWptr);
    printf("Kernel Self-Test : Expected=0x%08lX Actual=0x%08lX Fence=%lu\n\n",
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

    // Build PM4 IB1: CP_MEM_WRITE dst[0..1] = { 0xDEADBEEF, 0x1337CAFE }
    ib[0] = Pkt7(0x3D, 4); // CP_MEM_WRITE (2 addr dwords + 2 data dwords)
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
