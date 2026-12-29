//
// SantoniGpu.h — v1.2.0
// Shared IOCTL ABI between SantoniGpu.sys (Adreno 505 / A5xx Kernel Driver)
// and user-space clients (gpu_test.exe, Mesa Freedreno WGL & D3D10/D3D11 UMD)
//

#pragma once

#define SANTONI_GPU_DOS_NAME            L"\\DosDevices\\SantoniGpu"
#define SANTONI_GPU_WIN32_NAME          L"\\\\.\\SantoniGpu"

#define IOCTL_SANTONI_GPU_GET_INFO      CTL_CODE(FILE_DEVICE_VIDEO, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_BO_ALLOC      CTL_CODE(FILE_DEVICE_VIDEO, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_BO_FREE       CTL_CODE(FILE_DEVICE_VIDEO, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_SUBMIT        CTL_CODE(FILE_DEVICE_VIDEO, 0x904, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_WAIT_FENCE    CTL_CODE(FILE_DEVICE_VIDEO, 0x905, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_GET_TIMESTAMP CTL_CODE(FILE_DEVICE_VIDEO, 0x906, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_GET_FENCE     CTL_CODE(FILE_DEVICE_VIDEO, 0x907, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_GPU_BO_IMPORT_UVA CTL_CODE(FILE_DEVICE_VIDEO, 0x908, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define SANTONI_GPU_MAX_SUBMIT_CMDS 256

#pragma pack(push, 1)
typedef struct _SANTONI_GPU_INFO {
    ULONG     Version;          // 0x00010100
    ULONG     Stage;            // 0..7 (7 = self-test PASSED!)
    ULONG     LastError;        // 0 = OK
    ULONG     GpuId;            // 505
    ULONGLONG ChipId;           // 0x05000500
    ULONGLONG GmemBase;         // 0x00100000
    ULONG     GmemSize;         // 0x00022000 (136 KB)
    ULONG     MaxFreqMhz;       // 200 / 50 / 19 MHz

    // Attempt & Clock info
    ULONG     AttemptUsed;      // 1=200MHz clean no-reset, 2=50MHz, 3=19.2MHz no-HWCG
    ULONG     GccCxGdsc;
    ULONG     GccGxGdsc;
    ULONG     GccGfx3dCbcr;
    ULONG     GccAhbCbcr;
    ULONG     GccBimcGfxCbcr;
    ULONG     GccBimcGpuCbcr;

    // SMMU diagnostics
    ULONG     SmmuCr0After;
    ULONG     SmmuGfsr;
    ULONG     SmmuCb0Sctlr;
    ULONG     SmmuCb0Fsr;
    ULONGLONG SmmuCb0Far;
    ULONGLONG SmmuAtsPar;

    // VBIF & Bus diagnostics
    ULONG     VbifVersion;
    ULONG     VbifClkon;
    ULONG     VbifHalt0;
    ULONG     VbifHalt1;
    ULONG     VbifAxiRdReq;
    ULONG     VbifAxiRdBeats;
    ULONG     VbifAxiWrReq;
    ULONG     VbifAxiTotalBeats;

    // RBBM / CP diagnostics
    ULONG     RbbmStatus;
    ULONG     RbbmStatus3;
    ULONG     RbbmInt0Status;
    ULONG     CpIntStatus;
    ULONG     CpHwFault;
    ULONG     CpProtectStatus;
    ULONG     CpCntl;
    ULONG     CpMeCntlBefore;
    ULONG     CpMeCntlAfter;
    ULONG     CpCyclesBefore;
    ULONG     CpCyclesAfter;
    ULONG     SecvidTrustBefore;
    ULONG     SecvidTrustAfter;

    // Register readbacks to verify writes stuck
    ULONG     RbBaseReadback;
    ULONG     PfpBaseReadback;
    ULONG     MeBaseReadback;
    ULONG     RbCntlReadback;

    // Deep CP internal state: PFP_STAT[0..7], ME_STAT[0..7], ROQ_DBG[0..3], UCODE_DBG[0..1]
    ULONG     PfpStat[8];
    ULONG     MeStat[8];
    ULONG     RoqDbg[4];
    ULONG     PfpUcode0;
    ULONG     MeUcode0;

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
    ULONG     MemRptrShadow;
    ULONG     LastFenceSubmitted;
    ULONG     LastFenceCompleted;
    ULONG     SelfTestExpected; // 0xC0FFEE01
    ULONG     SelfTestActual;   // Must equal 0xC0FFEE01!
    ULONG     SelfTestFence;    // Must equal 1!
    ULONG     ReservedDiag;
    ULONGLONG SmmuL3AtsPar;     // Hardware ATS1PR verification of L1->L2->L3 4KB map
} SANTONI_GPU_INFO;

typedef struct _SANTONI_GPU_BO_IMPORT_UVA_REQ {
    ULONGLONG UserVa;           // Page-aligned user VA (e.g., WDDM Lock2 MmWriteCombined VA)
    ULONGLONG Size;             // Byte size (rounded up to 4 KB)
    ULONG     Flags;
    ULONG     Reserved;
} SANTONI_GPU_BO_IMPORT_UVA_REQ;

typedef struct _SANTONI_GPU_BO_ALLOC_REQ {
    ULONGLONG Size;
    ULONG     Flags;            // Ignored: kernel always uses MmWriteCombined for SMMU NC coherency
    ULONG     Reserved;
} SANTONI_GPU_BO_ALLOC_REQ;

typedef struct _SANTONI_GPU_BO_ALLOC_RSP {
    ULONG     Handle;
    ULONG     Reserved;
    ULONGLONG GpuIova;
    ULONGLONG CpuUserVa;
    ULONGLONG Size;
} SANTONI_GPU_BO_ALLOC_RSP;

typedef struct _SANTONI_GPU_BO_FREE_REQ {
    ULONG     Handle;
} SANTONI_GPU_BO_FREE_REQ;

typedef struct _SANTONI_GPU_CMD {
    ULONGLONG Iova;
    ULONG     SizeDw;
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
    ULONG     TimeoutMs;
} SANTONI_GPU_WAIT_FENCE_REQ;

typedef struct _SANTONI_GPU_TIMESTAMP_RSP {
    ULONGLONG Timestamp;
} SANTONI_GPU_TIMESTAMP_RSP;

typedef struct _SANTONI_GPU_FENCE_RSP {
    ULONG     LastFenceCompleted;
    ULONG     LastFenceSubmitted;
    ULONG     Faults;
    ULONG     Reserved;
} SANTONI_GPU_FENCE_RSP;
#pragma pack(pop)
