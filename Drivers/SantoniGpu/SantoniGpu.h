//
// SantoniGpu.h
// Shared IOCTL ABI between SantoniGpu.sys (Adreno 505 / A5xx Kernel Driver)
// and user-space clients (gpu_test.exe & Mesa Freedreno fd_kmt backend)
//

#pragma once

#define SANTONI_GPU_DOS_NAME        L"\\DosDevices\\SantoniGpu"
#define SANTONI_GPU_WIN32_NAME      L"\\\\.\\SantoniGpu"

#define IOCTL_SANTONI_GPU_GET_INFO      CTL_CODE(FILE_DEVICE_VIDEO, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_BO_ALLOC      CTL_CODE(FILE_DEVICE_VIDEO, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_BO_FREE       CTL_CODE(FILE_DEVICE_VIDEO, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_SUBMIT        CTL_CODE(FILE_DEVICE_VIDEO, 0x904, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_WAIT_FENCE    CTL_CODE(FILE_DEVICE_VIDEO, 0x905, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_GET_TIMESTAMP CTL_CODE(FILE_DEVICE_VIDEO, 0x906, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define SANTONI_GPU_MAX_SUBMIT_CMDS 64

#pragma pack(push, 1)
typedef struct _SANTONI_GPU_INFO {
    ULONG     Version;          // 0x00010002
    ULONG     Stage;            // 0..7 (7 = self-test PASSED!)
    ULONG     LastError;        // 0 = OK
    ULONG     GpuId;            // 505
    ULONGLONG ChipId;           // 0x05000500
    ULONGLONG GmemBase;         // 0x00100000
    ULONG     GmemSize;         // 0x00022000 (136 KB)
    ULONG     MaxFreqMhz;       // 200 / 320 / 450 MHz

    // Hardware bring-up diagnostics (GCC)
    ULONG     GccCxGdsc;
    ULONG     GccGxGdsc;
    ULONG     GccGfx3dCbcr;
    ULONG     GccAhbCbcr;
    ULONG     GccAonCbcr;
    ULONG     GccBimcGfxCbcr;
    ULONG     GccBimcGpuCbcr;
    ULONG     GccTimerCbcr;
    ULONG     GccClampIoBefore;
    ULONG     GccClampIoAfter;
    ULONG     GccSmmuVote;
    ULONG     GccGfxTbuCbcr;
    ULONG     GccGfxTcuCbcr;
    ULONG     GccApssTcuCbcr;
    ULONG     GccSmmuCfgCbcr;
    ULONG     GccGtcuAhbCbcr;

    // SMMU diagnostics
    ULONG     SmmuModeUsed;     // 1=CLIENTPD0+Bypass, 2=Stage1-1:1, 3=Stage1-NoHwcg-LateSecvid
    ULONG     SmmuIdr0;
    ULONG     SmmuIdr1;
    ULONG     SmmuIdr2;
    ULONG     SmmuCr0Before;
    ULONG     SmmuCr0After;
    ULONG     SmmuGfsr;
    ULONG     SmmuGfsynr0;
    ULONG     SmmuMicroCtrlBefore;
    ULONG     SmmuMicroCtrlAfter;
    ULONG     SmmuSmr0;
    ULONG     SmmuS2cr0;
    ULONG     SmmuCbar0;
    ULONG     SmmuCba2r0;
    ULONG     SmmuCb0Sctlr;
    ULONG     SmmuCb0Fsr;
    ULONG     SmmuCb0Fsynr0;
    ULONGLONG SmmuCb0Far;
    ULONGLONG SmmuAtsPar;       // Hardware ATS1PR translation verification result

    // GPU RBBM / CP / VBIF diagnostics
    ULONG     VbifVersion;
    ULONG     RbbmStatus;
    ULONG     RbbmStatus3;
    ULONG     RbbmInt0Status;
    ULONG     RbbmAhbErrStatus;
    ULONG     CpIntStatus;
    ULONG     CpHwFault;
    ULONG     CpProtectStatus;
    ULONG     CpMeCntlBefore;
    ULONG     CpPfpStat0;
    ULONG     CpMeStat0;
    ULONG     SecvidTrustConfig;
    ULONG     SecvidTrustBefore;
    ULONG     SecvidTrustAfter;

    ULONGLONG AlwaysOnBefore;
    ULONGLONG AlwaysOnAfter;

    ULONGLONG Pm4FwPa;
    ULONGLONG PfpFwPa;
    ULONGLONG RbPa;
    ULONGLONG MemPtrsPa;

    ULONG     Pm4FwSize;
    ULONG     PfpFwSize;
    ULONG     CpRbRptr;
    ULONG     CpRbWptr;
    ULONG     LastFenceSubmitted;
    ULONG     LastFenceCompleted;
    ULONG     SelfTestExpected; // 0xC0FFEE01
    ULONG     SelfTestActual;   // Must equal 0xC0FFEE01!
    ULONG     SelfTestFence;    // Must equal 1!
} SANTONI_GPU_INFO;

typedef struct _SANTONI_GPU_BO_ALLOC_REQ {
    ULONGLONG Size;
    ULONG     Flags;            // 1 = cached, else write-combined
    ULONG     Reserved;
} SANTONI_GPU_BO_ALLOC_REQ;

typedef struct _SANTONI_GPU_BO_ALLOC_RSP {
    ULONG     Handle;
    ULONG     Reserved;
    ULONGLONG GpuIova;          // Physical / GPU VA (1:1 in SMMU bypass/identity)
    ULONGLONG CpuUserVa;        // Mapped directly into caller's process address space
    ULONGLONG Size;             // Page-aligned allocated size
} SANTONI_GPU_BO_ALLOC_RSP;

typedef struct _SANTONI_GPU_BO_FREE_REQ {
    ULONG     Handle;
} SANTONI_GPU_BO_FREE_REQ;

typedef struct _SANTONI_GPU_CMD {
    ULONGLONG Iova;             // GPU VA of PM4 IB1 buffer
    ULONG     SizeDw;           // Number of DWORDs
    ULONG     BoHandle;
} SANTONI_GPU_CMD;

typedef struct _SANTONI_GPU_SUBMIT_REQ {
    ULONG           NrCmds;
    ULONG           Flags;
    SANTONI_GPU_CMD Cmds[SANTONI_GPU_MAX_SUBMIT_CMDS];
} SANTONI_GPU_SUBMIT_REQ;

typedef struct _SANTONI_GPU_SUBMIT_RSP {
    ULONG     Fence;
    ULONG     Reserved;
} SANTONI_GPU_SUBMIT_RSP;

typedef struct _SANTONI_GPU_WAIT_FENCE_REQ {
    ULONG     Fence;
    ULONG     TimeoutMs;        // 0 = poll only
} SANTONI_GPU_WAIT_FENCE_REQ;

typedef struct _SANTONI_GPU_TIMESTAMP_RSP {
    ULONGLONG Timestamp;
} SANTONI_GPU_TIMESTAMP_RSP;
#pragma pack(pop)
