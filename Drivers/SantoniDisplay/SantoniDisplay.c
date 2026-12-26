//
// SantoniDisplay.c
// WDDM 1.2 Kernel-Mode Display-Only Driver (KMDOD) for Xiaomi Redmi 4X (santoni / MSM8940)
// - Replaces Microsoft Basic Display Driver via ACPI\SANT0505
// - Acquires UEFI GOP framebuffer (with MDSS MDP5 / 0x90001000 fallback)
// - Native Windows 11 brightness slider (DXGK_BRIGHTNESS_INTERFACE_2) via PMI8950 WLED4 SPMI
// - True hardware backlight power off/on (PowerDeviceD3 / D0) via PMI8950 WLED_MOD_EN
// - Fast shadow-buffered PresentDisplayOnly with Portrait & Landscape rotation support
//

#include <ntddk.h>
#include <initguid.h>
#include <dispmprt.h>

#define SANTONI_TAG                 'tnSD'
#define SANTONI_CHILD_UID           0
#define SANTONI_DEFAULT_FB_PHYS     0x90000000ULL
#define SANTONI_DEFAULT_WIDTH       720
#define SANTONI_DEFAULT_HEIGHT      1280

// Qualcomm SPMI PMIC Arbiter v2 (MSM8940)
#define SPMI_CHNL_TABLE_PHYS        0x0200F800ULL
#define SPMI_CHNL_TABLE_SIZE        0x00000400UL
#define SPMI_CHNLS_BASE_PHYS        0x02400000ULL
#define SPMI_V2_CHNL_STRIDE         0x8000ULL
#define SPMI_REG_CMD                0x00
#define SPMI_REG_STATUS             0x08
#define SPMI_REG_WDATA0             0x10
#define SPMI_REG_RDATA0             0x18
#define SPMI_CMD_EXT_WRITEL         (0x00U << 27)
#define SPMI_CMD_EXT_READL          (0x01U << 27)

// PMI8950 WLED4 (SID=3, CTRL=0xD800 -> PPID 0x3D8, SINK=0xD900 -> PPID 0x3D9)
// PMI8950 FLASH_LED (SID=3, Periph=0xD300 -> PPID 0x3D3)
#define PMI8950_WLED_CTRL_PPID      0x3D8U
#define PMI8950_WLED_SINK_PPID      0x3D9U
#define PMI8950_FLASH_LED_PPID      0x3D3U
#define FLASH_REG_MAX_CURR          0x41U
#define FLASH_REG_LED0_CURR         0x42U
#define FLASH_REG_LED1_CURR         0x43U
#define FLASH_REG_EN_MODULE_CTRL    0x46U
#define FLASH_REG_LED_STROBE_CTRL   0x47U
#define FLASH_REG_LED_TMR_CTRL      0x48U
#define FLASH_REG_HEADROOM          0x4AU
#define FLASH_REG_STARTUP_DELAY     0x4BU
#define FLASH_REG_CLAMP_CURR        0x4CU
#define FLASH_REG_VREG_OK_FORCE     0x4FU
#define FLASH_REG_SEC_ACCESS        0xD0U
#define FLASH_REG_TORCH             0xE4U

#define SANTONI_ESCAPE_MAGIC        0x544E4153UL  // "SANT"
#define SANTONI_ESCAPE_FLASH_GET    1UL
#define SANTONI_ESCAPE_FLASH_SET    2UL

typedef struct _SANTONI_FLASH_ESCAPE {
    ULONG Magic;
    ULONG Command;
    ULONG Enabled;
    ULONG Ready;
} SANTONI_FLASH_ESCAPE, *PSANTONI_FLASH_ESCAPE;
#define WLED_CTRL_REG_MOD_EN        0x46U
#define WLED_SINK_REG_CURR_SINK     0x46U
#define WLED_SINK_REG_SYNC          0x47U
#define WLED4_SINK_REG_BRIGHT(n)    ((UCHAR)(0x57U + ((n) * 0x10U)))

// MDSS MDP5 fallback framebuffer scanout address registers (MDP_BASE = 0x01A01000)
#define MDSS_MDP_BASE_PHYS          0x01A01000ULL
#define MDSS_MDP_SSPP_SRC0_OFF      0x14ULL

typedef struct _SANTONI_DEVICE_CONTEXT {
    PDEVICE_OBJECT              PhysicalDeviceObject;
    HANDLE                      DxgkDeviceHandle;
    DXGKRNL_INTERFACE           DxgkInterface;
    DXGK_START_INFO             StartInfo;

    // Framebuffer state
    PHYSICAL_ADDRESS            FbPhys;
    UINT                        FbWidth;
    UINT                        FbHeight;
    UINT                        FbPitch;
    D3DDDIFORMAT                FbFormat;
    SIZE_T                      FbSize;
    PUCHAR                      FbVa;
    PUCHAR                      ShadowFb;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION CurrentRotation;
    BOOLEAN                     SourceVisible;
    BOOLEAN                     FullscreenPresent;
    BOOLEAN                     Started;

    // PMI8950 WLED4 & FLASH_LED SPMI state
    KSPIN_LOCK                  WledLock;
    PUCHAR                      WledCtrlVa;
    PUCHAR                      WledSinkVa;
    PUCHAR                      FlashVa;
    UCHAR                       ActiveStringMask;   // bits [3:0] for strings 0..3
    UCHAR                       CurrentBrightness;  // 0..100
    BOOLEAN                     BacklightOn;
    BOOLEAN                     WledReady;
    BOOLEAN                     FlashReady;
    BOOLEAN                     FlashOn;
} SANTONI_DEVICE_CONTEXT, *PSANTONI_DEVICE_CONTEXT;

// (No synthetic EDID: monitor.sys uses RecommendMonitorModes directly, avoiding EDID/TargetMode timing mismatch)

// ============================================================================
// SPMI PMIC Arbiter v2 & PMI8950 WLED4 Backlight Helpers
// ============================================================================

static BOOLEAN SpmiReadByte(PUCHAR ChBase, UCHAR RegOff, PUCHAR OutVal)
{
    ULONG i;
    if (!ChBase || !OutVal) {
        return FALSE;
    }

    WRITE_REGISTER_ULONG((PULONG)(ChBase + SPMI_REG_CMD),
                         SPMI_CMD_EXT_READL | (((ULONG)RegOff) << 4));
    for (i = 0; i < 500; i++) {
        ULONG sts = READ_REGISTER_ULONG((PULONG)(ChBase + SPMI_REG_STATUS));
        if (sts & 1UL) {
            if (sts & 0x0EUL) {
                return FALSE;
            }
            *OutVal = (UCHAR)(READ_REGISTER_ULONG((PULONG)(ChBase + SPMI_REG_RDATA0)) & 0xFFUL);
            return TRUE;
        }
        KeStallExecutionProcessor(2);
    }
    return FALSE;
}

static BOOLEAN SpmiWriteByte(PUCHAR ChBase, UCHAR RegOff, UCHAR Val)
{
    ULONG i;
    if (!ChBase) {
        return FALSE;
    }

    WRITE_REGISTER_ULONG((PULONG)(ChBase + SPMI_REG_WDATA0), (ULONG)Val);
    WRITE_REGISTER_ULONG((PULONG)(ChBase + SPMI_REG_CMD),
                         SPMI_CMD_EXT_WRITEL | (((ULONG)RegOff) << 4));
    for (i = 0; i < 500; i++) {
        ULONG sts = READ_REGISTER_ULONG((PULONG)(ChBase + SPMI_REG_STATUS));
        if (sts & 1UL) {
            return ((sts & 0x0EUL) == 0);
        }
        KeStallExecutionProcessor(2);
    }
    return FALSE;
}

static VOID WledInit(PSANTONI_DEVICE_CONTEXT Ctx)
{
    PHYSICAL_ADDRESS tblPhys;
    PULONG tblVa;
    LONG ctrlCh = -1;
    LONG sinkCh = -1;
    LONG flashCh = -1;
    ULONG ch;

    KeInitializeSpinLock(&Ctx->WledLock);
    Ctx->WledReady = FALSE;
    Ctx->FlashReady = FALSE;
    Ctx->FlashOn = FALSE;
    Ctx->BacklightOn = TRUE;
    Ctx->CurrentBrightness = 80;
    Ctx->ActiveStringMask = 0x07;

    tblPhys.QuadPart = SPMI_CHNL_TABLE_PHYS;
    tblVa = (PULONG)MmMapIoSpace(tblPhys, SPMI_CHNL_TABLE_SIZE, MmNonCached);
    if (!tblVa) {
        return;
    }

    for (ch = 0; ch < 256; ch++) {
        ULONG entry = READ_REGISTER_ULONG(&tblVa[ch]);
        ULONG ppid = (entry >> 8) & 0xFFFUL;
        if (ppid == PMI8950_WLED_CTRL_PPID && ctrlCh < 0) {
            ctrlCh = (LONG)ch;
        } else if (ppid == PMI8950_WLED_SINK_PPID && sinkCh < 0) {
            sinkCh = (LONG)ch;
        } else if (ppid == PMI8950_FLASH_LED_PPID && flashCh < 0) {
            flashCh = (LONG)ch;
        }
    }
    MmUnmapIoSpace(tblVa, SPMI_CHNL_TABLE_SIZE);

    if (flashCh >= 0) {
        PHYSICAL_ADDRESS flashPhys;
        flashPhys.QuadPart = SPMI_CHNLS_BASE_PHYS + ((ULONGLONG)flashCh * SPMI_V2_CHNL_STRIDE);
        Ctx->FlashVa = (PUCHAR)MmMapIoSpace(flashPhys, 0x1000, MmNonCached);
        if (Ctx->FlashVa) {
            Ctx->FlashReady = TRUE;
        }
    }

    if (ctrlCh < 0 || sinkCh < 0) {
        return;
    }

    {
        PHYSICAL_ADDRESS ctrlPhys, sinkPhys;
        ctrlPhys.QuadPart = SPMI_CHNLS_BASE_PHYS + ((ULONGLONG)ctrlCh * SPMI_V2_CHNL_STRIDE);
        sinkPhys.QuadPart = SPMI_CHNLS_BASE_PHYS + ((ULONGLONG)sinkCh * SPMI_V2_CHNL_STRIDE);

        Ctx->WledCtrlVa = (PUCHAR)MmMapIoSpace(ctrlPhys, 0x1000, MmNonCached);
        Ctx->WledSinkVa = (PUCHAR)MmMapIoSpace(sinkPhys, 0x1000, MmNonCached);
    }

    if (!Ctx->WledCtrlVa || !Ctx->WledSinkVa) {
        if (Ctx->WledCtrlVa) { MmUnmapIoSpace(Ctx->WledCtrlVa, 0x1000); Ctx->WledCtrlVa = NULL; }
        if (Ctx->WledSinkVa) { MmUnmapIoSpace(Ctx->WledSinkVa, 0x1000); Ctx->WledSinkVa = NULL; }
        return;
    }

    {
        UCHAR currSink = 0;
        UCHAR lsb = 0, msb = 0;
        if (SpmiReadByte(Ctx->WledSinkVa, WLED_SINK_REG_CURR_SINK, &currSink)) {
            UCHAR mask = (currSink >> 4) & 0x0FU;
            if (mask != 0) {
                Ctx->ActiveStringMask = mask;
            }
        }
        // Read current brightness of first enabled string to sync initial slider position
        for (ULONG s = 0; s < 4; s++) {
            if (Ctx->ActiveStringMask & (1U << s)) {
                if (SpmiReadByte(Ctx->WledSinkVa, WLED4_SINK_REG_BRIGHT(s), &lsb) &&
                    SpmiReadByte(Ctx->WledSinkVa, (UCHAR)(WLED4_SINK_REG_BRIGHT(s) + 1), &msb)) {
                    ULONG raw = ((ULONG)(msb & 0x0FU) << 8) | (ULONG)lsb;
                    ULONG pct;
                    if (raw > 4095) raw = 4095;
                    for (pct = 0; pct < 100; pct++) {
                        if (24UL + (pct * pct * 4071UL) / 10000UL >= raw) {
                            break;
                        }
                    }
                    Ctx->CurrentBrightness = (UCHAR)pct;
                }
                break;
            }
        }
    }

    Ctx->WledReady = TRUE;
}

static VOID FlashSetPower(PSANTONI_DEVICE_CONTEXT Ctx, BOOLEAN On)
{
    KIRQL oldIrql;
    if (!Ctx->FlashReady || !Ctx->FlashVa) {
        return;
    }
    KeAcquireSpinLock(&Ctx->WledLock, &oldIrql);
    if (On) {
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_MAX_CURR,        0x3F); // Max 1000 mA
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_LED0_CURR,       0x0F); // ~187 mA torch
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_LED1_CURR,       0x0F); // ~187 mA torch
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_CLAMP_CURR,      0x0F); // Clamp current
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_LED_TMR_CTRL,    0x00); // Continuous torch
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_HEADROOM,        0x03); // 300 mV headroom
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_VREG_OK_FORCE,   0x80); // Force VREG OK
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_SEC_ACCESS,      0xA5); // Unlock secure reg 0xE4!
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_TORCH,           0x80); // TORCH_ENABLE
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_EN_MODULE_CTRL,  0xE0); // MODULE_EN | LED0_EN | LED1_EN
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_LED_STROBE_CTRL, 0xC0); // SW strobe LED0+LED1
        Ctx->FlashOn = TRUE;
    } else {
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_LED_STROBE_CTRL, 0x00);
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_SEC_ACCESS,      0xA5);
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_TORCH,           0x00);
        SpmiWriteByte(Ctx->FlashVa, FLASH_REG_EN_MODULE_CTRL,  0x00);
        Ctx->FlashOn = FALSE;
    }
    KeReleaseSpinLock(&Ctx->WledLock, oldIrql);
}

static VOID WledCleanup(PSANTONI_DEVICE_CONTEXT Ctx)
{
    if (Ctx->FlashOn) {
        FlashSetPower(Ctx, FALSE);
    }
    Ctx->FlashReady = FALSE;
    if (Ctx->FlashVa) {
        MmUnmapIoSpace(Ctx->FlashVa, 0x1000);
        Ctx->FlashVa = NULL;
    }
    Ctx->WledReady = FALSE;
    if (Ctx->WledCtrlVa) {
        MmUnmapIoSpace(Ctx->WledCtrlVa, 0x1000);
        Ctx->WledCtrlVa = NULL;
    }
    if (Ctx->WledSinkVa) {
        MmUnmapIoSpace(Ctx->WledSinkVa, 0x1000);
        Ctx->WledSinkVa = NULL;
    }
}

static VOID WledApplyLocked(PSANTONI_DEVICE_CONTEXT Ctx, UCHAR Percent, BOOLEAN PowerOn)
{
    ULONG raw;
    UCHAR lsb, msb;
    ULONG s;

    if (!Ctx->WledReady) {
        return;
    }

    if (!PowerOn) {
        SpmiWriteByte(Ctx->WledCtrlVa, WLED_CTRL_REG_MOD_EN, 0x00);
        return;
    }

    if (Percent > 100) {
        Percent = 100;
    }

    // Perceptual quadratic curve: 0% -> 24 (very dim but visible), 50% -> 1041, 100% -> 4095
    raw = 24UL + (((ULONG)Percent * (ULONG)Percent * 4071UL) / 10000UL);
    if (raw > 4095UL) {
        raw = 4095UL;
    }

    lsb = (UCHAR)(raw & 0xFFUL);
    msb = (UCHAR)((raw >> 8) & 0x0FUL);

    for (s = 0; s < 4; s++) {
        if (Ctx->ActiveStringMask & (1U << s)) {
            SpmiWriteByte(Ctx->WledSinkVa, WLED4_SINK_REG_BRIGHT(s), lsb);
            SpmiWriteByte(Ctx->WledSinkVa, (UCHAR)(WLED4_SINK_REG_BRIGHT(s) + 1), msb);
        }
    }

    // Latch brightness into WLED4 sinks
    SpmiWriteByte(Ctx->WledSinkVa, WLED_SINK_REG_SYNC, Ctx->ActiveStringMask);
    SpmiWriteByte(Ctx->WledSinkVa, WLED_SINK_REG_SYNC, 0x00);

    // Ensure WLED boost module is enabled
    SpmiWriteByte(Ctx->WledCtrlVa, WLED_CTRL_REG_MOD_EN, 0x80);
}

static VOID WledSetBrightness(PSANTONI_DEVICE_CONTEXT Ctx, UCHAR Percent)
{
    KIRQL oldIrql;
    if (Percent > 100) {
        Percent = 100;
    }
    KeAcquireSpinLock(&Ctx->WledLock, &oldIrql);
    Ctx->CurrentBrightness = Percent;
    if (Ctx->BacklightOn) {
        WledApplyLocked(Ctx, Percent, TRUE);
    }
    KeReleaseSpinLock(&Ctx->WledLock, oldIrql);
}

static VOID WledSetPower(PSANTONI_DEVICE_CONTEXT Ctx, BOOLEAN On)
{
    KIRQL oldIrql;
    KeAcquireSpinLock(&Ctx->WledLock, &oldIrql);
    Ctx->BacklightOn = On;
    WledApplyLocked(Ctx, Ctx->CurrentBrightness, On);
    KeReleaseSpinLock(&Ctx->WledLock, oldIrql);
}

// ============================================================================
// DXGK_BRIGHTNESS_INTERFACE_2 (Native Windows 11 Brightness Slider)
// ============================================================================

static VOID BrightnessInterfaceRef(PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static VOID BrightnessInterfaceDeref(PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static NTSTATUS APIENTRY SantoniGetPossibleBrightness(
    _In_ PVOID Context,
    _In_ ULONG BufferSize,
    _Out_ PUCHAR LevelCount,
    _Out_writes_bytes_(BufferSize) PUCHAR BrightnessLevels)
{
    ULONG i;
    UNREFERENCED_PARAMETER(Context);

    if (!LevelCount || !BrightnessLevels || BufferSize < 101) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    for (i = 0; i <= 100; i++) {
        BrightnessLevels[i] = (UCHAR)i;
    }
    *LevelCount = 101;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniSetBrightness(
    _In_ PVOID Context,
    _In_ UCHAR Brightness)
{
    PSANTONI_DEVICE_CONTEXT Ctx = (PSANTONI_DEVICE_CONTEXT)Context;
    if (!Ctx) {
        return STATUS_INVALID_PARAMETER;
    }
    WledSetBrightness(Ctx, Brightness);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniGetBrightness(
    _In_ PVOID Context,
    _Out_ PUCHAR Brightness)
{
    PSANTONI_DEVICE_CONTEXT Ctx = (PSANTONI_DEVICE_CONTEXT)Context;
    if (!Ctx || !Brightness) {
        return STATUS_INVALID_PARAMETER;
    }
    *Brightness = Ctx->CurrentBrightness;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniGetBrightnessCaps(
    _In_ PVOID Context,
    _Out_ DXGK_BRIGHTNESS_CAPS *BrightnessCaps)
{
    UNREFERENCED_PARAMETER(Context);
    if (!BrightnessCaps) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(BrightnessCaps, sizeof(*BrightnessCaps));
    BrightnessCaps->SmoothBrightness = 1;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniSetBrightnessState(
    _In_ PVOID Context,
    _In_ DXGK_BRIGHTNESS_STATE *BrightnessState)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BrightnessState);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniSetBacklightOptimization(
    _In_ PVOID Context,
    _In_ DXGK_BACKLIGHT_OPTIMIZATION_LEVEL OptimizationLevel)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(OptimizationLevel);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniGetBacklightReduction(
    _In_ PVOID Context,
    _Out_ DXGK_BACKLIGHT_INFO *BacklightInfo)
{
    UNREFERENCED_PARAMETER(Context);
    if (!BacklightInfo) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(BacklightInfo, sizeof(*BacklightInfo));
    BacklightInfo->BacklightUsersetting = 100;
    BacklightInfo->BacklightEffective = 100;
    return STATUS_SUCCESS;
}

// ============================================================================
// Framebuffer Discovery & Blit / Rotation Helpers
// ============================================================================

static ULONGLONG ProbeMdssFramebufferPhys(VOID)
{
    static const ULONGLONG pipeOffsets[4] = { 0x14000ULL, 0x16000ULL, 0x04000ULL, 0x24000ULL };
    ULONG i;

    for (i = 0; i < 4; i++) {
        ULONGLONG regPhys = MDSS_MDP_BASE_PHYS + pipeOffsets[i] + MDSS_MDP_SSPP_SRC0_OFF;
        PHYSICAL_ADDRESS p;
        PULONG va;
        ULONG val = 0;
        p.QuadPart = regPhys & ~0xFFFULL;
        va = (PULONG)MmMapIoSpace(p, 0x1000, MmNonCached);
        if (va) {
            val = READ_REGISTER_ULONG((PULONG)((PUCHAR)va + (regPhys & 0xFFFULL)));
            MmUnmapIoSpace(va, 0x1000);
            if (val >= 0x90000000UL && val < 0x91400000UL) {
                return (ULONGLONG)val;
            }
        }
    }
    return SANTONI_DEFAULT_FB_PHYS;
}

static VOID BltRectUnrotated(
    PSANTONI_DEVICE_CONTEXT Ctx,
    const PUCHAR SrcBase,
    INT SrcPitch,
    const RECT *Rect)
{
    LONG top = Rect->top;
    LONG bottom = Rect->bottom;
    LONG left = Rect->left;
    LONG right = Rect->right;
    LONG y;
    SIZE_T rowBytes;

    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > (LONG)Ctx->FbWidth) right = (LONG)Ctx->FbWidth;
    if (bottom > (LONG)Ctx->FbHeight) bottom = (LONG)Ctx->FbHeight;
    if (left >= right || top >= bottom) return;

    rowBytes = (SIZE_T)(right - left) * 4;
    for (y = top; y < bottom; y++) {
        PUCHAR srcRow = SrcBase + (SIZE_T)y * (SIZE_T)SrcPitch + (SIZE_T)left * 4;
        SIZE_T dstOff = (SIZE_T)y * (SIZE_T)Ctx->FbPitch + (SIZE_T)left * 4;
        if (Ctx->ShadowFb) {
            RtlCopyMemory(Ctx->ShadowFb + dstOff, srcRow, rowBytes);
        }
        RtlCopyMemory(Ctx->FbVa + dstOff, srcRow, rowBytes);
    }
}

static VOID BltRectRotated(
    PSANTONI_DEVICE_CONTEXT Ctx,
    const PUCHAR SrcBase,
    INT SrcPitch,
    const RECT *Rect,
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION Rot)
{
    LONG fbW = (LONG)Ctx->FbWidth;
    LONG fbH = (LONG)Ctx->FbHeight;
    LONG srcW = (Rot == D3DKMDT_VPPR_ROTATE90 || Rot == D3DKMDT_VPPR_ROTATE270) ? fbH : fbW;
    LONG srcH = (Rot == D3DKMDT_VPPR_ROTATE90 || Rot == D3DKMDT_VPPR_ROTATE270) ? fbW : fbH;
    LONG left = Rect->left;
    LONG top = Rect->top;
    LONG right = Rect->right;
    LONG bottom = Rect->bottom;
    LONG tx, ty, lx, ly;
    ULONG tile[16][16];

    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > srcW) right = srcW;
    if (bottom > srcH) bottom = srcH;
    if (left >= right || top >= bottom) return;

    if (Rot == D3DKMDT_VPPR_ROTATE90) {
        // 16x16 cache-tiled ROTATE90: dx = y, dy = (fbH - 1) - x
        for (ty = top; ty < bottom; ty += 16) {
            LONG th = (ty + 16 <= bottom) ? 16 : (bottom - ty);
            SIZE_T rowBytes = (SIZE_T)th * 4;
            for (tx = left; tx < right; tx += 16) {
                LONG tw = (tx + 16 <= right) ? 16 : (right - tx);
                LONG dstY0 = fbH - (tx + tw);
                for (ly = 0; ly < th; ly++) {
                    const ULONG *srcRow = (const ULONG *)(SrcBase + (SIZE_T)(ty + ly) * (SIZE_T)SrcPitch) + tx;
                    for (lx = 0; lx < tw; lx++) {
                        tile[(tw - 1) - lx][ly] = srcRow[lx];
                    }
                }
                for (lx = 0; lx < tw; lx++) {
                    SIZE_T off = (SIZE_T)(dstY0 + lx) * (SIZE_T)Ctx->FbPitch + (SIZE_T)ty * 4;
                    if (Ctx->ShadowFb) {
                        RtlCopyMemory(Ctx->ShadowFb + off, &tile[lx][0], rowBytes);
                    }
                    RtlCopyMemory(Ctx->FbVa + off, &tile[lx][0], rowBytes);
                }
            }
        }
    } else if (Rot == D3DKMDT_VPPR_ROTATE270) {
        // 16x16 cache-tiled ROTATE270: dx = (fbW - 1) - y, dy = x
        for (ty = top; ty < bottom; ty += 16) {
            LONG th = (ty + 16 <= bottom) ? 16 : (bottom - ty);
            LONG dstX0 = fbW - (ty + th);
            SIZE_T rowBytes = (SIZE_T)th * 4;
            for (tx = left; tx < right; tx += 16) {
                LONG tw = (tx + 16 <= right) ? 16 : (right - tx);
                for (ly = 0; ly < th; ly++) {
                    const ULONG *srcRow = (const ULONG *)(SrcBase + (SIZE_T)(ty + ly) * (SIZE_T)SrcPitch) + tx;
                    LONG dxLocal = (th - 1) - ly;
                    for (lx = 0; lx < tw; lx++) {
                        tile[lx][dxLocal] = srcRow[lx];
                    }
                }
                for (lx = 0; lx < tw; lx++) {
                    SIZE_T off = (SIZE_T)(tx + lx) * (SIZE_T)Ctx->FbPitch + (SIZE_T)dstX0 * 4;
                    if (Ctx->ShadowFb) {
                        RtlCopyMemory(Ctx->ShadowFb + off, &tile[lx][0], rowBytes);
                    }
                    RtlCopyMemory(Ctx->FbVa + off, &tile[lx][0], rowBytes);
                }
            }
        }
    } else if (Rot == D3DKMDT_VPPR_ROTATE180) {
        // 16x16 cache-tiled ROTATE180: dx = (fbW - 1) - x, dy = (fbH - 1) - y
        for (ty = top; ty < bottom; ty += 16) {
            LONG th = (ty + 16 <= bottom) ? 16 : (bottom - ty);
            LONG dstY0 = fbH - (ty + th);
            for (tx = left; tx < right; tx += 16) {
                LONG tw = (tx + 16 <= right) ? 16 : (right - tx);
                LONG dstX0 = fbW - (tx + tw);
                SIZE_T rowBytes = (SIZE_T)tw * 4;
                for (ly = 0; ly < th; ly++) {
                    const ULONG *srcRow = (const ULONG *)(SrcBase + (SIZE_T)(ty + ly) * (SIZE_T)SrcPitch) + tx;
                    LONG dyLocal = (th - 1) - ly;
                    for (lx = 0; lx < tw; lx++) {
                        tile[dyLocal][(tw - 1) - lx] = srcRow[lx];
                    }
                }
                for (ly = 0; ly < th; ly++) {
                    SIZE_T off = (SIZE_T)(dstY0 + ly) * (SIZE_T)Ctx->FbPitch + (SIZE_T)dstX0 * 4;
                    if (Ctx->ShadowFb) {
                        RtlCopyMemory(Ctx->ShadowFb + off, &tile[ly][0], rowBytes);
                    }
                    RtlCopyMemory(Ctx->FbVa + off, &tile[ly][0], rowBytes);
                }
            }
        }
    } else {
        BltRectUnrotated(Ctx, SrcBase, SrcPitch, Rect);
    }
}

// ============================================================================
// WDDM 1.2 KMDOD DDI Callbacks
// ============================================================================

static NTSTATUS APIENTRY SantoniAddDevice(
    _In_ PDEVICE_OBJECT PhysicalDeviceObject,
    _Outptr_ PVOID *MiniportDeviceContext)
{
    PSANTONI_DEVICE_CONTEXT ctx;

    if (!PhysicalDeviceObject || !MiniportDeviceContext) {
        return STATUS_INVALID_PARAMETER;
    }

    ctx = (PSANTONI_DEVICE_CONTEXT)ExAllocatePoolWithTag(
        NonPagedPoolNx, sizeof(SANTONI_DEVICE_CONTEXT), SANTONI_TAG);
    if (!ctx) {
        return STATUS_NO_MEMORY;
    }

    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->PhysicalDeviceObject = PhysicalDeviceObject;
    ctx->CurrentRotation = D3DKMDT_VPPR_IDENTITY;
    ctx->SourceVisible = TRUE;
    *MiniportDeviceContext = ctx;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniStartDevice(
    _In_ PVOID MiniportDeviceContext,
    _In_ PDXGK_START_INFO DxgkStartInfo,
    _In_ PDXGKRNL_INTERFACE DxgkInterface,
    _Out_ PULONG NumberOfVideoPresentSources,
    _Out_ PULONG NumberOfChildren)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    DXGK_DISPLAY_INFORMATION dispInfo;
    NTSTATUS status;

    if (!ctx || !DxgkStartInfo || !DxgkInterface || !NumberOfVideoPresentSources || !NumberOfChildren) {
        return STATUS_INVALID_PARAMETER;
    }

    ctx->StartInfo = *DxgkStartInfo;
    ctx->DxgkInterface = *DxgkInterface;
    ctx->DxgkDeviceHandle = DxgkInterface->DeviceHandle;

    // Acquire UEFI GOP framebuffer from dxgkrnl (takes over cleanly from BasicDisplay)
    RtlZeroMemory(&dispInfo, sizeof(dispInfo));
    status = ctx->DxgkInterface.DxgkCbAcquirePostDisplayOwnership(ctx->DxgkDeviceHandle, &dispInfo);
    if (NT_SUCCESS(status) &&
        dispInfo.Width > 0 && dispInfo.Height > 0 &&
        dispInfo.PhysicAddress.QuadPart != 0) {
        ctx->FbPhys   = dispInfo.PhysicAddress;
        ctx->FbWidth  = dispInfo.Width;
        ctx->FbHeight = dispInfo.Height;
        ctx->FbPitch  = dispInfo.Pitch ? dispInfo.Pitch : (dispInfo.Width * 4);
        ctx->FbFormat = dispInfo.ColorFormat ? dispInfo.ColorFormat : D3DDDIFMT_X8R8G8B8;
    } else {
        ctx->FbPhys.QuadPart = ProbeMdssFramebufferPhys();
        ctx->FbWidth  = SANTONI_DEFAULT_WIDTH;
        ctx->FbHeight = SANTONI_DEFAULT_HEIGHT;
        ctx->FbPitch  = SANTONI_DEFAULT_WIDTH * 4;
        ctx->FbFormat = D3DDDIFMT_X8R8G8B8;
    }

    ctx->FbSize = (SIZE_T)ctx->FbPitch * (SIZE_T)ctx->FbHeight;
    ctx->FbVa = (PUCHAR)MmMapIoSpace(ctx->FbPhys, ctx->FbSize, MmWriteCombined);
    if (!ctx->FbVa) {
        ctx->FbVa = (PUCHAR)MmMapIoSpace(ctx->FbPhys, ctx->FbSize, MmNonCached);
    }
    if (!ctx->FbVa) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    ctx->ShadowFb = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, ctx->FbSize, SANTONI_TAG);
    if (ctx->ShadowFb) {
        RtlCopyMemory(ctx->ShadowFb, ctx->FbVa, ctx->FbSize);
    }

    // Initialize PMI8950 WLED4 SPMI backlight control
    WledInit(ctx);

    ctx->Started = TRUE;
    *NumberOfVideoPresentSources = 1;
    *NumberOfChildren = 1;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniStopDevice(
    _In_ PVOID MiniportDeviceContext)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    if (!ctx) {
        return STATUS_SUCCESS;
    }

    ctx->Started = FALSE;
    WledCleanup(ctx);

    if (ctx->ShadowFb) {
        ExFreePoolWithTag(ctx->ShadowFb, SANTONI_TAG);
        ctx->ShadowFb = NULL;
    }
    if (ctx->FbVa) {
        MmUnmapIoSpace(ctx->FbVa, ctx->FbSize);
        ctx->FbVa = NULL;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniRemoveDevice(
    _In_ PVOID MiniportDeviceContext)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    if (ctx) {
        SantoniStopDevice(ctx);
        ExFreePoolWithTag(ctx, SANTONI_TAG);
    }
    return STATUS_SUCCESS;
}

static VOID APIENTRY SantoniResetDevice(
    _In_ PVOID MiniportDeviceContext)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
}

static NTSTATUS APIENTRY SantoniDispatchIoRequest(
    _In_ PVOID MiniportDeviceContext,
    _In_ ULONG VidPnSourceId,
    _In_ PVIDEO_REQUEST_PACKET VideoRequestPacket)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(VidPnSourceId);
    UNREFERENCED_PARAMETER(VideoRequestPacket);
    return STATUS_NOT_SUPPORTED;
}

static BOOLEAN APIENTRY SantoniInterruptRoutine(
    _In_ PVOID MiniportDeviceContext,
    _In_ ULONG MessageNumber)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(MessageNumber);
    return FALSE;
}

static VOID APIENTRY SantoniDpcRoutine(
    _In_ PVOID MiniportDeviceContext)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
}

static NTSTATUS APIENTRY SantoniQueryChildRelations(
    _In_ PVOID MiniportDeviceContext,
    _Out_writes_bytes_(ChildRelationsSize) PDXGK_CHILD_DESCRIPTOR ChildRelations,
    _In_ ULONG ChildRelationsSize)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);

    if (!ChildRelations || ChildRelationsSize < 2 * sizeof(DXGK_CHILD_DESCRIPTOR)) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    RtlZeroMemory(ChildRelations, ChildRelationsSize);
    ChildRelations[0].ChildDeviceType = TypeVideoOutput;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.InterfaceTechnology = D3DKMDT_VOT_INTERNAL;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness = D3DKMDT_MOA_NONE;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.SupportsSdtvModes = FALSE;
    ChildRelations[0].ChildCapabilities.HpdAwareness = HpdAwarenessAlwaysConnected;
    ChildRelations[0].AcpiUid = 0;
    ChildRelations[0].ChildUid = SANTONI_CHILD_UID;

    // Null terminator descriptor is already zeroed
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniQueryChildStatus(
    _In_ PVOID MiniportDeviceContext,
    _Inout_ PDXGK_CHILD_STATUS ChildStatus,
    _In_ BOOLEAN NonDestructiveOnly)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(NonDestructiveOnly);

    if (!ChildStatus || ChildStatus->ChildUid != SANTONI_CHILD_UID) {
        return STATUS_INVALID_PARAMETER;
    }

    switch (ChildStatus->Type) {
        case StatusConnection:
            ChildStatus->HotPlug.Connected = TRUE;
            return STATUS_SUCCESS;
        case StatusRotation:
            ChildStatus->Rotation.Angle = 0;
            return STATUS_SUCCESS;
        default:
            return STATUS_NOT_SUPPORTED;
    }
}

static NTSTATUS APIENTRY SantoniQueryDeviceDescriptor(
    _In_ PVOID MiniportDeviceContext,
    _In_ ULONG ChildUid,
    _Inout_ PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(ChildUid);
    UNREFERENCED_PARAMETER(DeviceDescriptor);
    return STATUS_MONITOR_NO_DESCRIPTOR;
}

static NTSTATUS APIENTRY SantoniSetPowerState(
    _In_ PVOID MiniportDeviceContext,
    _In_ ULONG HardwareUid,
    _In_ DEVICE_POWER_STATE DevicePowerState,
    _In_ POWER_ACTION ActionType)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(ActionType);

    if (!ctx) {
        return STATUS_INVALID_PARAMETER;
    }

    if (HardwareUid == SANTONI_CHILD_UID || HardwareUid == DISPLAY_ADAPTER_HW_ID) {
        if (DevicePowerState == PowerDeviceD0) {
            WledSetPower(ctx, TRUE);
        } else {
            WledSetPower(ctx, FALSE);
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniQueryInterface(
    _In_ PVOID MiniportDeviceContext,
    _In_ PQUERY_INTERFACE QueryInterface)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;

    if (!ctx || !QueryInterface || !QueryInterface->InterfaceType || !QueryInterface->Interface) {
        return STATUS_INVALID_PARAMETER;
    }

    if (RtlCompareMemory(QueryInterface->InterfaceType, &GUID_DEVINTERFACE_BRIGHTNESS_2, sizeof(GUID)) == sizeof(GUID) &&
        QueryInterface->Version >= DXGK_BRIGHTNESS_INTERFACE_VERSION_2 &&
        QueryInterface->Size >= sizeof(DXGK_BRIGHTNESS_INTERFACE_2)) {
        PDXGK_BRIGHTNESS_INTERFACE_2 iface = (PDXGK_BRIGHTNESS_INTERFACE_2)QueryInterface->Interface;
        iface->Size                    = sizeof(DXGK_BRIGHTNESS_INTERFACE_2);
        iface->Version                 = DXGK_BRIGHTNESS_INTERFACE_VERSION_2;
        iface->Context                 = ctx;
        iface->InterfaceReference      = BrightnessInterfaceRef;
        iface->InterfaceDereference    = BrightnessInterfaceDeref;
        iface->GetPossibleBrightness   = SantoniGetPossibleBrightness;
        iface->SetBrightness           = SantoniSetBrightness;
        iface->GetBrightness           = SantoniGetBrightness;
        iface->GetBrightnessCaps       = SantoniGetBrightnessCaps;
        iface->SetBrightnessState      = SantoniSetBrightnessState;
        iface->SetBacklightOptimization = SantoniSetBacklightOptimization;
        iface->GetBacklightReduction   = SantoniGetBacklightReduction;
        return STATUS_SUCCESS;
    }

    if (RtlCompareMemory(QueryInterface->InterfaceType, &GUID_DEVINTERFACE_BRIGHTNESS, sizeof(GUID)) == sizeof(GUID) &&
        QueryInterface->Version >= DXGK_BRIGHTNESS_INTERFACE_VERSION_1 &&
        QueryInterface->Size >= sizeof(DXGK_BRIGHTNESS_INTERFACE)) {
        PDXGK_BRIGHTNESS_INTERFACE iface = (PDXGK_BRIGHTNESS_INTERFACE)QueryInterface->Interface;
        iface->Size                    = sizeof(DXGK_BRIGHTNESS_INTERFACE);
        iface->Version                 = DXGK_BRIGHTNESS_INTERFACE_VERSION_1;
        iface->Context                 = ctx;
        iface->InterfaceReference      = BrightnessInterfaceRef;
        iface->InterfaceDereference    = BrightnessInterfaceDeref;
        iface->GetPossibleBrightness   = SantoniGetPossibleBrightness;
        iface->SetBrightness           = SantoniSetBrightness;
        iface->GetBrightness           = SantoniGetBrightness;
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS APIENTRY SantoniQueryAdapterInfo(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_QUERYADAPTERINFO *pQueryAdapterInfo)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);

    if (!pQueryAdapterInfo || !pQueryAdapterInfo->pOutputData) {
        return STATUS_INVALID_PARAMETER;
    }

    switch (pQueryAdapterInfo->Type) {
        case DXGKQAITYPE_DRIVERCAPS:
        {
            DXGK_DRIVERCAPS *caps = (DXGK_DRIVERCAPS *)pQueryAdapterInfo->pOutputData;
            SIZE_T minSize = RTL_SIZEOF_THROUGH_FIELD(DXGK_DRIVERCAPS, SupportSmoothRotation);
            if (pQueryAdapterInfo->OutputDataSize < minSize) {
                return STATUS_BUFFER_TOO_SMALL;
            }
            RtlZeroMemory(caps, pQueryAdapterInfo->OutputDataSize);
            caps->HighestAcceptableAddress.QuadPart = -1;
            caps->WDDMVersion = DXGKDDI_WDDMv1_2;
            caps->SupportNonVGA = TRUE;
            caps->SupportSmoothRotation = TRUE;
            caps->MaxPointerWidth = 0;
            caps->MaxPointerHeight = 0;
            caps->PointerCaps.Value = 0;
            return STATUS_SUCCESS;
        }
        case DXGKQAITYPE_DISPLAY_DRIVERCAPS_EXTENSION:
        {
            DXGK_DISPLAY_DRIVERCAPS_EXTENSION *ext =
                (DXGK_DISPLAY_DRIVERCAPS_EXTENSION *)pQueryAdapterInfo->pOutputData;
            RtlZeroMemory(pQueryAdapterInfo->pOutputData, pQueryAdapterInfo->OutputDataSize);
            if (pQueryAdapterInfo->OutputDataSize >= sizeof(DXGK_DISPLAY_DRIVERCAPS_EXTENSION)) {
                ext->VirtualModeSupport = 1;
            }
            return STATUS_SUCCESS;
        }
        default:
            return STATUS_NOT_SUPPORTED;
    }
}

static NTSTATUS APIENTRY SantoniSetPointerPosition(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_SETPOINTERPOSITION *pSetPointerPosition)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(pSetPointerPosition);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS APIENTRY SantoniSetPointerShape(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_SETPOINTERSHAPE *pSetPointerShape)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(pSetPointerShape);
    return STATUS_NOT_SUPPORTED;
}

// ============================================================================
// VidPn Management (Native 720x1280 + Smooth Rotation Portrait/Landscape)
// ============================================================================

static NTSTATUS APIENTRY SantoniIsSupportedVidPn(
    _In_ PVOID MiniportDeviceContext,
    _Inout_ DXGKARG_ISSUPPORTEDVIDPN *pIsSupportedVidPn)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    CONST DXGK_VIDPN_INTERFACE *vidPnIf = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE *topoIf = NULL;
    SIZE_T numPaths = 0;
    NTSTATUS status;

    if (!ctx || !pIsSupportedVidPn) {
        return STATUS_INVALID_PARAMETER;
    }

    pIsSupportedVidPn->IsVidPnSupported = FALSE;

    if (pIsSupportedVidPn->hDesiredVidPn == NULL) {
        pIsSupportedVidPn->IsVidPnSupported = TRUE;
        return STATUS_SUCCESS;
    }

    status = ctx->DxgkInterface.DxgkCbQueryVidPnInterface(
        pIsSupportedVidPn->hDesiredVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vidPnIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = vidPnIf->pfnGetTopology(pIsSupportedVidPn->hDesiredVidPn, &topo, &topoIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = topoIf->pfnGetNumPathsFromSource(topo, 0, &numPaths);
    if (status == STATUS_GRAPHICS_SOURCE_NOT_IN_TOPOLOGY) {
        pIsSupportedVidPn->IsVidPnSupported = TRUE;
        return STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(status)) {
        return status;
    }

    pIsSupportedVidPn->IsVidPnSupported = (numPaths <= 1);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniRecommendFunctionalVidPn(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_RECOMMENDFUNCTIONALVIDPN *CONST pArg)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(pArg);
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
}

static NTSTATUS AddOneSourceMode(
    D3DKMDT_HVIDPNSOURCEMODESET ModeSet,
    CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *ModeSetIf,
    UINT Width,
    UINT Height)
{
    D3DKMDT_VIDPN_SOURCE_MODE *modeInfo = NULL;
    NTSTATUS status;

    status = ModeSetIf->pfnCreateNewModeInfo(ModeSet, &modeInfo);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    modeInfo->Type = D3DKMDT_RMT_GRAPHICS;
    modeInfo->Format.Graphics.PrimSurfSize.cx = Width;
    modeInfo->Format.Graphics.PrimSurfSize.cy = Height;
    modeInfo->Format.Graphics.VisibleRegionSize = modeInfo->Format.Graphics.PrimSurfSize;
    modeInfo->Format.Graphics.Stride = Width * 4;
    modeInfo->Format.Graphics.PixelFormat = D3DDDIFMT_A8R8G8B8;
    modeInfo->Format.Graphics.ColorBasis = D3DKMDT_CB_SRGB;
    modeInfo->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;

    status = ModeSetIf->pfnAddMode(ModeSet, modeInfo);
    if (!NT_SUCCESS(status)) {
        ModeSetIf->pfnReleaseModeInfo(ModeSet, modeInfo);
    }
    return status;
}

static NTSTATUS AddSourceModesForPath(
    PSANTONI_DEVICE_CONTEXT Ctx,
    CONST DXGK_VIDPN_INTERFACE *VidPnIf,
    D3DKMDT_HVIDPN VidPn,
    D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId)
{
    D3DKMDT_HVIDPNSOURCEMODESET modeSet = NULL;
    CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *modeSetIf = NULL;
    NTSTATUS status;

    status = VidPnIf->pfnCreateNewSourceModeSet(VidPn, SourceId, &modeSet, &modeSetIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    // Per Microsoft KMDOD (bdd_dmm.cxx): SourceMode PrimSurfSize is ALWAYS native FbWidth x FbHeight
    status = AddOneSourceMode(modeSet, modeSetIf, Ctx->FbWidth, Ctx->FbHeight);
    if (!NT_SUCCESS(status)) {
        VidPnIf->pfnReleaseSourceModeSet(VidPn, modeSet);
        return status;
    }

    status = VidPnIf->pfnAssignSourceModeSet(VidPn, SourceId, modeSet);
    if (!NT_SUCCESS(status)) {
        VidPnIf->pfnReleaseSourceModeSet(VidPn, modeSet);
    }
    return status;
}

static NTSTATUS AddTargetModeForPath(
    PSANTONI_DEVICE_CONTEXT Ctx,
    CONST DXGK_VIDPN_INTERFACE *VidPnIf,
    D3DKMDT_HVIDPN VidPn,
    D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId)
{
    D3DKMDT_HVIDPNTARGETMODESET modeSet = NULL;
    CONST DXGK_VIDPNTARGETMODESET_INTERFACE *modeSetIf = NULL;
    D3DKMDT_VIDPN_TARGET_MODE *modeInfo = NULL;
    NTSTATUS status;

    status = VidPnIf->pfnCreateNewTargetModeSet(VidPn, TargetId, &modeSet, &modeSetIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = modeSetIf->pfnCreateNewModeInfo(modeSet, &modeInfo);
    if (!NT_SUCCESS(status)) {
        VidPnIf->pfnReleaseTargetModeSet(VidPn, modeSet);
        return status;
    }

    modeInfo->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
    modeInfo->VideoSignalInfo.TotalSize.cx = Ctx->FbWidth;
    modeInfo->VideoSignalInfo.TotalSize.cy = Ctx->FbHeight;
    modeInfo->VideoSignalInfo.ActiveSize.cx = Ctx->FbWidth;
    modeInfo->VideoSignalInfo.ActiveSize.cy = Ctx->FbHeight;
    modeInfo->VideoSignalInfo.VSyncFreq.Numerator = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    modeInfo->VideoSignalInfo.VSyncFreq.Denominator = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    modeInfo->VideoSignalInfo.HSyncFreq.Numerator = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    modeInfo->VideoSignalInfo.HSyncFreq.Denominator = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    modeInfo->VideoSignalInfo.PixelRate = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    modeInfo->VideoSignalInfo.ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
    modeInfo->Preference = D3DKMDT_MP_PREFERRED;

    status = modeSetIf->pfnAddMode(modeSet, modeInfo);
    if (!NT_SUCCESS(status)) {
        modeSetIf->pfnReleaseModeInfo(modeSet, modeInfo);
        VidPnIf->pfnReleaseTargetModeSet(VidPn, modeSet);
        return status;
    }

    status = VidPnIf->pfnAssignTargetModeSet(VidPn, TargetId, modeSet);
    if (!NT_SUCCESS(status)) {
        VidPnIf->pfnReleaseTargetModeSet(VidPn, modeSet);
    }
    return status;
}

static NTSTATUS APIENTRY SantoniEnumVidPnCofuncModality(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_ENUMVIDPNCOFUNCMODALITY *CONST pArg)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    CONST DXGK_VIDPN_INTERFACE *vidPnIf = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE *topoIf = NULL;
    CONST D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    CONST D3DKMDT_VIDPN_PRESENT_PATH *nextPath = NULL;
    NTSTATUS status;

    if (!ctx || !pArg) {
        return STATUS_INVALID_PARAMETER;
    }

    status = ctx->DxgkInterface.DxgkCbQueryVidPnInterface(
        pArg->hConstrainingVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vidPnIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = vidPnIf->pfnGetTopology(pArg->hConstrainingVidPn, &topo, &topoIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = topoIf->pfnAcquireFirstPathInfo(topo, &path);
    if (status == STATUS_GRAPHICS_DATASET_IS_EMPTY) {
        return STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(status)) {
        return status;
    }

    while (path) {
        BOOLEAN srcPinned = FALSE;
        BOOLEAN tgtPinned = FALSE;

        // Check if source mode is pinned
        {
            D3DKMDT_HVIDPNSOURCEMODESET smSet = NULL;
            CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *smIf = NULL;
            CONST D3DKMDT_VIDPN_SOURCE_MODE *pinned = NULL;
            if (NT_SUCCESS(vidPnIf->pfnAcquireSourceModeSet(pArg->hConstrainingVidPn, path->VidPnSourceId, &smSet, &smIf))) {
                if (NT_SUCCESS(smIf->pfnAcquirePinnedModeInfo(smSet, &pinned)) && pinned) {
                    srcPinned = TRUE;
                    smIf->pfnReleaseModeInfo(smSet, pinned);
                }
                vidPnIf->pfnReleaseSourceModeSet(pArg->hConstrainingVidPn, smSet);
            }
        }

        if (!srcPinned &&
            !(pArg->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE && pArg->EnumPivot.VidPnSourceId == path->VidPnSourceId)) {
            AddSourceModesForPath(ctx, vidPnIf, pArg->hConstrainingVidPn, path->VidPnSourceId);
        }

        // Check if target mode is pinned
        {
            D3DKMDT_HVIDPNTARGETMODESET tmSet = NULL;
            CONST DXGK_VIDPNTARGETMODESET_INTERFACE *tmIf = NULL;
            CONST D3DKMDT_VIDPN_TARGET_MODE *pinned = NULL;
            if (NT_SUCCESS(vidPnIf->pfnAcquireTargetModeSet(pArg->hConstrainingVidPn, path->VidPnTargetId, &tmSet, &tmIf))) {
                if (NT_SUCCESS(tmIf->pfnAcquirePinnedModeInfo(tmSet, &pinned)) && pinned) {
                    tgtPinned = TRUE;
                    tmIf->pfnReleaseModeInfo(tmSet, pinned);
                }
                vidPnIf->pfnReleaseTargetModeSet(pArg->hConstrainingVidPn, tmSet);
            }
        }

        if (!tgtPinned &&
            !(pArg->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET && pArg->EnumPivot.VidPnTargetId == path->VidPnTargetId)) {
            AddTargetModeForPath(ctx, vidPnIf, pArg->hConstrainingVidPn, path->VidPnTargetId);
        }

        // Report rotation & scaling support cleanly only when unpinned (avoids pfnUpdatePathSupportInfo failure)
        {
            BOOLEAN updatePath = FALSE;
            D3DKMDT_VIDPN_PRESENT_PATH updated = *path;

            if (path->ContentTransformation.Scaling == D3DKMDT_VPPS_UNPINNED &&
                !(pArg->EnumPivotType == D3DKMDT_EPT_SCALING &&
                  pArg->EnumPivot.VidPnSourceId == path->VidPnSourceId &&
                  pArg->EnumPivot.VidPnTargetId == path->VidPnTargetId)) {
                RtlZeroMemory(&updated.ContentTransformation.ScalingSupport,
                              sizeof(updated.ContentTransformation.ScalingSupport));
                updated.ContentTransformation.ScalingSupport.Identity = 1;
                updated.ContentTransformation.ScalingSupport.Centered = 1;
                updatePath = TRUE;
            }

            if (path->ContentTransformation.Rotation == D3DKMDT_VPPR_UNPINNED &&
                !(pArg->EnumPivotType == D3DKMDT_EPT_ROTATION &&
                  pArg->EnumPivot.VidPnSourceId == path->VidPnSourceId &&
                  pArg->EnumPivot.VidPnTargetId == path->VidPnTargetId)) {
                RtlZeroMemory(&updated.ContentTransformation.RotationSupport,
                              sizeof(updated.ContentTransformation.RotationSupport));
                updated.ContentTransformation.RotationSupport.Identity = 1;
                updated.ContentTransformation.RotationSupport.Rotate90 = 1;
                updated.ContentTransformation.RotationSupport.Rotate180 = 1;
                updated.ContentTransformation.RotationSupport.Rotate270 = 1;
                updated.ContentTransformation.RotationSupport.Offset0 = 1;
                updatePath = TRUE;
            }

            if (updatePath) {
                topoIf->pfnUpdatePathSupportInfo(topo, &updated);
            }
        }

        status = topoIf->pfnAcquireNextPathInfo(topo, path, &nextPath);
        topoIf->pfnReleasePathInfo(topo, path);
        if (status == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) {
            break;
        }
        if (!NT_SUCCESS(status)) {
            return status;
        }
        path = nextPath;
    }

    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniSetVidPnSourceVisibility(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_SETVIDPNSOURCEVISIBILITY *pArg)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    if (!ctx || !pArg) {
        return STATUS_INVALID_PARAMETER;
    }
    ctx->SourceVisible = pArg->Visible;
    if (!pArg->Visible && ctx->FbVa) {
        RtlZeroMemory(ctx->FbVa, ctx->FbSize);
    } else if (pArg->Visible && ctx->FbVa && ctx->ShadowFb) {
        RtlCopyMemory(ctx->FbVa, ctx->ShadowFb, ctx->FbSize);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniCommitVidPn(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_COMMITVIDPN *CONST pArg)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    CONST DXGK_VIDPN_INTERFACE *vidPnIf = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE *topoIf = NULL;
    CONST D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    NTSTATUS status;

    if (!ctx || !pArg) {
        return STATUS_INVALID_PARAMETER;
    }

    if (pArg->hFunctionalVidPn == NULL) {
        return STATUS_SUCCESS;
    }

    status = ctx->DxgkInterface.DxgkCbQueryVidPnInterface(
        pArg->hFunctionalVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vidPnIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = vidPnIf->pfnGetTopology(pArg->hFunctionalVidPn, &topo, &topoIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = topoIf->pfnAcquireFirstPathInfo(topo, &path);
    if (NT_SUCCESS(status) && path) {
        ctx->CurrentRotation = path->ContentTransformation.Rotation;
        if (ctx->CurrentRotation == D3DKMDT_VPPR_UNPINNED ||
            ctx->CurrentRotation == D3DKMDT_VPPR_UNINITIALIZED) {
            ctx->CurrentRotation = D3DKMDT_VPPR_IDENTITY;
        }
        ctx->FullscreenPresent = TRUE;
        topoIf->pfnReleasePathInfo(topo, path);
    }

    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniUpdateActiveVidPnPresentPath(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH *CONST pArg)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    if (!ctx || !pArg) {
        return STATUS_INVALID_PARAMETER;
    }
    ctx->CurrentRotation = pArg->VidPnPresentPathInfo.ContentTransformation.Rotation;
    if (ctx->CurrentRotation == D3DKMDT_VPPR_UNPINNED ||
        ctx->CurrentRotation == D3DKMDT_VPPR_UNINITIALIZED) {
        ctx->CurrentRotation = D3DKMDT_VPPR_IDENTITY;
    }
    ctx->FullscreenPresent = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniRecommendMonitorModes(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_RECOMMENDMONITORMODES *CONST pArg)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    D3DKMDT_MONITOR_SOURCE_MODE *mode = NULL;
    NTSTATUS status;

    if (!ctx || !pArg || !pArg->pMonitorSourceModeSetInterface) {
        return STATUS_INVALID_PARAMETER;
    }

    status = pArg->pMonitorSourceModeSetInterface->pfnCreateNewModeInfo(
        pArg->hMonitorSourceModeSet, &mode);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    mode->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
    mode->VideoSignalInfo.TotalSize.cx = ctx->FbWidth;
    mode->VideoSignalInfo.TotalSize.cy = ctx->FbHeight;
    mode->VideoSignalInfo.ActiveSize.cx = ctx->FbWidth;
    mode->VideoSignalInfo.ActiveSize.cy = ctx->FbHeight;
    mode->VideoSignalInfo.VSyncFreq.Numerator = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    mode->VideoSignalInfo.VSyncFreq.Denominator = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    mode->VideoSignalInfo.HSyncFreq.Numerator = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    mode->VideoSignalInfo.HSyncFreq.Denominator = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    mode->VideoSignalInfo.PixelRate = D3DKMDT_FREQUENCY_NOTSPECIFIED;
    mode->VideoSignalInfo.ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
    mode->ColorBasis = D3DKMDT_CB_SRGB;
    mode->ColorCoeffDynamicRanges.FirstChannel = 8;
    mode->ColorCoeffDynamicRanges.SecondChannel = 8;
    mode->ColorCoeffDynamicRanges.ThirdChannel = 8;
    mode->ColorCoeffDynamicRanges.FourthChannel = 0;
    mode->Origin = D3DKMDT_MCO_DRIVER;
    mode->Preference = D3DKMDT_MP_PREFERRED;

    status = pArg->pMonitorSourceModeSetInterface->pfnAddMode(
        pArg->hMonitorSourceModeSet, mode);
    if (!NT_SUCCESS(status)) {
        pArg->pMonitorSourceModeSetInterface->pfnReleaseModeInfo(
            pArg->hMonitorSourceModeSet, mode);
    }
    return status;
}

static NTSTATUS APIENTRY SantoniQueryVidPnHWCapability(
    _In_ PVOID MiniportDeviceContext,
    _Inout_ DXGKARG_QUERYVIDPNHWCAPABILITY *pArg)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    if (!pArg) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(&pArg->VidPnHWCaps, sizeof(pArg->VidPnHWCaps));
    pArg->VidPnHWCaps.DriverRotation = 1;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniPresentDisplayOnly(
    _In_ PVOID MiniportDeviceContext,
    _In_ CONST DXGKARG_PRESENT_DISPLAYONLY *pArg)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rot;
    ULONG i;

    if (!ctx || !pArg || !ctx->FbVa) {
        return STATUS_INVALID_PARAMETER;
    }

    if (!pArg->pSource) {
        return STATUS_SUCCESS;
    }

    rot = ctx->CurrentRotation;
    if (rot == D3DKMDT_VPPR_UNINITIALIZED || rot == D3DKMDT_VPPR_UNPINNED) {
        rot = D3DKMDT_VPPR_IDENTITY;
    }
    if ((rot == D3DKMDT_VPPR_ROTATE90 || rot == D3DKMDT_VPPR_ROTATE270) &&
        pArg->Pitch < (INT)(ctx->FbHeight * 4)) {
        rot = D3DKMDT_VPPR_IDENTITY;
    }

    __try {
        if (ctx->FullscreenPresent) {
            RECT fullRect;
            fullRect.left = 0;
            fullRect.top = 0;
            if (rot == D3DKMDT_VPPR_ROTATE90 || rot == D3DKMDT_VPPR_ROTATE270) {
                fullRect.right = (LONG)ctx->FbHeight;
                fullRect.bottom = (LONG)ctx->FbWidth;
                BltRectRotated(ctx, (PUCHAR)pArg->pSource, pArg->Pitch, &fullRect, rot);
            } else if (rot == D3DKMDT_VPPR_ROTATE180) {
                fullRect.right = (LONG)ctx->FbWidth;
                fullRect.bottom = (LONG)ctx->FbHeight;
                BltRectRotated(ctx, (PUCHAR)pArg->pSource, pArg->Pitch, &fullRect, rot);
            } else {
                fullRect.right = (LONG)ctx->FbWidth;
                fullRect.bottom = (LONG)ctx->FbHeight;
                BltRectUnrotated(ctx, (PUCHAR)pArg->pSource, pArg->Pitch, &fullRect);
            }
            ctx->FullscreenPresent = FALSE;
            return STATUS_SUCCESS;
        }

        // Apply moves (copy from pSource DestRect directly for 100% glitch-free scrolling)
        for (i = 0; i < pArg->NumMoves; i++) {
            if (rot == D3DKMDT_VPPR_IDENTITY) {
                BltRectUnrotated(ctx, (PUCHAR)pArg->pSource, pArg->Pitch, &pArg->pMoves[i].DestRect);
            } else {
                BltRectRotated(ctx, (PUCHAR)pArg->pSource, pArg->Pitch, &pArg->pMoves[i].DestRect, rot);
            }
        }

        // Apply dirty rects
        for (i = 0; i < pArg->NumDirtyRects; i++) {
            if (rot == D3DKMDT_VPPR_IDENTITY) {
                BltRectUnrotated(ctx, (PUCHAR)pArg->pSource, pArg->Pitch, &pArg->pDirtyRect[i]);
            } else {
                BltRectRotated(ctx, (PUCHAR)pArg->pSource, pArg->Pitch, &pArg->pDirtyRect[i], rot);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }

    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY SantoniStopDeviceAndReleasePostDisplayOwnership(
    _In_ PVOID MiniportDeviceContext,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ PDXGK_DISPLAY_INFORMATION DisplayInfo)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(TargetId);

    if (!ctx || !DisplayInfo) {
        return STATUS_INVALID_PARAMETER;
    }

    // Wake backlight before handing display back to firmware/BasicDisplay
    WledSetPower(ctx, TRUE);

    RtlZeroMemory(DisplayInfo, sizeof(*DisplayInfo));
    DisplayInfo->Width         = ctx->FbWidth;
    DisplayInfo->Height        = ctx->FbHeight;
    DisplayInfo->Pitch         = ctx->FbPitch;
    DisplayInfo->ColorFormat   = ctx->FbFormat;
    DisplayInfo->PhysicAddress = ctx->FbPhys;
    DisplayInfo->TargetId      = SANTONI_CHILD_UID;
    DisplayInfo->AcpiId        = 0;

    return SantoniStopDevice(ctx);
}

static NTSTATUS APIENTRY SantoniSystemDisplayEnable(
    _In_ PVOID MiniportDeviceContext,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _In_ PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags,
    _Out_ UINT *Width,
    _Out_ UINT *Height,
    _Out_ D3DDDIFORMAT *ColorFormat)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(TargetId);
    UNREFERENCED_PARAMETER(Flags);

    if (!ctx || !Width || !Height || !ColorFormat) {
        return STATUS_INVALID_PARAMETER;
    }

    // Ensure backlight is ON for BugCheck / System display
    WledSetPower(ctx, TRUE);

    *Width       = ctx->FbWidth;
    *Height      = ctx->FbHeight;
    *ColorFormat = ctx->FbFormat;
    return STATUS_SUCCESS;
}

static VOID APIENTRY SantoniSystemDisplayWrite(
    _In_ PVOID MiniportDeviceContext,
    _In_ PVOID Source,
    _In_ UINT SourceWidth,
    _In_ UINT SourceHeight,
    _In_ UINT SourceStride,
    _In_ UINT PositionX,
    _In_ UINT PositionY)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)MiniportDeviceContext;
    UINT y;

    if (!ctx || !ctx->FbVa || !Source) {
        return;
    }

    for (y = 0; y < SourceHeight; y++) {
        UINT dstY = PositionY + y;
        UINT copyW = SourceWidth;
        if (dstY >= ctx->FbHeight) break;
        if (PositionX >= ctx->FbWidth) break;
        if (PositionX + copyW > ctx->FbWidth) copyW = ctx->FbWidth - PositionX;
        RtlCopyMemory(
            ctx->FbVa + (SIZE_T)dstY * (SIZE_T)ctx->FbPitch + (SIZE_T)PositionX * 4,
            (PUCHAR)Source + (SIZE_T)y * (SIZE_T)SourceStride,
            (SIZE_T)copyW * 4);
    }
}

static NTSTATUS APIENTRY SantoniEscape(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_ESCAPE *pEscape)
{
    PSANTONI_DEVICE_CONTEXT ctx = (PSANTONI_DEVICE_CONTEXT)hAdapter;
    if (!ctx || !pEscape || !pEscape->pPrivateDriverData ||
        pEscape->PrivateDriverDataSize < sizeof(SANTONI_FLASH_ESCAPE)) {
        return STATUS_INVALID_PARAMETER;
    }

    PSANTONI_FLASH_ESCAPE esc = (PSANTONI_FLASH_ESCAPE)pEscape->pPrivateDriverData;
    if (esc->Magic != SANTONI_ESCAPE_MAGIC) {
        return STATUS_NOT_SUPPORTED;
    }

    if (esc->Command == SANTONI_ESCAPE_FLASH_SET) {
        FlashSetPower(ctx, esc->Enabled != 0);
    }

    esc->Enabled = ctx->FlashOn ? 1UL : 0UL;
    esc->Ready   = ctx->FlashReady ? 1UL : 0UL;
    return STATUS_SUCCESS;
}

static VOID APIENTRY SantoniUnload(VOID)
{
}

NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    KMDDOD_INITIALIZATION_DATA initData;

    RtlZeroMemory(&initData, sizeof(initData));
    initData.Version                                     = DXGKDDI_INTERFACE_VERSION_WIN8;
    initData.DxgkDdiAddDevice                            = SantoniAddDevice;
    initData.DxgkDdiStartDevice                          = SantoniStartDevice;
    initData.DxgkDdiStopDevice                           = SantoniStopDevice;
    initData.DxgkDdiResetDevice                          = SantoniResetDevice;
    initData.DxgkDdiRemoveDevice                         = SantoniRemoveDevice;
    initData.DxgkDdiDispatchIoRequest                    = SantoniDispatchIoRequest;
    initData.DxgkDdiInterruptRoutine                     = SantoniInterruptRoutine;
    initData.DxgkDdiDpcRoutine                           = SantoniDpcRoutine;
    initData.DxgkDdiQueryChildRelations                  = SantoniQueryChildRelations;
    initData.DxgkDdiQueryChildStatus                     = SantoniQueryChildStatus;
    initData.DxgkDdiQueryDeviceDescriptor                = SantoniQueryDeviceDescriptor;
    initData.DxgkDdiSetPowerState                        = SantoniSetPowerState;
    initData.DxgkDdiUnload                               = SantoniUnload;
    initData.DxgkDdiQueryInterface                       = SantoniQueryInterface;
    initData.DxgkDdiQueryAdapterInfo                     = SantoniQueryAdapterInfo;
    initData.DxgkDdiSetPointerPosition                   = SantoniSetPointerPosition;
    initData.DxgkDdiSetPointerShape                      = SantoniSetPointerShape;
    initData.DxgkDdiIsSupportedVidPn                     = SantoniIsSupportedVidPn;
    initData.DxgkDdiRecommendFunctionalVidPn             = SantoniRecommendFunctionalVidPn;
    initData.DxgkDdiEnumVidPnCofuncModality              = SantoniEnumVidPnCofuncModality;
    initData.DxgkDdiSetVidPnSourceVisibility             = SantoniSetVidPnSourceVisibility;
    initData.DxgkDdiCommitVidPn                          = SantoniCommitVidPn;
    initData.DxgkDdiUpdateActiveVidPnPresentPath         = SantoniUpdateActiveVidPnPresentPath;
    initData.DxgkDdiRecommendMonitorModes                = SantoniRecommendMonitorModes;
    initData.DxgkDdiQueryVidPnHWCapability               = SantoniQueryVidPnHWCapability;
    initData.DxgkDdiPresentDisplayOnly                   = SantoniPresentDisplayOnly;
    initData.DxgkDdiStopDeviceAndReleasePostDisplayOwnership = SantoniStopDeviceAndReleasePostDisplayOwnership;
    initData.DxgkDdiSystemDisplayEnable                  = SantoniSystemDisplayEnable;
    initData.DxgkDdiSystemDisplayWrite                   = SantoniSystemDisplayWrite;
    initData.DxgkDdiEscape                               = SantoniEscape;

    return DxgkInitializeDisplayOnlyDriver(DriverObject, RegistryPath, &initData);
}
