//
// SantoniGpu.c — v1.0.0: Qualcomm Adreno 505 (A5xx) Bare-Metal Kernel GPU Driver
// for Xiaomi Redmi 4X (santoni / MSM8940) — Windows 11 ARM64
//
// Stage 1: Full GCC/GDSC power-up, Adreno SMMU bypass/identity, A505 HW init,
//          a530_pm4.fw + a530_pfp.fw loading, CP ringbuffer, CP_ME_INIT,
//          non-secure transition, CP_MEM_WRITE hardware DMA self-test,
//          and user-space BO allocation + PM4 IB1 submission IOCTLs for Mesa Freedreno!
//

#include <ntifs.h>
#include "SantoniGpu.h"

#define SANTONI_GPU_TAG                 'uGpS'
#define SANTONI_GPU_VERSION             0x00010001UL

// Physical MMIO addresses (MSM8937 / MSM8940)
#define GCC_PHYS_BASE                   0x01800000ULL
#define GCC_PHYS_SIZE                   0x00060000UL
#define GPU_PHYS_BASE                   0x01C00000ULL
#define GPU_PHYS_SIZE                   0x00040000UL
#define SMMU_PHYS_BASE                  0x01C40000ULL
#define SMMU_PHYS_SIZE                  0x00010000UL

// GCC OXILI / GFX3D / SMMU Register Offsets (from Linux gcc-msm8917.c / gcc-msm8937.c)
#define GCC_APCS_SMMU_CLK_VOTE          0x4500CUL
#define GCC_SMMU_VOTE_APSS_TCU          (1UL << 1)
#define GCC_SMMU_VOTE_GFX_TCU           (1UL << 2)
#define GCC_SMMU_VOTE_GFX_TBU           (1UL << 3)
#define GCC_SMMU_VOTE_SMMU_CFG          (1UL << 12)
#define GCC_SMMU_VOTE_GTCU_AHB          (1UL << 13)

#define GCC_GFX3D_CMD_RCGR              0x59000UL
#define GCC_GFX3D_CFG_RCGR              0x59004UL
#define GCC_OXILI_GX_GDSCR              0x5901CUL
#define GCC_OXILI_GFX3D_CBCR            0x59020UL
#define GCC_OXILI_GMEM_CBCR             0x59024UL
#define GCC_OXILI_AHB_CBCR              0x59028UL
#define GCC_BIMC_GPU_CBCR               0x59030UL
#define GCC_BIMC_GFX_CBCR               0x59034UL
#define GCC_OXILI_TIMER_CBCR            0x59040UL
#define GCC_OXILI_CX_GDSCR              0x59044UL
#define GCC_OXILI_AON_CBCR              0x5904CUL
#define GCC_OXILI_CLAMP_IO_CTRL         0x5B00CUL

// ARM SMMU v2 Register Offsets (base = 0x01C40000)
#define ARM_SMMU_GR0_sCR0               0x0000UL
#define ARM_SMMU_GR0_IDR0               0x0020UL
#define ARM_SMMU_GR0_IDR1               0x0024UL
#define ARM_SMMU_GR0_SMR(n)             (0x0800UL + ((n) * 4UL))
#define ARM_SMMU_GR0_S2CR(n)            (0x0C00UL + ((n) * 4UL))
#define ARM_SMMU_CB_SCTLR               0x0000UL
#define ARM_SMMU_CB_FSR                 0x0058UL

// Adreno A5xx Register DWORD Indices (byte offset = idx * 4)
#define REG_A5XX_RBBM_INTERFACE_HANG_INT_CNTL   0x002FUL
#define REG_A5XX_RBBM_INT_CLEAR_CMD             0x0037UL
#define REG_A5XX_RBBM_INT_0_MASK                0x0038UL
#define REG_A5XX_RBBM_SW_RESET_CMD              0x0043UL
#define REG_A5XX_RBBM_CLOCK_CNTL                0x0067UL
#define REG_A5XX_RBBM_AHB_CNTL0                 0x0093UL
#define REG_A5XX_RBBM_AHB_CNTL1                 0x0094UL
#define REG_A5XX_RBBM_AHB_CNTL2                 0x0095UL
#define REG_A5XX_RBBM_PERFCTR_CNTL              0x0464UL
#define REG_A5XX_RBBM_PERFCTR_RBBM_SEL_0        0x046BUL
#define REG_A5XX_RBBM_PERFCTR_GPU_BUSY_MASKED   0x046FUL
#define REG_A5XX_RBBM_ALWAYSON_COUNTER_LO       0x04D2UL
#define REG_A5XX_RBBM_ALWAYSON_COUNTER_HI       0x04D3UL
#define REG_A5XX_RBBM_INT_0_STATUS              0x04E1UL
#define REG_A5XX_RBBM_STATUS                    0x04F5UL
#define REG_A5XX_RBBM_ISDB_CNT                  0x0533UL

#define REG_A5XX_CP_RB_BASE_LO                  0x0800UL
#define REG_A5XX_CP_RB_BASE_HI                  0x0801UL
#define REG_A5XX_CP_RB_CNTL                     0x0802UL
#define REG_A5XX_CP_RB_RPTR_ADDR_LO             0x0804UL
#define REG_A5XX_CP_RB_RPTR_ADDR_HI             0x0805UL
#define REG_A5XX_CP_RB_RPTR                     0x0806UL
#define REG_A5XX_CP_RB_WPTR                     0x0807UL
#define REG_A5XX_CP_ROQ_THRESHOLDS_1            0x081FUL
#define REG_A5XX_CP_ROQ_THRESHOLDS_2            0x0820UL
#define REG_A5XX_CP_MEQ_THRESHOLDS              0x0825UL
#define REG_A5XX_CP_MERCIU_SIZE                 0x0826UL
#define REG_A5XX_CP_PFP_ME_CNTL                 0x0832UL
#define REG_A5XX_CP_CHICKEN_DBG                 0x0833UL
#define REG_A5XX_CP_PFP_INSTR_BASE_LO           0x0835UL
#define REG_A5XX_CP_PFP_INSTR_BASE_HI           0x0836UL
#define REG_A5XX_CP_ME_INSTR_BASE_LO            0x0838UL
#define REG_A5XX_CP_ME_INSTR_BASE_HI            0x0839UL
#define REG_A5XX_CP_ADDR_MODE_CNTL              0x0860UL
#define REG_A5XX_CP_PROTECT(n)                  (0x0880UL + (n))
#define REG_A5XX_CP_PROTECT_CNTL                0x08A0UL
#define REG_A5XX_CP_HW_FAULT                    0x0B1AUL
#define REG_A5XX_CP_PROTECT_STATUS              0x0B1CUL
#define REG_A5XX_CP_SCRATCH_REG(n)              (0x0B78UL + (n))
#define REG_A5XX_CP_PERFCTR_CP_SEL_0            0x0BB0UL

#define REG_A5XX_VSC_ADDR_MODE_CNTL             0x0BC1UL
#define REG_A5XX_GRAS_ADDR_MODE_CNTL            0x0C81UL
#define REG_A5XX_RB_DBG_ECO_CNTL                0x0CC4UL
#define REG_A5XX_RB_ADDR_MODE_CNTL              0x0CC5UL
#define REG_A5XX_RB_MODE_CNTL                   0x0CC6UL
#define REG_A5XX_PC_DBG_ECO_CNTL                0x0D00UL
#define REG_A5XX_PC_ADDR_MODE_CNTL              0x0D01UL
#define REG_A5XX_HLSQ_DBG_ECO_CNTL              0x0E04UL
#define REG_A5XX_HLSQ_ADDR_MODE_CNTL            0x0E05UL
#define REG_A5XX_VFD_ADDR_MODE_CNTL             0x0E41UL
#define REG_A5XX_VPC_DBG_ECO_CNTL               0x0E60UL
#define REG_A5XX_VPC_ADDR_MODE_CNTL             0x0E61UL
#define REG_A5XX_UCHE_ADDR_MODE_CNTL            0x0E80UL
#define REG_A5XX_UCHE_MODE_CNTL                 0x0E81UL
#define REG_A5XX_UCHE_WRITE_THRU_BASE_LO        0x0E87UL
#define REG_A5XX_UCHE_WRITE_THRU_BASE_HI        0x0E88UL
#define REG_A5XX_UCHE_TRAP_BASE_LO              0x0E89UL
#define REG_A5XX_UCHE_TRAP_BASE_HI              0x0E8AUL
#define REG_A5XX_UCHE_GMEM_RANGE_MIN_LO         0x0E8BUL
#define REG_A5XX_UCHE_GMEM_RANGE_MIN_HI         0x0E8CUL
#define REG_A5XX_UCHE_GMEM_RANGE_MAX_LO         0x0E8DUL
#define REG_A5XX_UCHE_GMEM_RANGE_MAX_HI         0x0E8EUL
#define REG_A5XX_UCHE_CACHE_WAYS                0x0E96UL
#define REG_A5XX_SP_ADDR_MODE_CNTL              0x0EC1UL
#define REG_A5XX_SP_PERFCTR_SP_SEL_0            0x0ED0UL
#define REG_A5XX_TPL1_ADDR_MODE_CNTL            0x0F01UL
#define REG_A5XX_TPL1_MODE_CNTL                 0x0F02UL

#define REG_A5XX_VBIF_ROUND_ROBIN_QOS_ARB       0x3049UL
#define REG_A5XX_VBIF_XIN_HALT_CTRL0            0x3080UL
#define REG_A5XX_VBIF_XIN_HALT_CTRL1            0x3081UL

#define REG_A5XX_RBBM_SECVID_TRUST_CNTL         0xF400UL
#define REG_A5XX_RBBM_SECVID_TSB_TRUSTED_BASE_LO 0xF800UL
#define REG_A5XX_RBBM_SECVID_TSB_TRUSTED_BASE_HI 0xF801UL
#define REG_A5XX_RBBM_SECVID_TSB_TRUSTED_SIZE   0xF802UL
#define REG_A5XX_RBBM_SECVID_TSB_CNTL           0xF803UL
#define REG_A5XX_RBBM_SECVID_TSB_ADDR_MODE_CNTL 0xF810UL

// PM4 Opcodes & Packet Builders
#define CP_TYPE4_PKT                            0x40000000UL
#define CP_TYPE7_PKT                            0x70000000UL
#define CP_NOP                                  0x10U
#define CP_WAIT_FOR_IDLE                        0x26U
#define CP_MEM_WRITE                            0x3DU
#define CP_INDIRECT_BUFFER_PFE                  0x3FU
#define CP_EVENT_WRITE                          0x46U
#define CP_ME_INIT                              0x48U
#define CP_WHERE_AM_I                           0x62U
#define CP_SET_RENDER_MODE                      0x6CU
#define CACHE_FLUSH_TS                          0x04UL

// Ringbuffer constants (32 KB = 8192 DWORDs)
#define GPU_RB_SIZE_BYTES                       32768UL
#define GPU_RB_SIZE_DWORDS                      (GPU_RB_SIZE_BYTES / 4UL)
#define GPU_RB_CNTL_VAL                         (0x08000000UL | (2UL << 8) | 12UL) // NO_UPDATE | BLKSZ=32B | BUFSZ=32KB

#define MAX_GPU_BOS                             512UL

typedef struct _GPU_MEMPTRS {
    volatile ULONG Rptr;
    volatile ULONG Fence;
    volatile ULONG SelfTestVal;
    volatile ULONG Reserved;
} GPU_MEMPTRS;

typedef struct _GPU_BO {
    BOOLEAN        InUse;
    ULONG          Handle;
    PFILE_OBJECT   OwnerFile;
    PEPROCESS      OwnerProcess;
    PVOID          KernelVa;
    ULONGLONG      PhysAddr;
    ULONGLONG      Size;
    PMDL           Mdl;
    PVOID          UserVa;
} GPU_BO;

typedef struct _SANTONI_GPU_DEV {
    PDEVICE_OBJECT DeviceObject;
    PUCHAR         GccBase;
    PUCHAR         GpuBase;
    PUCHAR         SmmuBase;

    // DMA Buffers for FW, Ringbuffer, and MemPtrs
    PVOID          Pm4FwVa;
    ULONGLONG      Pm4FwPa;
    ULONG          Pm4FwSize;

    PVOID          PfpFwVa;
    ULONGLONG      PfpFwPa;
    ULONG          PfpFwSize;
    BOOLEAN        HasWhereAmI;

    PULONG         RbVa;
    ULONGLONG      RbPa;
    ULONG          RbWptr;

    GPU_MEMPTRS   *MemPtrsVa;
    ULONGLONG      MemPtrsPa;

    FAST_MUTEX     GpuMutex;
    ULONG          NextFence;
    ULONG          NextBoHandle;
    GPU_BO         Bos[MAX_GPU_BOS];

    SANTONI_GPU_INFO Info;
} SANTONI_GPU_DEV, *PSANTONI_GPU_DEV;

static PSANTONI_GPU_DEV gGpu = NULL;

static const struct { ULONG Reg; ULONG Val; } gA50xHwcg[] = {
    { 0x0068, 0x02222222 }, // RBBM_CLOCK_CNTL_SP0
    { 0x006C, 0x02222220 }, // RBBM_CLOCK_CNTL2_SP0
    { 0x0070, 0x0000F3CF }, // RBBM_CLOCK_HYST_SP0
    { 0x0074, 0x00000080 }, // RBBM_CLOCK_DELAY_SP0
    { 0x004A, 0x22222222 }, // RBBM_CLOCK_CNTL_TP0
    { 0x004E, 0x22222222 }, // RBBM_CLOCK_CNTL2_TP0
    { 0x0052, 0x00002222 }, // RBBM_CLOCK_CNTL3_TP0
    { 0x00B0, 0x77777777 }, // RBBM_CLOCK_HYST_TP0
    { 0x00B4, 0x77777777 }, // RBBM_CLOCK_HYST2_TP0
    { 0x00B8, 0x00007777 }, // RBBM_CLOCK_HYST3_TP0
    { 0x00A4, 0x11111111 }, // RBBM_CLOCK_DELAY_TP0
    { 0x00A8, 0x11111111 }, // RBBM_CLOCK_DELAY2_TP0
    { 0x00AC, 0x00001111 }, // RBBM_CLOCK_DELAY3_TP0
    { 0x005B, 0x22222222 }, // RBBM_CLOCK_CNTL2_UCHE
    { 0x005C, 0x22222222 }, // RBBM_CLOCK_CNTL3_UCHE
    { 0x005D, 0x00222222 }, // RBBM_CLOCK_CNTL4_UCHE
    { 0x005A, 0x22222222 }, // RBBM_CLOCK_CNTL_UCHE
    { 0x005E, 0x00FFFFF4 }, // RBBM_CLOCK_HYST_UCHE
    { 0x005F, 0x00000002 }, // RBBM_CLOCK_DELAY_UCHE
    { 0x0078, 0x22222222 }, // RBBM_CLOCK_CNTL_RB0
    { 0x007C, 0x00222222 }, // RBBM_CLOCK_CNTL2_RB0
    { 0x0082, 0x00022220 }, // RBBM_CLOCK_CNTL_CCU0
    { 0x008A, 0x05522222 }, // RBBM_CLOCK_CNTL_RAC
    { 0x008B, 0x00505555 }, // RBBM_CLOCK_CNTL2_RAC
    { 0x0086, 0x04040404 }, // RBBM_CLOCK_HYST_RB_CCU0
    { 0x0080, 0x07444044 }, // RBBM_CLOCK_HYST_RAC
    { 0x008C, 0x00000002 }, // RBBM_CLOCK_DELAY_RB_CCU_L1_0
    { 0x0081, 0x00010011 }, // RBBM_CLOCK_DELAY_RAC
    { 0x0063, 0x04222222 }, // RBBM_CLOCK_CNTL_TSE_RAS_RBBM
    { 0x0060, 0x02222222 }, // RBBM_CLOCK_MODE_GPC
    { 0x0091, 0x00002222 }, // RBBM_CLOCK_MODE_VFD
    { 0x0064, 0x00000000 }, // RBBM_CLOCK_HYST_TSE_RAS_RBBM
    { 0x0062, 0x04104004 }, // RBBM_CLOCK_HYST_GPC
    { 0x0090, 0x00000000 }, // RBBM_CLOCK_HYST_VFD
    { 0x0066, 0x00000000 }, // RBBM_CLOCK_DELAY_HLSQ
    { 0x0065, 0x00004000 }, // RBBM_CLOCK_DELAY_TSE_RAS_RBBM
    { 0x0061, 0x00000200 }, // RBBM_CLOCK_DELAY_GPC
    { 0x0092, 0x00002222 }, // RBBM_CLOCK_DELAY_VFD
};

// ============================================================================
// Low-level Helpers
// ============================================================================

static VOID WriteRegDword(PCWSTR Name, ULONG Val)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"SantoniGpu", Name, REG_DWORD, &Val, sizeof(Val));
}

static __inline ULONG Rd32(PUCHAR Base, ULONG ByteOff)
{
    return READ_REGISTER_ULONG((volatile ULONG *)(Base + ByteOff));
}

static __inline VOID Wr32(PUCHAR Base, ULONG ByteOff, ULONG Val)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(Base + ByteOff), Val);
}

static __inline ULONG GpuRd(PSANTONI_GPU_DEV G, ULONG RegIdx)
{
    return READ_REGISTER_ULONG((volatile ULONG *)(G->GpuBase + (RegIdx * 4UL)));
}

static __inline VOID GpuWr(PSANTONI_GPU_DEV G, ULONG RegIdx, ULONG Val)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(G->GpuBase + (RegIdx * 4UL)), Val);
}

static __inline VOID GpuWr64(PSANTONI_GPU_DEV G, ULONG RegIdxLo, ULONGLONG Val)
{
    GpuWr(G, RegIdxLo,     (ULONG)(Val & 0xFFFFFFFFULL));
    GpuWr(G, RegIdxLo + 1, (ULONG)(Val >> 32));
}

static __inline VOID GpuRmw(PSANTONI_GPU_DEV G, ULONG RegIdx, ULONG ClearMask, ULONG SetMask)
{
    ULONG v = GpuRd(G, RegIdx);
    v = (v & ~ClearMask) | SetMask;
    GpuWr(G, RegIdx, v);
}

static VOID SleepMs(ULONG Ms)
{
    LARGE_INTEGER Intv;
    Intv.QuadPart = -(LONGLONG)Ms * 10000LL;
    KeDelayExecutionThread(KernelMode, FALSE, &Intv);
}

static __inline ULONG Pm4Parity(ULONG Val)
{
    return (0x9669UL >> (0xFUL & (Val ^ (Val >> 4) ^ (Val >> 8) ^ (Val >> 12) ^
                                  (Val >> 16) ^ (Val >> 20) ^ (Val >> 24) ^ (Val >> 28)))) & 1UL;
}

static __inline ULONG Pkt4(ULONG Reg, ULONG Cnt)
{
    return CP_TYPE4_PKT | (Cnt & 0x7FUL) | (Pm4Parity(Cnt) << 7) |
           ((Reg & 0x3FFFFUL) << 8) | (Pm4Parity(Reg) << 27);
}

static __inline ULONG Pkt7(UCHAR Opcode, ULONG Cnt)
{
    return CP_TYPE7_PKT | (Cnt & 0x7FFFUL) | (Pm4Parity(Cnt) << 15) |
           (((ULONG)Opcode & 0x7FUL) << 16) | (Pm4Parity(Opcode) << 23);
}

static __inline ULONG Ilog2Pow2(ULONG Len)
{
    ULONG r = 0;
    while (Len > 1UL) { Len >>= 1; r++; }
    return r;
}

static __inline ULONG AdrenoProtectRw(ULONG Reg, ULONG Len)
{
    return (1UL << 30) | (1UL << 29) | ((Ilog2Pow2(Len) & 0x1FUL) << 24) | ((Reg << 2) & 0xFFFFFUL);
}

static PVOID AllocDma32(SIZE_T Bytes, PULONGLONG OutPa, MEMORY_CACHING_TYPE CacheType)
{
    PHYSICAL_ADDRESS Low, High, Boundary;
    Low.QuadPart = 0; High.QuadPart = 0xFFFFFFFFULL; Boundary.QuadPart = 0;
    PVOID Va = MmAllocateContiguousMemorySpecifyCache(Bytes, Low, High, Boundary, CacheType);
    if (Va) {
        RtlZeroMemory(Va, Bytes);
        *OutPa = (ULONGLONG)MmGetPhysicalAddress(Va).QuadPart;
    }
    return Va;
}

// ============================================================================
// Ringbuffer Submission & Idle Polling
// ============================================================================

static __inline VOID RbEmit(PSANTONI_GPU_DEV G, ULONG Val)
{
    G->RbVa[G->RbWptr] = Val;
    G->RbWptr = (G->RbWptr + 1UL) % GPU_RB_SIZE_DWORDS;
}

static VOID RbFlush(PSANTONI_GPU_DEV G, BOOLEAN SyncWhereAmI)
{
    if (SyncWhereAmI && G->HasWhereAmI) {
        RbEmit(G, Pkt7(CP_WHERE_AM_I, 2));
        RbEmit(G, (ULONG)(G->MemPtrsPa & 0xFFFFFFFFULL));
        RbEmit(G, (ULONG)(G->MemPtrsPa >> 32));
    }
    KeMemoryBarrier();
    GpuWr(G, REG_A5XX_CP_RB_WPTR, G->RbWptr);
    KeMemoryBarrier();
}

static BOOLEAN WaitGpuIdle(PSANTONI_GPU_DEV G, ULONG TimeoutMs)
{
    for (ULONG t = 0; t < TimeoutMs * 10UL; t++) {
        ULONG Rptr = G->HasWhereAmI ? G->MemPtrsVa->Rptr : GpuRd(G, REG_A5XX_CP_RB_RPTR);
        ULONG Stat = GpuRd(G, REG_A5XX_RBBM_STATUS);
        if (Rptr == G->RbWptr && (Stat & 0xFFFFFFFEUL) == 0) {
            return TRUE;
        }
        KeStallExecutionProcessor(100);
    }
    return FALSE;
}

static BOOLEAN WaitFence(PSANTONI_GPU_DEV G, ULONG TargetFence, ULONG TimeoutMs)
{
    if ((LONG)(G->MemPtrsVa->Fence - TargetFence) >= 0) return TRUE;
    if (TimeoutMs == 0) return FALSE;

    ULONGLONG Start = KeQueryInterruptTime();
    ULONGLONG Limit = (ULONGLONG)TimeoutMs * 10000ULL;
    for (;;) {
        KeMemoryBarrier();
        if ((LONG)(G->MemPtrsVa->Fence - TargetFence) >= 0) return TRUE;
        if ((KeQueryInterruptTime() - Start) >= Limit) return FALSE;
        SleepMs(1);
    }
}

// ============================================================================
// Stage 1 Hardware Bring-Up (GCC Clocks + GDSC + SMMU + Adreno 505 + FW + Test)
// ============================================================================

static BOOLEAN EnableCbcr(PUCHAR Gcc, ULONG Off)
{
    ULONG v = Rd32(Gcc, Off);
    Wr32(Gcc, Off, v | 1UL);
    for (ULONG i = 0; i < 2000; i++) {
        if ((Rd32(Gcc, Off) & 0x80000000UL) == 0) return TRUE;
        KeStallExecutionProcessor(10);
    }
    return FALSE;
}

static BOOLEAN EnableGdsc(PUCHAR Gcc, ULONG GdscrOff, ULONG ClampOff)
{
    ULONG v = Rd32(Gcc, GdscrOff);
    v &= ~1UL; // Clear SW_COLLAPSE
    Wr32(Gcc, GdscrOff, v);
    KeStallExecutionProcessor(5);
    BOOLEAN On = FALSE;
    for (ULONG i = 0; i < 5000; i++) {
        if ((Rd32(Gcc, GdscrOff) & 0x80000000UL) != 0) { On = TRUE; break; }
        KeStallExecutionProcessor(10);
    }
    if (On && ClampOff != 0) {
        ULONG c = Rd32(Gcc, ClampOff);
        Wr32(Gcc, ClampOff, c & ~1UL); // Deassert GMEM_CLAMP_IO
        KeStallExecutionProcessor(10);
    }
    return On;
}

static BOOLEAN LoadFwFileToDma(PCWSTR NtPath, PVOID *OutVa, PULONGLONG OutPa, PULONG OutSize)
{
    UNICODE_STRING Path;
    OBJECT_ATTRIBUTES ObjAttr;
    IO_STATUS_BLOCK IoSt;
    HANDLE File = NULL;
    FILE_STANDARD_INFORMATION Info;

    RtlInitUnicodeString(&Path, NtPath);
    InitializeObjectAttributes(&ObjAttr, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    NTSTATUS St = ZwCreateFile(
        &File, GENERIC_READ | SYNCHRONIZE, &ObjAttr, &IoSt, NULL,
        FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0
    );
    if (!NT_SUCCESS(St)) return FALSE;

    St = ZwQueryInformationFile(File, &IoSt, &Info, sizeof(Info), FileStandardInformation);
    ULONG FileSize = (NT_SUCCESS(St) && Info.EndOfFile.QuadPart > 8 && Info.EndOfFile.QuadPart <= 262144)
                       ? Info.EndOfFile.LowPart : 0;
    if (FileSize == 0) { ZwClose(File); return FALSE; }

    PUCHAR Tmp = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, FileSize, SANTONI_GPU_TAG);
    if (!Tmp) { ZwClose(File); return FALSE; }

    St = ZwReadFile(File, NULL, NULL, NULL, &IoSt, Tmp, FileSize, NULL, NULL);
    ZwClose(File);
    if (!NT_SUCCESS(St) || IoSt.Information <= 8) {
        ExFreePoolWithTag(Tmp, SANTONI_GPU_TAG);
        return FALSE;
    }

    // Linux adreno_fw_create_bo skips first 4 bytes (version header) of .fw file
    ULONG PayloadSz = (ULONG)IoSt.Information - 4UL;
    ULONG AllocSz   = (PayloadSz + 0xFFFUL) & ~0xFFFUL;
    ULONGLONG Pa    = 0;
    PVOID DmaVa     = AllocDma32(AllocSz, &Pa, MmNonCached);
    if (!DmaVa) {
        ExFreePoolWithTag(Tmp, SANTONI_GPU_TAG);
        return FALSE;
    }

    RtlCopyMemory(DmaVa, Tmp + 4, PayloadSz);
    KeMemoryBarrier();
    ExFreePoolWithTag(Tmp, SANTONI_GPU_TAG);

    *OutVa   = DmaVa;
    *OutPa   = Pa;
    *OutSize = PayloadSz;
    return TRUE;
}

static VOID RefreshLiveDiag(PSANTONI_GPU_DEV G)
{
    if (G->GpuBase && G->Info.Stage >= 2) {
        G->Info.RbbmStatus      = GpuRd(G, REG_A5XX_RBBM_STATUS);
        G->Info.RbbmInt0Status  = GpuRd(G, REG_A5XX_RBBM_INT_0_STATUS);
        G->Info.CpHwFault       = GpuRd(G, REG_A5XX_CP_HW_FAULT);
        G->Info.CpProtectStatus = GpuRd(G, REG_A5XX_CP_PROTECT_STATUS);
        G->Info.CpRbRptr        = GpuRd(G, REG_A5XX_CP_RB_RPTR);
        G->Info.CpRbWptr        = GpuRd(G, REG_A5XX_CP_RB_WPTR);
    }
    if (G->MemPtrsVa) {
        G->Info.LastFenceCompleted = G->MemPtrsVa->Fence;
    }
}

static VOID GpuBringUp(PSANTONI_GPU_DEV G)
{
    G->Info.Version          = SANTONI_GPU_VERSION;
    G->Info.GpuId            = 505;
    G->Info.ChipId           = 0x05000500ULL;
    G->Info.GmemBase         = 0x00100000ULL;
    G->Info.GmemSize         = 0x00022000UL; // 136 KB (128K + 8K)
    G->Info.MaxFreqMhz       = 200;
    G->Info.SelfTestExpected = 0xC0FFEE01UL;

    WriteRegDword(L"DbgStage", 0);

    // 1. Map GCC, GPU, and Adreno SMMU MMIO
    PHYSICAL_ADDRESS Pa;
    Pa.QuadPart = GCC_PHYS_BASE;  G->GccBase  = (PUCHAR)MmMapIoSpace(Pa, GCC_PHYS_SIZE,  MmNonCached);
    Pa.QuadPart = GPU_PHYS_BASE;  G->GpuBase  = (PUCHAR)MmMapIoSpace(Pa, GPU_PHYS_SIZE,  MmNonCached);
    Pa.QuadPart = SMMU_PHYS_BASE; G->SmmuBase = (PUCHAR)MmMapIoSpace(Pa, SMMU_PHYS_SIZE, MmNonCached);
    if (!G->GccBase || !G->GpuBase || !G->SmmuBase) {
        G->Info.LastError = 10;
        WriteRegDword(L"DbgLastError", 10);
        return;
    }
    G->Info.Stage = 1;
    WriteRegDword(L"DbgStage", 1);

    // Vote GPLL0 on for APCS (0x45000 BIT0) + SMMU clocks (0x4500C)
    Wr32(G->GccBase, 0x45000UL, Rd32(G->GccBase, 0x45000UL) | 1UL);
    ULONG Vote = Rd32(G->GccBase, GCC_APCS_SMMU_CLK_VOTE);
    Vote |= GCC_SMMU_VOTE_APSS_TCU | GCC_SMMU_VOTE_GFX_TCU | GCC_SMMU_VOTE_GFX_TBU |
            GCC_SMMU_VOTE_SMMU_CFG | GCC_SMMU_VOTE_GTCU_AHB;
    Wr32(G->GccBase, GCC_APCS_SMMU_CLK_VOTE, Vote);
    KeStallExecutionProcessor(50);
    G->Info.GccSmmuVote = Rd32(G->GccBase, GCC_APCS_SMMU_CLK_VOTE);

    // Configure gfx3d_clk_src RCG on MSM8937/MSM8940 (gcc_parent_map_14: GPLL0 = SRC_SEL 1!)
    // GPLL0 (800 MHz, SRC_SEL=1) / 4 (HID=7) = 200 MHz, with FORCE_ENABLE_RCG (ROOT_EN=BIT1 | UPDATE=BIT0)
    Wr32(G->GccBase, GCC_GFX3D_CFG_RCGR, (1UL << 8) | 7UL);
    Wr32(G->GccBase, GCC_GFX3D_CMD_RCGR, 0x00000003UL); // ROOT_EN | UPDATE
    for (ULONG i = 0; i < 2000; i++) {
        if ((Rd32(G->GccBase, GCC_GFX3D_CMD_RCGR) & 1UL) == 0) break;
        KeStallExecutionProcessor(10);
    }

    BOOLEAN CxOk = EnableGdsc(G->GccBase, GCC_OXILI_CX_GDSCR, 0);
    BOOLEAN GxOk = EnableGdsc(G->GccBase, GCC_OXILI_GX_GDSCR, GCC_OXILI_CLAMP_IO_CTRL);
    G->Info.GccCxGdsc = Rd32(G->GccBase, GCC_OXILI_CX_GDSCR);
    G->Info.GccGxGdsc = Rd32(G->GccBase, GCC_OXILI_GX_GDSCR);

    BOOLEAN AhbOk  = EnableCbcr(G->GccBase, GCC_OXILI_AHB_CBCR);
    BOOLEAN AonOk  = EnableCbcr(G->GccBase, GCC_OXILI_AON_CBCR);
    BOOLEAN GfxOk  = EnableCbcr(G->GccBase, GCC_OXILI_GFX3D_CBCR);
    (void)EnableCbcr(G->GccBase, GCC_OXILI_GMEM_CBCR);
    (void)EnableCbcr(G->GccBase, GCC_BIMC_GPU_CBCR);
    BOOLEAN BimcOk = EnableCbcr(G->GccBase, GCC_BIMC_GFX_CBCR);
    (void)EnableCbcr(G->GccBase, GCC_OXILI_TIMER_CBCR);

    G->Info.GccAhbCbcr     = Rd32(G->GccBase, GCC_OXILI_AHB_CBCR);
    G->Info.GccAonCbcr     = Rd32(G->GccBase, GCC_OXILI_AON_CBCR);
    G->Info.GccGfx3dCbcr   = Rd32(G->GccBase, GCC_OXILI_GFX3D_CBCR);
    G->Info.GccBimcGfxCbcr = Rd32(G->GccBase, GCC_BIMC_GFX_CBCR);

    WriteRegDword(L"DbgGccGxGdsc", G->Info.GccGxGdsc);
    WriteRegDword(L"DbgGccGfx3d",  G->Info.GccGfx3dCbcr);
    WriteRegDword(L"DbgGccAhb",    G->Info.GccAhbCbcr);

    if (!GxOk || !AhbOk || !GfxOk) {
        G->Info.LastError = (!CxOk) ? 21 : (!GxOk ? 22 : (!AhbOk ? 23 : 24));
        WriteRegDword(L"DbgLastError", G->Info.LastError);
        return;
    }
    (void)AonOk;
    (void)BimcOk;
    G->Info.Stage = 2;
    WriteRegDword(L"DbgStage", 2);

    // 3. Probe Adreno 505 AlwaysOn counter & Adreno SMMU (bypass mode)
    ULONGLONG Ao1 = ((ULONGLONG)GpuRd(G, REG_A5XX_RBBM_ALWAYSON_COUNTER_HI) << 32) |
                     (ULONGLONG)GpuRd(G, REG_A5XX_RBBM_ALWAYSON_COUNTER_LO);
    KeStallExecutionProcessor(500);
    ULONGLONG Ao2 = ((ULONGLONG)GpuRd(G, REG_A5XX_RBBM_ALWAYSON_COUNTER_HI) << 32) |
                     (ULONGLONG)GpuRd(G, REG_A5XX_RBBM_ALWAYSON_COUNTER_LO);
    G->Info.AlwaysOnBefore = Ao1;
    G->Info.AlwaysOnAfter  = Ao2;
    WriteRegDword(L"DbgAlwaysOnDelta", (ULONG)(Ao2 - Ao1));

    // Inspect & configure Adreno SMMU (0x01C40000) for 1:1 physical bypass
    G->Info.SmmuIdr0      = Rd32(G->SmmuBase, ARM_SMMU_GR0_IDR0);
    G->Info.SmmuIdr1      = Rd32(G->SmmuBase, ARM_SMMU_GR0_IDR1);
    G->Info.SmmuCr0Before = Rd32(G->SmmuBase, ARM_SMMU_GR0_sCR0);

    // Enable global client bypass (CLIENTPD = BIT0) & set SID 0 S2CR = BYPASS (1 << 16)
    Wr32(G->SmmuBase, ARM_SMMU_GR0_sCR0, G->Info.SmmuCr0Before | 1UL);
    Wr32(G->SmmuBase, ARM_SMMU_GR0_SMR(0), 0UL);
    Wr32(G->SmmuBase, ARM_SMMU_GR0_S2CR(0), (1UL << 16));
    KeMemoryBarrier();
    G->Info.SmmuCr0After = Rd32(G->SmmuBase, ARM_SMMU_GR0_sCR0);
    G->Info.SmmuS2cr0    = Rd32(G->SmmuBase, ARM_SMMU_GR0_S2CR(0));

    // Also inspect Context Bank 0 (offset = num_pages * page_size -> half of 64KB = 0x8000 if 4KB pages)
    if (G->Info.SmmuIdr1 != 0 && G->Info.SmmuIdr1 != 0xFFFFFFFFUL) {
        ULONG PageShift = (G->Info.SmmuIdr1 & (1UL << 31)) ? 16UL : 12UL;
        ULONG NumPages  = 1UL << (((G->Info.SmmuIdr1 >> 28) & 0x7UL) + 1UL);
        ULONG CbBaseOff = NumPages << PageShift;
        if (CbBaseOff < SMMU_PHYS_SIZE) {
            ULONG Sctlr = Rd32(G->SmmuBase, CbBaseOff + ARM_SMMU_CB_SCTLR);
            if (Sctlr & 1UL) {
                Wr32(G->SmmuBase, CbBaseOff + ARM_SMMU_CB_SCTLR, Sctlr & ~1UL);
            }
            G->Info.SmmuCb0Sctlr = Rd32(G->SmmuBase, CbBaseOff + ARM_SMMU_CB_SCTLR);
            G->Info.SmmuCb0Fsr   = Rd32(G->SmmuBase, CbBaseOff + ARM_SMMU_CB_FSR);
        }
    }

    WriteRegDword(L"DbgSmmuIdr0",   G->Info.SmmuIdr0);
    WriteRegDword(L"DbgSmmuCr0Aft", G->Info.SmmuCr0After);
    WriteRegDword(L"DbgSmmuS2cr0",  G->Info.SmmuS2cr0);
    G->Info.Stage = 3;
    WriteRegDword(L"DbgStage", 3);

    // 4. Load a530_pm4.fw and a530_pfp.fw + allocate CP Ringbuffer & MemPtrs
    if (!LoadFwFileToDma(L"\\SystemRoot\\System32\\drivers\\a530_pm4.fw", &G->Pm4FwVa, &G->Pm4FwPa, &G->Pm4FwSize)) {
        G->Info.LastError = 31;
        WriteRegDword(L"DbgLastError", 31);
        return;
    }
    if (!LoadFwFileToDma(L"\\SystemRoot\\System32\\drivers\\a530_pfp.fw", &G->PfpFwVa, &G->PfpFwPa, &G->PfpFwSize)) {
        G->Info.LastError = 32;
        WriteRegDword(L"DbgLastError", 32);
        return;
    }
    G->Info.Pm4FwSize = G->Pm4FwSize;
    G->Info.PfpFwSize = G->PfpFwSize;

    // Check WHERE_AM_I microcode support (exact Linux a5xx_ucode_check_version)
    {
        PULONG PfpDw = (PULONG)G->PfpFwVa;
        if (((PfpDw[0] & 0xFUL) == 0xAUL) && ((PfpDw[2] & 0xFUL) >= 1UL)) {
            G->HasWhereAmI = TRUE;
        }
    }

    G->RbVa      = (PULONG)AllocDma32(GPU_RB_SIZE_BYTES, &G->RbPa, MmNonCached);
    G->MemPtrsVa = (GPU_MEMPTRS *)AllocDma32(PAGE_SIZE, &G->MemPtrsPa, MmNonCached);
    if (!G->RbVa || !G->MemPtrsVa) {
        G->Info.LastError = 33;
        WriteRegDword(L"DbgLastError", 33);
        return;
    }
    G->RbWptr = 0;
    G->Info.Stage = 4;
    WriteRegDword(L"DbgStage", 4);

    // 5. Adreno 505 Hardware Register Init (exact Linux a5xx_hw_init for A505!)
    GpuWr(G, REG_A5XX_VBIF_ROUND_ROBIN_QOS_ARB, 0x00000003UL);
    GpuWr(G, REG_A5XX_RBBM_PERFCTR_GPU_BUSY_MASKED, 0xFFFFFFFFUL);
    GpuWr(G, REG_A5XX_RBBM_AHB_CNTL0, 0x00000001UL);
    GpuWr(G, REG_A5XX_RBBM_INTERFACE_HANG_INT_CNTL, (1UL << 30) | 0xFFFFUL);
    GpuWr(G, REG_A5XX_RBBM_PERFCTR_CNTL, 0x01UL);
    GpuWr(G, REG_A5XX_CP_PERFCTR_CP_SEL_0, 0x00UL);  // PERF_CP_ALWAYS_COUNT
    GpuWr(G, REG_A5XX_RBBM_PERFCTR_RBBM_SEL_0, 6UL);
    GpuWr(G, REG_A5XX_SP_PERFCTR_SP_SEL_0, 0x00UL);

    GpuWr(G, REG_A5XX_UCHE_CACHE_WAYS, 0x02UL);
    GpuWr64(G, REG_A5XX_UCHE_TRAP_BASE_LO,       0x0001FFFFFFFF0000ULL);
    GpuWr64(G, REG_A5XX_UCHE_WRITE_THRU_BASE_LO, 0x0001FFFFFFFF0000ULL);
    GpuWr64(G, REG_A5XX_UCHE_GMEM_RANGE_MIN_LO,  0x0000000000100000ULL);
    GpuWr64(G, REG_A5XX_UCHE_GMEM_RANGE_MAX_LO,  0x0000000000100000ULL + 0x22000ULL - 1ULL);

    // A505 CP queue thresholds
    GpuWr(G, REG_A5XX_CP_MEQ_THRESHOLDS,   0x00000020UL);
    GpuWr(G, REG_A5XX_CP_MERCIU_SIZE,      0x00000400UL);
    GpuWr(G, REG_A5XX_CP_ROQ_THRESHOLDS_2, 0x40000030UL);
    GpuWr(G, REG_A5XX_CP_ROQ_THRESHOLDS_1, 0x20100D0AUL);

    // A505 quirks: TWO_PASS_USE_WFI + RB DP2 clock gating disable
    GpuWr(G, REG_A5XX_PC_DBG_ECO_CNTL, (0x100UL << 11) | (0x100UL << 22) | (1UL << 8));
    GpuRmw(G, REG_A5XX_RB_DBG_ECO_CNTL, 0, (1UL << 9));
    GpuWr(G, REG_A5XX_UCHE_MODE_CNTL, (1UL << 29));
    GpuWr(G, REG_A5XX_CP_CHICKEN_DBG, 0x02000000UL);
    GpuWr(G, REG_A5XX_RBBM_AHB_CNTL1, 0xA6FFFFFFUL);

    // Hardware Clock Gating (a50x_hwcg)
    for (ULONG i = 0; i < RTL_NUMBER_OF(gA50xHwcg); i++) {
        GpuWr(G, gA50xHwcg[i].Reg, gA50xHwcg[i].Val);
    }
    GpuWr(G, REG_A5XX_RBBM_CLOCK_CNTL, 0xAAA8AA00UL);
    GpuWr(G, REG_A5XX_RBBM_ISDB_CNT,   0x00000182UL);
    GpuWr(G, REG_A5XX_RBBM_AHB_CNTL2,  0x0000003FUL);

    // Highest bank bit = 14 (hbb = 14 - 13 = 1)
    GpuWr(G, REG_A5XX_TPL1_MODE_CNTL, 1UL << 7);
    GpuWr(G, REG_A5XX_RB_MODE_CNTL,   1UL << 1);

    // Disable ALLFLATOPTDIS + A505 LMLOADKILL_DISABLE quirk
    GpuRmw(G, REG_A5XX_VPC_DBG_ECO_CNTL, 0, (1UL << 10) | (1UL << 23));
    GpuRmw(G, REG_A5XX_HLSQ_DBG_ECO_CNTL, (1UL << 18), 0);

    // CP Protected Registers
    GpuWr(G, REG_A5XX_CP_PROTECT_CNTL, 0x00000007UL);
    GpuWr(G, REG_A5XX_CP_PROTECT(0),  AdrenoProtectRw(0x04, 4));
    GpuWr(G, REG_A5XX_CP_PROTECT(1),  AdrenoProtectRw(0x08, 8));
    GpuWr(G, REG_A5XX_CP_PROTECT(2),  AdrenoProtectRw(0x10, 16));
    GpuWr(G, REG_A5XX_CP_PROTECT(3),  AdrenoProtectRw(0x20, 32));
    GpuWr(G, REG_A5XX_CP_PROTECT(4),  AdrenoProtectRw(0x40, 64));
    GpuWr(G, REG_A5XX_CP_PROTECT(5),  AdrenoProtectRw(0x80, 64));
    GpuWr(G, REG_A5XX_CP_PROTECT(6),  AdrenoProtectRw(REG_A5XX_RBBM_SECVID_TSB_TRUSTED_BASE_LO, 16));
    GpuWr(G, REG_A5XX_CP_PROTECT(7),  AdrenoProtectRw(REG_A5XX_RBBM_SECVID_TRUST_CNTL, 2));
    GpuWr(G, REG_A5XX_CP_PROTECT(8),  AdrenoProtectRw(0x800, 64));
    GpuWr(G, REG_A5XX_CP_PROTECT(9),  AdrenoProtectRw(0x840, 8));
    GpuWr(G, REG_A5XX_CP_PROTECT(10), AdrenoProtectRw(0x880, 32));
    GpuWr(G, REG_A5XX_CP_PROTECT(11), AdrenoProtectRw(0xAA0, 1));
    GpuWr(G, REG_A5XX_CP_PROTECT(12), AdrenoProtectRw(0xCC0, 1));
    GpuWr(G, REG_A5XX_CP_PROTECT(13), AdrenoProtectRw(0xCF0, 2));
    GpuWr(G, REG_A5XX_CP_PROTECT(14), AdrenoProtectRw(0xE68, 8));
    GpuWr(G, REG_A5XX_CP_PROTECT(15), AdrenoProtectRw(0xE70, 16));
    GpuWr(G, REG_A5XX_CP_PROTECT(16), AdrenoProtectRw(0xE80, 16));
    GpuWr(G, REG_A5XX_CP_PROTECT(17), AdrenoProtectRw(0x10000, 0x8000));

    GpuWr(G,   REG_A5XX_RBBM_SECVID_TSB_CNTL, 0);
    GpuWr64(G, REG_A5XX_RBBM_SECVID_TSB_TRUSTED_BASE_LO, 0);
    GpuWr(G,   REG_A5XX_RBBM_SECVID_TSB_TRUSTED_SIZE, 0);

    // 64-bit addressing mode across all GPU blocks
    GpuWr(G, REG_A5XX_CP_ADDR_MODE_CNTL,              1UL);
    GpuWr(G, REG_A5XX_VSC_ADDR_MODE_CNTL,             1UL);
    GpuWr(G, REG_A5XX_GRAS_ADDR_MODE_CNTL,            1UL);
    GpuWr(G, REG_A5XX_RB_ADDR_MODE_CNTL,              1UL);
    GpuWr(G, REG_A5XX_PC_ADDR_MODE_CNTL,              1UL);
    GpuWr(G, REG_A5XX_HLSQ_ADDR_MODE_CNTL,            1UL);
    GpuWr(G, REG_A5XX_VFD_ADDR_MODE_CNTL,             1UL);
    GpuWr(G, REG_A5XX_VPC_ADDR_MODE_CNTL,             1UL);
    GpuWr(G, REG_A5XX_UCHE_ADDR_MODE_CNTL,            1UL);
    GpuWr(G, REG_A5XX_SP_ADDR_MODE_CNTL,              1UL);
    GpuWr(G, REG_A5XX_TPL1_ADDR_MODE_CNTL,            1UL);
    GpuWr(G, REG_A5XX_RBBM_SECVID_TSB_ADDR_MODE_CNTL, 1UL);

    // Program microcode & ringbuffer physical addresses
    GpuWr64(G, REG_A5XX_CP_ME_INSTR_BASE_LO,  G->Pm4FwPa);
    GpuWr64(G, REG_A5XX_CP_PFP_INSTR_BASE_LO, G->PfpFwPa);
    GpuWr64(G, REG_A5XX_CP_RB_BASE_LO,        G->RbPa);
    GpuWr(G,   REG_A5XX_CP_RB_CNTL,           GPU_RB_CNTL_VAL);
    GpuWr64(G, REG_A5XX_CP_RB_RPTR_ADDR_LO,   G->MemPtrsPa);
    GpuWr(G,   REG_A5XX_RBBM_INT_0_MASK,      0UL);
    GpuWr(G,   REG_A5XX_RBBM_INT_CLEAR_CMD,   0xFFFFFFFFUL);

    G->Info.Stage = 5;
    WriteRegDword(L"DbgStage", 5);

    // 6. Un-halt CP PFP & ME micro-engines and run CP_ME_INIT!
    GpuWr(G, REG_A5XX_CP_PFP_ME_CNTL, 0UL);

    RbEmit(G, Pkt7(CP_ME_INIT, 8));
    RbEmit(G, 0x0000002FUL);
    RbEmit(G, 0x00000003UL); // Multiple hardware contexts
    RbEmit(G, 0x20000000UL); // Error detection
    RbEmit(G, 0x00000000UL);
    RbEmit(G, 0x00000000UL);
    RbEmit(G, 0x0000000BUL); // A505 token end sync workaround
    RbEmit(G, 0x00000000UL);
    RbEmit(G, 0x00000000UL);
    RbFlush(G, TRUE);

    if (!WaitGpuIdle(G, 500)) {
        G->Info.LastError = 51;
        RefreshLiveDiag(G);
        WriteRegDword(L"DbgLastError", 51);
        WriteRegDword(L"DbgCpRptr",    G->Info.CpRbRptr);
        WriteRegDword(L"DbgRbbmStat",  G->Info.RbbmStatus);
        return;
    }

    // Exit secure mode (A505 has no zap shader — direct RBBM_SECVID_TRUST_CNTL = 0!)
    G->Info.SecvidTrustBefore = GpuRd(G, REG_A5XX_RBBM_SECVID_TRUST_CNTL);
    GpuWr(G, REG_A5XX_RBBM_SECVID_TRUST_CNTL, 0UL);
    KeMemoryBarrier();
    G->Info.SecvidTrustAfter = GpuRd(G, REG_A5XX_RBBM_SECVID_TRUST_CNTL);

    G->Info.Stage = 6;
    WriteRegDword(L"DbgStage", 6);

    // 7. Hardware DMA Self-Test: CP_MEM_WRITE -> 0xC0FFEE01 + CACHE_FLUSH_TS fence -> 1!
    G->MemPtrsVa->SelfTestVal = 0;
    G->MemPtrsVa->Fence       = 0;
    KeMemoryBarrier();

    ULONGLONG TestValPa = G->MemPtrsPa + FIELD_OFFSET(GPU_MEMPTRS, SelfTestVal);
    ULONGLONG FencePa   = G->MemPtrsPa + FIELD_OFFSET(GPU_MEMPTRS, Fence);

    RbEmit(G, Pkt7(CP_MEM_WRITE, 3));
    RbEmit(G, (ULONG)(TestValPa & 0xFFFFFFFFULL));
    RbEmit(G, (ULONG)(TestValPa >> 32));
    RbEmit(G, 0xC0FFEE01UL);

    RbEmit(G, Pkt7(CP_EVENT_WRITE, 4));
    RbEmit(G, CACHE_FLUSH_TS);
    RbEmit(G, (ULONG)(FencePa & 0xFFFFFFFFULL));
    RbEmit(G, (ULONG)(FencePa >> 32));
    RbEmit(G, 1UL);

    G->NextFence = 1;
    G->Info.LastFenceSubmitted = 1;
    RbFlush(G, TRUE);

    (void)WaitFence(G, 1UL, 500);
    KeMemoryBarrier();

    G->Info.SelfTestActual = G->MemPtrsVa->SelfTestVal;
    G->Info.SelfTestFence  = G->MemPtrsVa->Fence;
    RefreshLiveDiag(G);

    if (G->Info.SelfTestActual == 0xC0FFEE01UL && G->Info.SelfTestFence == 1UL) {
        G->Info.Stage = 7; // 100% VERIFIED REAL ADRENO 505 HARDWARE EXECUTION!
        WriteRegDword(L"DbgStage", 7);
        WriteRegDword(L"DbgSelfTest", G->Info.SelfTestActual);
    } else {
        G->Info.LastError = 61;
        WriteRegDword(L"DbgLastError", 61);
        WriteRegDword(L"DbgSelfTest",  G->Info.SelfTestActual);
    }
}

// ============================================================================
// BO Allocation, Cleanup & Command Submission IOCTLs
// ============================================================================

static VOID FreeBoSlot(GPU_BO *Bo, BOOLEAN SameProcess)
{
    if (!Bo->InUse) return;
    if (Bo->Mdl && Bo->UserVa) {
        KAPC_STATE Apc;
        BOOLEAN Attached = FALSE;
        if (!SameProcess && Bo->OwnerProcess && Bo->OwnerProcess != PsGetCurrentProcess()) {
            KeStackAttachProcess(Bo->OwnerProcess, &Apc);
            Attached = TRUE;
        }
        MmUnmapLockedPages(Bo->UserVa, Bo->Mdl);
        if (Attached) KeUnstackDetachProcess(&Apc);
        Bo->UserVa = NULL;
    }
    if (Bo->Mdl) {
        IoFreeMdl(Bo->Mdl);
        Bo->Mdl = NULL;
    }
    if (Bo->KernelVa) {
        MmFreeContiguousMemory(Bo->KernelVa);
        Bo->KernelVa = NULL;
    }
    if (Bo->OwnerProcess) {
        ObDereferenceObject(Bo->OwnerProcess);
        Bo->OwnerProcess = NULL;
    }
    RtlZeroMemory(Bo, sizeof(*Bo));
}

static NTSTATUS HandleBoAlloc(PSANTONI_GPU_DEV G, PFILE_OBJECT FileObj, const SANTONI_GPU_BO_ALLOC_REQ *Req, SANTONI_GPU_BO_ALLOC_RSP *Rsp)
{
    if (Req->Size == 0 || Req->Size > (64ULL * 1024ULL * 1024ULL)) return STATUS_INVALID_PARAMETER;
    ULONGLONG AlignedSz = (Req->Size + 0xFFFULL) & ~0xFFFULL;

    ExAcquireFastMutex(&G->GpuMutex);
    ULONG Slot = MAX_GPU_BOS;
    for (ULONG i = 0; i < MAX_GPU_BOS; i++) {
        if (!G->Bos[i].InUse) { Slot = i; break; }
    }
    if (Slot == MAX_GPU_BOS) {
        ExReleaseFastMutex(&G->GpuMutex);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    MEMORY_CACHING_TYPE Cache = (Req->Flags & 1UL) ? MmCached : MmWriteCombined;
    ULONGLONG Pa = 0;
    PVOID Kva = AllocDma32((SIZE_T)AlignedSz, &Pa, Cache);
    if (!Kva) {
        ExReleaseFastMutex(&G->GpuMutex);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    PMDL Mdl = IoAllocateMdl(Kva, (ULONG)AlignedSz, FALSE, FALSE, NULL);
    if (!Mdl) {
        MmFreeContiguousMemory(Kva);
        ExReleaseFastMutex(&G->GpuMutex);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    MmBuildMdlForNonPagedPool(Mdl);

    PVOID Uva = NULL;
    __try {
        Uva = MmMapLockedPagesSpecifyCache(Mdl, UserMode, Cache, NULL, FALSE, NormalPagePriority);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Uva = NULL;
    }
    if (!Uva) {
        IoFreeMdl(Mdl);
        MmFreeContiguousMemory(Kva);
        ExReleaseFastMutex(&G->GpuMutex);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    ULONG Handle = ++G->NextBoHandle;
    if (Handle == 0) Handle = ++G->NextBoHandle;

    PEPROCESS Proc = PsGetCurrentProcess();
    ObReferenceObject(Proc);

    GPU_BO *Bo = &G->Bos[Slot];
    Bo->InUse        = TRUE;
    Bo->Handle       = Handle;
    Bo->OwnerFile    = FileObj;
    Bo->OwnerProcess = Proc;
    Bo->KernelVa     = Kva;
    Bo->PhysAddr     = Pa;
    Bo->Size         = AlignedSz;
    Bo->Mdl          = Mdl;
    Bo->UserVa       = Uva;

    Rsp->Handle    = Handle;
    Rsp->Reserved  = 0;
    Rsp->GpuIova   = Pa;
    Rsp->CpuUserVa = (ULONGLONG)(ULONG_PTR)Uva;
    Rsp->Size      = AlignedSz;

    ExReleaseFastMutex(&G->GpuMutex);
    return STATUS_SUCCESS;
}

static NTSTATUS HandleBoFree(PSANTONI_GPU_DEV G, PFILE_OBJECT FileObj, ULONG Handle)
{
    ExAcquireFastMutex(&G->GpuMutex);
    for (ULONG i = 0; i < MAX_GPU_BOS; i++) {
        if (G->Bos[i].InUse && G->Bos[i].Handle == Handle && G->Bos[i].OwnerFile == FileObj) {
            FreeBoSlot(&G->Bos[i], TRUE);
            ExReleaseFastMutex(&G->GpuMutex);
            return STATUS_SUCCESS;
        }
    }
    ExReleaseFastMutex(&G->GpuMutex);
    return STATUS_NOT_FOUND;
}

static NTSTATUS HandleSubmit(PSANTONI_GPU_DEV G, const SANTONI_GPU_SUBMIT_REQ *Req, SANTONI_GPU_SUBMIT_RSP *Rsp)
{
    if (G->Info.Stage < 7) return STATUS_DEVICE_NOT_READY;
    if (Req->NrCmds > SANTONI_GPU_MAX_SUBMIT_CMDS) return STATUS_INVALID_PARAMETER;

    ExAcquireFastMutex(&G->GpuMutex);

    // Ensure enough ringbuffer room (worst case: NrCmds*4 + 16 dwords)
    ULONG NeedDw = Req->NrCmds * 4UL + 20UL;
    for (ULONG wait = 0; wait < 2000; wait++) {
        ULONG Rptr = G->HasWhereAmI ? G->MemPtrsVa->Rptr : GpuRd(G, REG_A5XX_CP_RB_RPTR);
        ULONG Used = (G->RbWptr - Rptr) % GPU_RB_SIZE_DWORDS;
        if ((GPU_RB_SIZE_DWORDS - 1UL - Used) >= NeedDw) break;
        SleepMs(1);
    }

    // Emit each IB1 command buffer via CP_INDIRECT_BUFFER_PFE
    for (ULONG i = 0; i < Req->NrCmds; i++) {
        if (Req->Cmds[i].SizeDw == 0 || Req->Cmds[i].Iova == 0) continue;
        RbEmit(G, Pkt7(CP_INDIRECT_BUFFER_PFE, 3));
        RbEmit(G, (ULONG)(Req->Cmds[i].Iova & 0xFFFFFFFFULL));
        RbEmit(G, (ULONG)(Req->Cmds[i].Iova >> 32));
        RbEmit(G, Req->Cmds[i].SizeDw);
    }

    // Reset render mode to NULL (0) after IB1 batch
    RbEmit(G, Pkt7(CP_SET_RENDER_MODE, 5));
    RbEmit(G, 0UL); RbEmit(G, 0UL); RbEmit(G, 0UL); RbEmit(G, 0UL); RbEmit(G, 0UL);

    ULONG Fence = ++G->NextFence;
    if (Fence == 0) Fence = ++G->NextFence;

    // Write fence to scratch reg + CACHE_FLUSH_TS to memory
    RbEmit(G, Pkt4(REG_A5XX_CP_SCRATCH_REG(2), 1));
    RbEmit(G, Fence);

    ULONGLONG FencePa = G->MemPtrsPa + FIELD_OFFSET(GPU_MEMPTRS, Fence);
    RbEmit(G, Pkt7(CP_EVENT_WRITE, 4));
    RbEmit(G, CACHE_FLUSH_TS);
    RbEmit(G, (ULONG)(FencePa & 0xFFFFFFFFULL));
    RbEmit(G, (ULONG)(FencePa >> 32));
    RbEmit(G, Fence);

    G->Info.LastFenceSubmitted = Fence;
    RbFlush(G, TRUE);

    Rsp->Fence    = Fence;
    Rsp->Reserved = 0;

    ExReleaseFastMutex(&G->GpuMutex);
    return STATUS_SUCCESS;
}

// ============================================================================
// WDM Dispatch Routines & DriverEntry / Unload
// ============================================================================

static NTSTATUS GpuCreate(PDEVICE_OBJECT Dev, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Dev);
    Irp->IoStatus.Status      = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS GpuCleanupClose(PDEVICE_OBJECT Dev, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Dev);
    PIO_STACK_LOCATION Sp = IoGetCurrentIrpStackLocation(Irp);
    if (gGpu && Sp->MajorFunction == IRP_MJ_CLEANUP && Sp->FileObject) {
        ExAcquireFastMutex(&gGpu->GpuMutex);
        // Wait briefly for in-flight GPU work before freeing a closing process's BOs
        if (gGpu->Info.Stage >= 7 && gGpu->NextFence > 0) {
            (void)WaitFence(gGpu, gGpu->NextFence, 500);
        }
        for (ULONG i = 0; i < MAX_GPU_BOS; i++) {
            if (gGpu->Bos[i].InUse && gGpu->Bos[i].OwnerFile == Sp->FileObject) {
                FreeBoSlot(&gGpu->Bos[i], TRUE);
            }
        }
        ExReleaseFastMutex(&gGpu->GpuMutex);
    }
    Irp->IoStatus.Status      = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS GpuIoctl(PDEVICE_OBJECT Dev, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Dev);
    PIO_STACK_LOCATION Sp   = IoGetCurrentIrpStackLocation(Irp);
    ULONG              Code = Sp->Parameters.DeviceIoControl.IoControlCode;
    ULONG              InL  = Sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG              OutL = Sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID              Buf  = Irp->AssociatedIrp.SystemBuffer;
    NTSTATUS           St   = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR          Info = 0;

    PSANTONI_GPU_DEV G = gGpu;
    if (!G) {
        St = STATUS_DEVICE_NOT_READY;
    } else if (Code == IOCTL_SANTONI_GPU_GET_INFO) {
        if (Buf && OutL >= sizeof(SANTONI_GPU_INFO)) {
            ExAcquireFastMutex(&G->GpuMutex);
            RefreshLiveDiag(G);
            RtlCopyMemory(Buf, &G->Info, sizeof(SANTONI_GPU_INFO));
            ExReleaseFastMutex(&G->GpuMutex);
            St = STATUS_SUCCESS; Info = sizeof(SANTONI_GPU_INFO);
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_GPU_BO_ALLOC) {
        if (Buf && InL >= sizeof(SANTONI_GPU_BO_ALLOC_REQ) && OutL >= sizeof(SANTONI_GPU_BO_ALLOC_RSP)) {
            SANTONI_GPU_BO_ALLOC_REQ Req = *(const SANTONI_GPU_BO_ALLOC_REQ *)Buf;
            St = HandleBoAlloc(G, Sp->FileObject, &Req, (SANTONI_GPU_BO_ALLOC_RSP *)Buf);
            if (NT_SUCCESS(St)) Info = sizeof(SANTONI_GPU_BO_ALLOC_RSP);
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_GPU_BO_FREE) {
        if (Buf && InL >= sizeof(SANTONI_GPU_BO_FREE_REQ)) {
            St = HandleBoFree(G, Sp->FileObject, ((const SANTONI_GPU_BO_FREE_REQ *)Buf)->Handle);
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_GPU_SUBMIT) {
        if (Buf && InL >= sizeof(SANTONI_GPU_SUBMIT_REQ) && OutL >= sizeof(SANTONI_GPU_SUBMIT_RSP)) {
            SANTONI_GPU_SUBMIT_REQ *ReqCopy = (SANTONI_GPU_SUBMIT_REQ *)ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(SANTONI_GPU_SUBMIT_REQ), SANTONI_GPU_TAG);
            if (ReqCopy) {
                RtlCopyMemory(ReqCopy, Buf, sizeof(SANTONI_GPU_SUBMIT_REQ));
                St = HandleSubmit(G, ReqCopy, (SANTONI_GPU_SUBMIT_RSP *)Buf);
                ExFreePoolWithTag(ReqCopy, SANTONI_GPU_TAG);
                if (NT_SUCCESS(St)) Info = sizeof(SANTONI_GPU_SUBMIT_RSP);
            } else St = STATUS_INSUFFICIENT_RESOURCES;
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_GPU_WAIT_FENCE) {
        if (Buf && InL >= sizeof(SANTONI_GPU_WAIT_FENCE_REQ)) {
            const SANTONI_GPU_WAIT_FENCE_REQ *Req = (const SANTONI_GPU_WAIT_FENCE_REQ *)Buf;
            if (G->Info.Stage < 7) St = STATUS_DEVICE_NOT_READY;
            else St = WaitFence(G, Req->Fence, Req->TimeoutMs) ? STATUS_SUCCESS : STATUS_IO_TIMEOUT;
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_GPU_GET_TIMESTAMP) {
        if (Buf && OutL >= sizeof(SANTONI_GPU_TIMESTAMP_RSP)) {
            ULONGLONG Ts = 0;
            if (G->GpuBase && G->Info.Stage >= 2) {
                ULONG Hi1, Lo, Hi2;
                do {
                    Hi1 = GpuRd(G, REG_A5XX_RBBM_ALWAYSON_COUNTER_HI);
                    Lo  = GpuRd(G, REG_A5XX_RBBM_ALWAYSON_COUNTER_LO);
                    Hi2 = GpuRd(G, REG_A5XX_RBBM_ALWAYSON_COUNTER_HI);
                } while (Hi1 != Hi2);
                Ts = ((ULONGLONG)Hi1 << 32) | (ULONGLONG)Lo;
            }
            ((SANTONI_GPU_TIMESTAMP_RSP *)Buf)->Timestamp = Ts;
            St = STATUS_SUCCESS; Info = sizeof(SANTONI_GPU_TIMESTAMP_RSP);
        } else St = STATUS_BUFFER_TOO_SMALL;
    }

    Irp->IoStatus.Status      = St;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return St;
}

static VOID GpuUnload(PDRIVER_OBJECT Drv)
{
    UNREFERENCED_PARAMETER(Drv);
    UNICODE_STRING SymName;
    RtlInitUnicodeString(&SymName, SANTONI_GPU_DOS_NAME);
    IoDeleteSymbolicLink(&SymName);

    PSANTONI_GPU_DEV G = gGpu;
    gGpu = NULL;
    if (G) {
        for (ULONG i = 0; i < MAX_GPU_BOS; i++) {
            FreeBoSlot(&G->Bos[i], FALSE);
        }
        if (G->GpuBase && G->Info.Stage >= 5) {
            GpuWr(G, REG_A5XX_CP_PFP_ME_CNTL, 0x3UL); // Halt PFP & ME
            GpuWr(G, REG_A5XX_VBIF_XIN_HALT_CTRL0, 0x7UL);
            for (ULONG i = 0; i < 1000; i++) {
                if ((GpuRd(G, REG_A5XX_VBIF_XIN_HALT_CTRL1) & 0x7UL) == 0x7UL) break;
                KeStallExecutionProcessor(10);
            }
        }
        if (G->MemPtrsVa) MmFreeContiguousMemory(G->MemPtrsVa);
        if (G->RbVa)      MmFreeContiguousMemory(G->RbVa);
        if (G->PfpFwVa)   MmFreeContiguousMemory(G->PfpFwVa);
        if (G->Pm4FwVa)   MmFreeContiguousMemory(G->Pm4FwVa);
        if (G->SmmuBase)  MmUnmapIoSpace(G->SmmuBase, SMMU_PHYS_SIZE);
        if (G->GpuBase)   MmUnmapIoSpace(G->GpuBase,  GPU_PHYS_SIZE);
        if (G->GccBase)   MmUnmapIoSpace(G->GccBase,  GCC_PHYS_SIZE);
        if (G->DeviceObject) IoDeleteDevice(G->DeviceObject);
        ExFreePoolWithTag(G, SANTONI_GPU_TAG);
    }
}

NTSTATUS DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING RegPath)
{
    UNREFERENCED_PARAMETER(RegPath);

    PSANTONI_GPU_DEV G = (PSANTONI_GPU_DEV)ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*G), SANTONI_GPU_TAG);
    if (!G) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(G, sizeof(*G));
    ExInitializeFastMutex(&G->GpuMutex);

    UNICODE_STRING DevName, SymName;
    RtlInitUnicodeString(&DevName, L"\\Device\\SantoniGpu");
    RtlInitUnicodeString(&SymName, SANTONI_GPU_DOS_NAME);

    NTSTATUS St = IoCreateDevice(Drv, 0, &DevName, FILE_DEVICE_VIDEO, 0, FALSE, &G->DeviceObject);
    if (!NT_SUCCESS(St)) {
        ExFreePoolWithTag(G, SANTONI_GPU_TAG);
        return St;
    }

    St = IoCreateSymbolicLink(&SymName, &DevName);
    if (!NT_SUCCESS(St)) {
        IoDeleteDevice(G->DeviceObject);
        ExFreePoolWithTag(G, SANTONI_GPU_TAG);
        return St;
    }

    Drv->DriverUnload                         = GpuUnload;
    Drv->MajorFunction[IRP_MJ_CREATE]         = GpuCreate;
    Drv->MajorFunction[IRP_MJ_CLEANUP]        = GpuCleanupClose;
    Drv->MajorFunction[IRP_MJ_CLOSE]          = GpuCleanupClose;
    Drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = GpuIoctl;

    gGpu = G;
    GpuBringUp(G);

    G->DeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
