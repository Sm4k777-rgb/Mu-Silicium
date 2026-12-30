//
// SantoniD3d11.cpp — D3D11.1 / WDDM 1.3 User-Mode Driver Front-End for Adreno 505
// Wraps Mesa 26.2.7 Freedreno FD505 d3d10umd (SantoniD3d10.dll) so Windows 11
// d3d11.dll / dwm.exe gets full D3D11_1 + WDDM 1.3 DDI (FL 10_0) with valid
// 3DPIPELINESUPPORT caps, BD-198 compliant MPO-inert DXGI 1.2/1.3 tables,
// scissored ClearView via Bc250ClearView, and kernel-side diagnostic telemetry.
//
// Target: Xiaomi Redmi 4X (santoni / MSM8940 / Adreno 505) — Windows 11 ARM64
//

#include <windows.h>
#include <winternl.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

#pragma warning(push)
#pragma warning(disable:4201)
#define D3D10DDI_MINOR_HEADER_VERSION 2
#include <d3d10_1.h>
#include <d3d11.h>
#include <d3d10umddi.h>
#pragma warning(pop)

namespace santonid3d11 {

// ============================================================================
// Kernel-Mode UMD Diagnostic Telemetry:
//   - Size-encoded stage bits (0x1000 + bit) via pfnQueryAdapterInfoCb (immune to dxgkrnl zeroing)
//   - Bidirectional 16-byte "PMDU" escape via pfnEscapeCb inside CreateDevice / Present
// ============================================================================

static const UINT32 kUmdDiagMagic = 0x554D4450u; // "PMDU"

enum UmdStageBit : UINT32 {
    kStageOpen10Enter   = 0,
    kStageOpen10_2Enter = 1,
    kStageLoadFail      = 2,
    kStageHostedOk      = 3,
    kStageHostedFail    = 4,
    kStageGetVersions   = 5,
    kStageGetCaps3D     = 6,
    kStageCreateDevIn   = 7,
    kStageCreateDevOk   = 8,
    kStageCreateDevFail = 9,
    kStageFirstPresent  = 10,
};

enum UmdStage2Bit : UINT32 {
    kS2CheckFmt       = 0,
    kS2BgRtOk         = 1,
    kS2BgRtZero       = 2,
    kS2MpoCaps        = 3,
    kS2CreateRes      = 4,
    kS2CreateResPrim  = 5,
    kS2OpenRes        = 6,
    kS2CreateShader   = 7,
    kS2SetDispMode    = 8,
    kS2DrawOrClear    = 9,
    kS2PresentOrBlt   = 10,
    kS2SetError       = 11,
    kS2DestroyDev     = 12,
    kS2AllocCb        = 13,
    kS2Lock2Cb        = 14,
    kS2MakeResCb      = 15,
    kS2ShaderDone     = 16,
    kS2CreateView     = 17,
    kS2CreateState    = 18,
    kS2Flush          = 19,
    kS2Crash          = 20,
};

static volatile LONG g_Stage2Sent = 0;

static void SendDiagStage2(D3D10DDI_HRTADAPTER rtAdapter,
                           PFND3DDDI_QUERYADAPTERINFOCB qaiCb,
                           UINT32 bit)
{
    if (!qaiCb || !rtAdapter.handle || bit >= 32u) return;
    LONG mask = (LONG)(1u << bit);
    if ((InterlockedOr(&g_Stage2Sent, mask) & mask) != 0) return;
    BYTE buf[0x1040];
    D3DDDICB_QUERYADAPTERINFO req;
    ZeroMemory(&req, sizeof(req));
    req.pPrivateDriverData    = buf;
    req.PrivateDriverDataSize = 0x1020u + bit;
    (void)qaiCb(rtAdapter.handle, &req);
}

struct UmdDiagPing {
    UINT32 Magic;
    UINT32 Event;
    UINT32 Param1;
    UINT32 Param2;
};

static void SendDiagStage(D3D10DDI_HRTADAPTER rtAdapter,
                          PFND3DDDI_QUERYADAPTERINFOCB qaiCb,
                          UINT32 stageBit)
{
    if (!qaiCb || !rtAdapter.handle || stageBit >= 32u) return;
    BYTE buf[0x1020];
    D3DDDICB_QUERYADAPTERINFO req;
    ZeroMemory(&req, sizeof(req));
    req.pPrivateDriverData    = buf;
    req.PrivateDriverDataSize = 0x1000u + stageBit;
    (void)qaiCb(rtAdapter.handle, &req);
}

static void SendDiagEscape(HANDLE hKmtAdapter,
                           HANDLE hKmtDevice,
                           PFND3DDDI_ESCAPECB escapeCb,
                           UINT32 evt, UINT32 p1, UINT32 p2)
{
    if (!escapeCb || !hKmtAdapter) return;
    UmdDiagPing ping = { kUmdDiagMagic, evt, p1, p2 };
    D3DDDICB_ESCAPE esc;
    ZeroMemory(&esc, sizeof(esc));
    esc.hDevice               = hKmtDevice;
    esc.pPrivateDriverData    = &ping;
    esc.PrivateDriverDataSize = sizeof(ping);
    (void)escapeCb(hKmtAdapter, &esc);
}

// ============================================================================
// Hosted SantoniD3d10.dll Loader (Sibling DLL in DriverStore %13%)
// ============================================================================

typedef HRESULT(APIENTRY *PFN_OpenAdapter10)(D3D10DDIARG_OPENADAPTER *);
typedef HRESULT(APIENTRY *PFN_OpenAdapter10_2)(D3D10DDIARG_OPENADAPTER *);
typedef HRESULT(APIENTRY *PFN_HostedPresentMpo)(DXGI_DDI_ARG_PRESENTMULTIPLANEOVERLAY *);
typedef VOID(APIENTRY *PFN_HostedClearView)(D3D10DDI_HDEVICE, UINT, VOID *, CONST FLOAT *, CONST D3D10_DDI_RECT *, UINT);
typedef HRESULT(APIENTRY *PFN_HostedBlt)(DXGI_DDI_ARG_BLT *);
typedef HRESULT(APIENTRY *PFN_HostedPresent)(DXGI_DDI_ARG_PRESENT *);

static SRWLOCK g_LoadLock = SRWLOCK_INIT;
static HMODULE g_HostedMod = nullptr;
static DWORD   g_LoadErr   = 0;
static PFN_OpenAdapter10    g_HostedOpen10   = nullptr;
static PFN_OpenAdapter10_2  g_HostedOpen10_2 = nullptr;
static PFN_HostedPresentMpo g_HostedMpo      = nullptr;
static PFN_HostedClearView  g_HostedClearView = nullptr;

static HMODULE LoadHostedD3d10(DWORD *outErr)
{
    if (outErr) *outErr = 0;
    HMODULE mod = *(HMODULE volatile *)&g_HostedMod;
    if (mod) return mod;

    AcquireSRWLockExclusive(&g_LoadLock);
    if (!g_HostedMod) {
        wchar_t path[1024];
        ZeroMemory(path, sizeof(path));
        HMODULE self = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCWSTR)(void *)&LoadHostedD3d10, &self) && self) {
            DWORD len = GetModuleFileNameW(self, path, ARRAYSIZE(path) - 32);
            if (len > 0 && len < ARRAYSIZE(path) - 32) {
                wchar_t *slash = wcsrchr(path, L'\\');
                if (slash) {
                    wcscpy_s(slash + 1, ARRAYSIZE(path) - (size_t)(slash + 1 - path), L"SantoniD3d10.dll");
                    g_HostedMod = LoadLibraryExW(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
                    if (!g_HostedMod) {
                        g_LoadErr = GetLastError();
                    }
                }
            }
        }
        if (!g_HostedMod) {
            g_HostedMod = LoadLibraryW(L"SantoniD3d10.dll");
            if (!g_HostedMod && g_LoadErr == 0) g_LoadErr = GetLastError();
        }
        if (g_HostedMod) {
            g_HostedOpen10    = (PFN_OpenAdapter10)(void *)GetProcAddress(g_HostedMod, "OpenAdapter10");
            g_HostedOpen10_2  = (PFN_OpenAdapter10_2)(void *)GetProcAddress(g_HostedMod, "OpenAdapter10_2");
            g_HostedMpo       = (PFN_HostedPresentMpo)(void *)GetProcAddress(g_HostedMod, "Bc250PresentMultiplaneOverlay");
            g_HostedClearView = (PFN_HostedClearView)(void *)GetProcAddress(g_HostedMod, "Bc250ClearView");
        }
    }
    mod = g_HostedMod;
    if (outErr) *outErr = g_LoadErr;
    ReleaseSRWLockExclusive(&g_LoadLock);
    return mod;
}

// ============================================================================
// Adapter & Device Tables (Identical hDrvDevice Layout for Zero-Overhead Draws)
// ============================================================================

struct Adapter {
    void *hosted_adapter;
    D3D10_2DDI_ADAPTERFUNCS hosted;
    D3D10DDI_HRTADAPTER rt_adapter;
    PFND3DDDI_QUERYADAPTERINFOCB query_adapter_info;
    SIZE_T hosted_device_size;
    UINT size_version;
    UINT size_flags;
    volatile LONG size_valid;
};

struct Device {
    UINT magic;
    Device *self;
    Adapter *adapter;
    D3D10DDI_DEVICEFUNCS hosted;
    DXGI_DDI_BASE_FUNCTIONS hosted_dxgi;
    const D3D10DDI_CORELAYER_DEVICECALLBACKS *um;
    D3D10DDI_CORELAYER_DEVICECALLBACKS um_wrap;
    D3DDDI_DEVICECALLBACKS kt;
    D3DDDI_DEVICECALLBACKS kt_wrap;
    HANDLE hKmtDevice;
    D3D10DDI_HRTDEVICE hRTDevice;
    D3D10DDI_HRTCORELAYER hRTCoreLayer;
    UINT interface_version;
    UINT create_flags;
};

static const UINT kDeviceMagic  = 0x53313144u; // "D11S"
static const UINT kAdapterSlots = 16;
static const UINT kDeviceSlots  = 128;

static SRWLOCK g_StateLock = SRWLOCK_INIT;
static Adapter g_Adapters[kAdapterSlots];
static bool    g_AdapterUsed[kAdapterSlots];
struct DeviceSlot {
    void   *base;
    Device *record;
};
static DeviceSlot g_Devices[kDeviceSlots];

static PFN_HostedBlt     g_HostedBlt     = nullptr;
static PFN_HostedPresent g_HostedPresent = nullptr;
static volatile LONG     g_FirstPresentLogged = 0;

// Compile-time WDK 10.0.26100 layout assertions (exact parity with Windows 11 d3d11.dll)
static_assert(sizeof(D3D10DDI_DEVICEFUNCS)      == 101 * sizeof(void *), "D3D10DDI_DEVICEFUNCS shape changed");
static_assert(sizeof(D3D11_1DDI_DEVICEFUNCS)    == 155 * sizeof(void *), "D3D11_1DDI_DEVICEFUNCS shape changed");
static_assert(sizeof(D3DWDDM1_3DDI_DEVICEFUNCS) == 164 * sizeof(void *), "D3DWDDM1_3DDI_DEVICEFUNCS shape changed");
static_assert(sizeof(DXGI1_2_DDI_BASE_FUNCTIONS) == 15 * sizeof(void *), "DXGI1_2_DDI_BASE_FUNCTIONS shape changed");
static_assert(sizeof(DXGI1_3_DDI_BASE_FUNCTIONS) == 18 * sizeof(void *), "DXGI1_3_DDI_BASE_FUNCTIONS shape changed");
static_assert(offsetof(D3DWDDM1_3DDI_DEVICEFUNCS, pfnUpdateTileMappings) == sizeof(D3D11_1DDI_DEVICEFUNCS),
              "D3DWDDM1_3DDI_DEVICEFUNCS head mismatch");
static_assert(offsetof(D3D11DDIARG_CREATERESOURCE, ByteStride) == sizeof(D3D10DDIARG_CREATERESOURCE),
              "D3D10DDIARG_CREATERESOURCE prefix mismatch");
static_assert(offsetof(D3D11_1_DDI_RASTERIZER_DESC, ForcedSampleCount) == sizeof(D3D10_DDI_RASTERIZER_DESC),
              "D3D10_DDI_RASTERIZER_DESC prefix mismatch");

static Adapter *AdapterOf(D3D10DDI_HADAPTER hAdapter)
{
    void *hosted = hAdapter.pDrvPrivate;
    if (!hosted) return nullptr;
    Adapter *found = nullptr;
    AcquireSRWLockShared(&g_StateLock);
    for (UINT i = 0; i < kAdapterSlots; ++i) {
        if (g_AdapterUsed[i] && g_Adapters[i].hosted_adapter == hosted) {
            found = &g_Adapters[i];
            break;
        }
    }
    ReleaseSRWLockShared(&g_StateLock);
    return found;
}

static Device *DeviceOf(D3D10DDI_HDEVICE hDevice)
{
    void *base = hDevice.pDrvPrivate;
    if (!base) return nullptr;
    for (UINT i = 0; i < kDeviceSlots; ++i) {
        void *slot = *(void *volatile *)&g_Devices[i].base;
        if (!slot) return nullptr;
        if (slot == base) return g_Devices[i].record;
    }
    return nullptr;
}

static bool PublishDevice(void *hostedBase, Device *record)
{
    if (!hostedBase || !record) return false;
    bool ok = false;
    AcquireSRWLockExclusive(&g_StateLock);
    for (UINT i = 0; i < kDeviceSlots; ++i) {
        if (g_Devices[i].base && g_Devices[i].base != hostedBase) continue;
        g_Devices[i].record = record;
        MemoryBarrier();
        InterlockedExchangePointer(&g_Devices[i].base, hostedBase);
        ok = true;
        break;
    }
    ReleaseSRWLockExclusive(&g_StateLock);
    return ok;
}

static void RetireDevice(Device *record)
{
    if (!record) return;
    AcquireSRWLockExclusive(&g_StateLock);
    for (UINT i = 0; i < kDeviceSlots; ++i) {
        if (g_Devices[i].record != record) continue;
        UINT last = i;
        for (UINT j = i + 1; j < kDeviceSlots && g_Devices[j].base; ++j) last = j;
        g_Devices[i].record = g_Devices[last].record;
        InterlockedExchangePointer(&g_Devices[i].base, g_Devices[last].base);
        if (last != i) {
            g_Devices[last].record = nullptr;
            InterlockedExchangePointer(&g_Devices[last].base, nullptr);
        }
        break;
    }
    ReleaseSRWLockExclusive(&g_StateLock);
    record->magic = 0;
    record->self  = nullptr;
}

static void CreateFailed(Device *dev)
{
    if (dev && dev->um && dev->um->pfnSetErrorCb) {
        dev->um->pfnSetErrorCb(dev->hRTCoreLayer, E_OUTOFMEMORY);
    }
}

static void NotePresent(DXGI_DDI_HDEVICE hDevice, UINT kind)
{
    if (InterlockedCompareExchange(&g_FirstPresentLogged, 1, 0) == 0) {
        D3D10DDI_HDEVICE dh;
        dh.pDrvPrivate = (void *)hDevice;
        Device *dev = DeviceOf(dh);
        if (dev && dev->adapter) {
            SendDiagStage(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kStageFirstPresent);
            SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2PresentOrBlt);
            SendDiagEscape(dev->adapter->rt_adapter.handle, dev->hKmtDevice, dev->kt.pfnEscapeCb, 7, kind, dev->interface_version);
        }
    }
}

// ============================================================================
// Argument Translators (D3D11_1 / WDDM 1.3 -> D3D10_0)
// ============================================================================

#define FRONT_DEVICE(handle, failed) \
    Device *dev = DeviceOf(handle);  \
    if (!dev) return failed;

static const UINT kSigMax = 128;
struct SigBuffer {
    D3D10DDIARG_SIGNATURE_ENTRY in[kSigMax];
    D3D10DDIARG_SIGNATURE_ENTRY out[kSigMax];
    D3D10DDIARG_STAGE_IO_SIGNATURES sig;
};

static const D3D10DDIARG_STAGE_IO_SIGNATURES *TranslateSig(
    const D3D11_1DDIARG_STAGE_IO_SIGNATURES *from, SigBuffer *buf)
{
    ZeroMemory(&buf->sig, sizeof(buf->sig));
    if (!from) return &buf->sig;
    UINT ni = from->NumInputSignatureEntries;
    UINT no = from->NumOutputSignatureEntries;
    if (ni > kSigMax || no > kSigMax) return &buf->sig;
    if (ni && from->pInputSignature) {
        for (UINT i = 0; i < ni; ++i) {
            buf->in[i].SystemValue = from->pInputSignature[i].SystemValue;
            buf->in[i].Register    = from->pInputSignature[i].Register;
            buf->in[i].Mask        = from->pInputSignature[i].Mask;
        }
        buf->sig.pInputSignature = buf->in;
        buf->sig.NumInputSignatureEntries = ni;
    }
    if (no && from->pOutputSignature) {
        for (UINT i = 0; i < no; ++i) {
            buf->out[i].SystemValue = from->pOutputSignature[i].SystemValue;
            buf->out[i].Register    = from->pOutputSignature[i].Register;
            buf->out[i].Mask        = from->pOutputSignature[i].Mask;
        }
        buf->sig.pOutputSignature = buf->out;
        buf->sig.NumOutputSignatureEntries = no;
    }
    return &buf->sig;
}

static const UINT kSoMax = 128;
struct SoBuffer {
    D3D10DDIARG_STREAM_OUTPUT_DECLARATION_ENTRY entries[kSoMax];
    D3D10DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT arg;
};

static bool TranslateSo(const D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *from, SoBuffer *buf)
{
    ZeroMemory(&buf->arg, sizeof(buf->arg));
    if (!from) return false;
    buf->arg.pShaderCode = from->pShaderCode;
    buf->arg.NumEntries  = from->NumEntries;
    buf->arg.StreamOutputStrideInBytes =
        (from->NumStrides && from->BufferStridesInBytes) ? from->BufferStridesInBytes[0] : 0;
    if (from->NumEntries > kSoMax) {
        buf->arg.NumEntries = 0;
        return true;
    }
    if (from->NumEntries && from->pOutputStreamDecl) {
        for (UINT i = 0; i < from->NumEntries; ++i) {
            buf->entries[i].OutputSlot    = from->pOutputStreamDecl[i].OutputSlot;
            buf->entries[i].RegisterIndex = from->pOutputStreamDecl[i].RegisterIndex;
            buf->entries[i].RegisterMask  = from->pOutputStreamDecl[i].RegisterMask;
        }
        buf->arg.pOutputStreamDecl = buf->entries;
    }
    return true;
}

static void TranslateBlend(const D3D11_1_DDI_BLEND_DESC *from, D3D10_DDI_BLEND_DESC *to)
{
    ZeroMemory(to, sizeof(*to));
    if (!from) return;
    const D3D11_1_DDI_RENDER_TARGET_BLEND_DESC &z = from->RenderTarget[0];
    to->AlphaToCoverageEnable = from->AlphaToCoverageEnable;
    to->SrcBlend       = z.SrcBlend;
    to->DestBlend      = z.DestBlend;
    to->BlendOp        = z.BlendOp;
    to->SrcBlendAlpha  = z.SrcBlendAlpha;
    to->DestBlendAlpha = z.DestBlendAlpha;
    to->BlendOpAlpha   = z.BlendOpAlpha;
    for (UINT i = 0; i < D3D10_DDI_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) {
        const D3D11_1_DDI_RENDER_TARGET_BLEND_DESC &rt =
            from->RenderTarget[from->IndependentBlendEnable ? i : 0];
        to->BlendEnable[i]           = rt.BlendEnable;
        to->RenderTargetWriteMask[i] = rt.RenderTargetWriteMask;
    }
}

static bool TranslateSrv(const D3D11DDIARG_CREATESHADERRESOURCEVIEW *from,
                         D3D10DDIARG_CREATESHADERRESOURCEVIEW *to)
{
    ZeroMemory(to, sizeof(*to));
    if (!from) return false;
    to->hDrvResource      = from->hDrvResource;
    to->Format            = from->Format;
    to->ResourceDimension = from->ResourceDimension;
    switch (from->ResourceDimension) {
    case D3D10DDIRESOURCE_BUFFER:    to->Buffer = from->Buffer; return true;
    case D3D10DDIRESOURCE_TEXTURE1D: to->Tex1D  = from->Tex1D;  return true;
    case D3D10DDIRESOURCE_TEXTURE2D: to->Tex2D  = from->Tex2D;  return true;
    case D3D10DDIRESOURCE_TEXTURE3D: to->Tex3D  = from->Tex3D;  return true;
    case D3D10DDIRESOURCE_TEXTURECUBE:
        to->TexCube.MostDetailedMip = from->TexCube.MostDetailedMip;
        to->TexCube.MipLevels       = from->TexCube.MipLevels;
        return true;
    default:
        return false;
    }
}

static bool TranslateDsv(const D3D11DDIARG_CREATEDEPTHSTENCILVIEW *from,
                         D3D10DDIARG_CREATEDEPTHSTENCILVIEW *to)
{
    ZeroMemory(to, sizeof(*to));
    if (!from) return false;
    to->hDrvResource      = from->hDrvResource;
    to->Format            = from->Format;
    to->ResourceDimension = from->ResourceDimension;
    switch (from->ResourceDimension) {
    case D3D10DDIRESOURCE_TEXTURE1D:   to->Tex1D   = from->Tex1D;   return true;
    case D3D10DDIRESOURCE_TEXTURE2D:   to->Tex2D   = from->Tex2D;   return true;
    case D3D10DDIRESOURCE_TEXTURECUBE: to->TexCube = from->TexCube; return true;
    default:
        return false;
    }
}

// Forward declarations for table fills
static void FillDeviceFuncs(D3D11_1DDI_DEVICEFUNCS *out, const D3D10DDI_DEVICEFUNCS &hosted);
static void FillDeviceFuncs13(D3DWDDM1_3DDI_DEVICEFUNCS *out, const D3D10DDI_DEVICEFUNCS &hosted);

// ============================================================================
// Device DDI Thunks & Real 11.1 / WDDM 1.3 Bodies
// ============================================================================

static VOID APIENTRY ThunkDefaultCbUpdate(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hRes, UINT sub,
                                          CONST D3D10_DDI_BOX *box, CONST VOID *data,
                                          UINT rowPitch, UINT depthPitch, UINT copyFlags)
{
    (void)copyFlags;
    FRONT_DEVICE(hDevice, )
    dev->hosted.pfnDefaultConstantBufferUpdateSubresourceUP(hDevice, hRes, sub, box, data, rowPitch, depthPitch);
}

#define FRONT_CB(Stage)                                                                             \
static VOID APIENTRY Thunk##Stage##SetCB(D3D10DDI_HDEVICE hDevice, UINT start, UINT num,            \
                                         CONST D3D10DDI_HRESOURCE *res, CONST UINT *f, CONST UINT *c) \
{                                                                                                   \
    (void)f; (void)c;                                                                               \
    FRONT_DEVICE(hDevice, )                                                                         \
    dev->hosted.pfn##Stage##SetConstantBuffers(hDevice, start, num, res);                           \
}
FRONT_CB(Vs)
FRONT_CB(Ps)
FRONT_CB(Gs)
#undef FRONT_CB

static VOID APIENTRY ThunkSetRenderTargets(D3D10DDI_HDEVICE hDevice, CONST D3D10DDI_HRENDERTARGETVIEW *rtvs,
                                           UINT numRtvs, UINT clearSlots, D3D10DDI_HDEPTHSTENCILVIEW dsv,
                                           CONST D3D11DDI_HUNORDEREDACCESSVIEW *uavs, CONST UINT *offs,
                                           UINT uavStart, UINT numUavs, UINT uavRangeStart, UINT uavRangeSize)
{
    (void)uavs; (void)offs; (void)uavStart; (void)numUavs; (void)uavRangeStart; (void)uavRangeSize;
    FRONT_DEVICE(hDevice, )
    dev->hosted.pfnSetRenderTargets(hDevice, rtvs, numRtvs, clearSlots, dsv);
}

static VOID APIENTRY ThunkCopyRegion(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE dst, UINT dstSub,
                                     UINT dx, UINT dy, UINT dz, D3D10DDI_HRESOURCE src, UINT srcSub,
                                     CONST D3D10_DDI_BOX *box, UINT copyFlags)
{
    (void)copyFlags;
    FRONT_DEVICE(hDevice, )
    dev->hosted.pfnResourceCopyRegion(hDevice, dst, dstSub, dx, dy, dz, src, srcSub, box);
}

static VOID APIENTRY ThunkUpdateSubresourceUP(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hRes, UINT sub,
                                              CONST D3D10_DDI_BOX *box, CONST VOID *data,
                                              UINT rowPitch, UINT depthPitch, UINT copyFlags)
{
    (void)copyFlags;
    FRONT_DEVICE(hDevice, )
    dev->hosted.pfnResourceUpdateSubresourceUP(hDevice, hRes, sub, box, data, rowPitch, depthPitch);
}

static BOOL APIENTRY ThunkFlush(D3D10DDI_HDEVICE hDevice, UINT flushFlags)
{
    (void)flushFlags;
    FRONT_DEVICE(hDevice, TRUE)
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2Flush);
    dev->hosted.pfnFlush(hDevice);
    return TRUE;
}

static VOID APIENTRY ThunkRelocate(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_DEVICEFUNCS *funcs)
{
    FRONT_DEVICE(hDevice, )
    if (funcs) FillDeviceFuncs(funcs, dev->hosted);
}

static VOID APIENTRY ThunkRelocate13(D3D10DDI_HDEVICE hDevice, D3DWDDM1_3DDI_DEVICEFUNCS *funcs)
{
    FRONT_DEVICE(hDevice, )
    if (funcs) FillDeviceFuncs13(funcs, dev->hosted);
}

static VOID APIENTRY ThunkCheckMsaa13(D3D10DDI_HDEVICE hDevice, DXGI_FORMAT fmt, UINT samples,
                                      UINT flags, UINT *numLevels)
{
    FRONT_DEVICE(hDevice, )
    if (flags & D3DWDDM1_3DDI_CHECK_MULTISAMPLE_QUALITY_LEVELS_TILED_RESOURCE) {
        if (numLevels) *numLevels = 0;
        return;
    }
    dev->hosted.pfnCheckMultisampleQualityLevels(hDevice, fmt, samples, numLevels);
}

static SIZE_T APIENTRY ThunkCalcResSize(D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATERESOURCE *args)
{
    FRONT_DEVICE(hDevice, 0)
    return dev->hosted.pfnCalcPrivateResourceSize(
        hDevice, reinterpret_cast<CONST D3D10DDIARG_CREATERESOURCE *>(args));
}

static Device *FindDevByKmt(HANDLE hDev)
{
    for (UINT i = 0; i < kDeviceSlots; ++i) {
        void *slot = *(void *volatile *)&g_Devices[i].base;
        if (!slot) return nullptr;
        Device *r = g_Devices[i].record;
        if (r && r->hKmtDevice == hDev) return r;
    }
    return nullptr;
}

static Device *FindDevByCore(D3D10DDI_HRTCORELAYER hCore)
{
    for (UINT i = 0; i < kDeviceSlots; ++i) {
        void *slot = *(void *volatile *)&g_Devices[i].base;
        if (!slot) return nullptr;
        Device *r = g_Devices[i].record;
        if (r && r->hRTCoreLayer.handle == hCore.handle) return r;
    }
    return nullptr;
}

static VOID APIENTRY WrapSetErrorCb(D3D10DDI_HRTCORELAYER hCore, HRESULT hr)
{
    Device *dev = FindDevByCore(hCore);
    if (dev && dev->adapter) {
        SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2SetError);
        SendDiagEscape(dev->adapter->rt_adapter.handle, dev->hKmtDevice, dev->kt.pfnEscapeCb, 8, 0, (UINT32)hr);
    }
    if (dev && dev->um && dev->um->pfnSetErrorCb) dev->um->pfnSetErrorCb(hCore, hr);
}

static volatile LONG g_AllocEscSent = 0;
static volatile LONG g_LockOkEscSent = 0;
static volatile LONG g_LockFailEscSent = 0;

static HRESULT APIENTRY WrapAllocateCb(HANDLE hDev, D3DDDICB_ALLOCATE *pData)
{
    Device *dev = FindDevByKmt(hDev);
    HRESULT hr = (dev && dev->kt.pfnAllocateCb) ? dev->kt.pfnAllocateCb(hDev, pData) : E_FAIL;
    if (dev && dev->adapter) {
        SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2AllocCb);
        if (FAILED(hr) || InterlockedCompareExchange(&g_AllocEscSent, 1, 0) == 0) {
            SendDiagEscape(dev->adapter->rt_adapter.handle, dev->hKmtDevice, dev->kt.pfnEscapeCb, 9, 0, (UINT32)hr);
        }
    }
    return hr;
}

static HRESULT APIENTRY WrapLock2Cb(HANDLE hDev, D3DDDICB_LOCK2 *pData)
{
    Device *dev = FindDevByKmt(hDev);
    HRESULT hr = (dev && dev->kt.pfnLock2Cb) ? dev->kt.pfnLock2Cb(hDev, pData) : E_FAIL;
    if (dev && dev->adapter) {
        SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2Lock2Cb);
        UINT32 hAlloc = pData ? (UINT32)pData->hAllocation : 0u;
        if (FAILED(hr)) {
            if (InterlockedIncrement(&g_LockFailEscSent) <= 16) {
                SendDiagEscape(dev->adapter->rt_adapter.handle, dev->hKmtDevice, dev->kt.pfnEscapeCb, 10, hAlloc, (UINT32)hr);
            }
        } else {
            if (InterlockedIncrement(&g_LockOkEscSent) <= 64) {
                SendDiagEscape(dev->adapter->rt_adapter.handle, dev->hKmtDevice, dev->kt.pfnEscapeCb, 10, hAlloc, (UINT32)hr);
            }
        }
    }
    return hr;
}

static HRESULT APIENTRY WrapMakeResidentCb(HANDLE hDev, D3DDDI_MAKERESIDENT *pData)
{
    Device *dev = FindDevByKmt(hDev);
    HRESULT hr = (dev && dev->kt.pfnMakeResidentCb) ? dev->kt.pfnMakeResidentCb(hDev, pData) : E_FAIL;
    if (dev && dev->adapter) {
        SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2MakeResCb);
    }
    return hr;
}

static VOID APIENTRY ThunkCheckFormatSupport(D3D10DDI_HDEVICE hDevice, DXGI_FORMAT fmt, UINT *caps)
{
    FRONT_DEVICE(hDevice, )
    dev->hosted.pfnCheckFormatSupport(hDevice, fmt, caps);
    if (dev->adapter) {
        SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2CheckFmt);
        if (fmt == DXGI_FORMAT_B8G8R8A8_UNORM && caps) {
            SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info,
                           (*caps & D3D10_DDI_FORMAT_SUPPORT_RENDERTARGET) ? kS2BgRtOk : kS2BgRtZero);
            SendDiagEscape(dev->adapter->rt_adapter.handle, dev->hKmtDevice, dev->kt.pfnEscapeCb, 11, (UINT32)fmt, *caps);
        }
    }
}

static VOID APIENTRY ThunkOpenRes(D3D10DDI_HDEVICE hDevice, CONST D3D10DDIARG_OPENRESOURCE *args,
                                  D3D10DDI_HRESOURCE hRes, D3D10DDI_HRTRESOURCE hRTRes)
{
    FRONT_DEVICE(hDevice, )
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2OpenRes);
    dev->hosted.pfnOpenResource(hDevice, args, hRes, hRTRes);
}

static VOID APIENTRY ThunkDraw(D3D10DDI_HDEVICE hDevice, UINT vc, UINT sv)
{
    FRONT_DEVICE(hDevice, )
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2DrawOrClear);
    dev->hosted.pfnDraw(hDevice, vc, sv);
}

static VOID APIENTRY ThunkClearRtv(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRENDERTARGETVIEW v, FLOAT rgba[4])
{
    FRONT_DEVICE(hDevice, )
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2DrawOrClear);
    dev->hosted.pfnClearRenderTargetView(hDevice, v, rgba);
}

static VOID APIENTRY ThunkCreateRes(D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATERESOURCE *args,
                                    D3D10DDI_HRESOURCE hRes, D3D10DDI_HRTRESOURCE hRTRes)
{
    FRONT_DEVICE(hDevice, )
    if (dev->adapter) {
        SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2CreateRes);
        if (args && (args->pPrimaryDesc || (args->BindFlags & D3D10_DDI_BIND_PRESENT))) {
            SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2CreateResPrim);
        }
    }
    dev->hosted.pfnCreateResource(
        hDevice, reinterpret_cast<CONST D3D10DDIARG_CREATERESOURCE *>(args), hRes, hRTRes);
}

static SIZE_T APIENTRY ThunkCalcSrvSize(D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATESHADERRESOURCEVIEW *args)
{
    FRONT_DEVICE(hDevice, 0)
    D3D10DDIARG_CREATESHADERRESOURCEVIEW tr;
    if (!TranslateSrv(args, &tr)) return 0;
    return dev->hosted.pfnCalcPrivateShaderResourceViewSize(hDevice, &tr);
}

static VOID APIENTRY ThunkCreateSrv(D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATESHADERRESOURCEVIEW *args,
                                    D3D10DDI_HSHADERRESOURCEVIEW hView, D3D10DDI_HRTSHADERRESOURCEVIEW hRTView)
{
    FRONT_DEVICE(hDevice, )
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2CreateView);
    D3D10DDIARG_CREATESHADERRESOURCEVIEW tr;
    if (!TranslateSrv(args, &tr)) { CreateFailed(dev); return; }
    dev->hosted.pfnCreateShaderResourceView(hDevice, &tr, hView, hRTView);
}

static VOID APIENTRY ThunkCreateRtv(D3D10DDI_HDEVICE hDevice, CONST D3D10DDIARG_CREATERENDERTARGETVIEW *args,
                                    D3D10DDI_HRENDERTARGETVIEW hView, D3D10DDI_HRTRENDERTARGETVIEW hRTView)
{
    FRONT_DEVICE(hDevice, )
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2CreateView);
    dev->hosted.pfnCreateRenderTargetView(hDevice, args, hView, hRTView);
}

static SIZE_T APIENTRY ThunkCalcDsvSize(D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATEDEPTHSTENCILVIEW *args)
{
    FRONT_DEVICE(hDevice, 0)
    D3D10DDIARG_CREATEDEPTHSTENCILVIEW tr;
    if (!TranslateDsv(args, &tr)) return 0;
    return dev->hosted.pfnCalcPrivateDepthStencilViewSize(hDevice, &tr);
}

static VOID APIENTRY ThunkCreateDsv(D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATEDEPTHSTENCILVIEW *args,
                                    D3D10DDI_HDEPTHSTENCILVIEW hView, D3D10DDI_HRTDEPTHSTENCILVIEW hRTView)
{
    FRONT_DEVICE(hDevice, )
    D3D10DDIARG_CREATEDEPTHSTENCILVIEW tr;
    if (!TranslateDsv(args, &tr)) { CreateFailed(dev); return; }
    dev->hosted.pfnCreateDepthStencilView(hDevice, &tr, hView, hRTView);
}

static SIZE_T APIENTRY ThunkCalcBlendSize(D3D10DDI_HDEVICE hDevice, CONST D3D11_1_DDI_BLEND_DESC *desc)
{
    FRONT_DEVICE(hDevice, 0)
    D3D10_DDI_BLEND_DESC tr;
    TranslateBlend(desc, &tr);
    return dev->hosted.pfnCalcPrivateBlendStateSize(hDevice, &tr);
}

static VOID APIENTRY ThunkCreateBlend(D3D10DDI_HDEVICE hDevice, CONST D3D11_1_DDI_BLEND_DESC *desc,
                                      D3D10DDI_HBLENDSTATE hState, D3D10DDI_HRTBLENDSTATE hRTState)
{
    FRONT_DEVICE(hDevice, )
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2CreateState);
    D3D10_DDI_BLEND_DESC tr;
    TranslateBlend(desc, &tr);
    dev->hosted.pfnCreateBlendState(hDevice, &tr, hState, hRTState);
}

static SIZE_T APIENTRY ThunkCalcRastSize(D3D10DDI_HDEVICE hDevice, CONST D3D11_1_DDI_RASTERIZER_DESC *desc)
{
    FRONT_DEVICE(hDevice, 0)
    return dev->hosted.pfnCalcPrivateRasterizerStateSize(
        hDevice, reinterpret_cast<CONST D3D10_DDI_RASTERIZER_DESC *>(desc));
}

static VOID APIENTRY ThunkCreateRast(D3D10DDI_HDEVICE hDevice, CONST D3D11_1_DDI_RASTERIZER_DESC *desc,
                                     D3D10DDI_HRASTERIZERSTATE hState, D3D10DDI_HRTRASTERIZERSTATE hRTState)
{
    FRONT_DEVICE(hDevice, )
    dev->hosted.pfnCreateRasterizerState(
        hDevice, reinterpret_cast<CONST D3D10_DDI_RASTERIZER_DESC *>(desc), hState, hRTState);
}

static SIZE_T APIENTRY ThunkCalcShaderSize(D3D10DDI_HDEVICE hDevice, CONST UINT *code,
                                           CONST D3D11_1DDIARG_STAGE_IO_SIGNATURES *sigs)
{
    FRONT_DEVICE(hDevice, 0)
    SigBuffer sb;
    return dev->hosted.pfnCalcPrivateShaderSize(hDevice, code, TranslateSig(sigs, &sb));
}

#define FRONT_SHADER(Name)                                                                    \
static VOID APIENTRY ThunkCreate##Name(D3D10DDI_HDEVICE hDevice, CONST UINT *code,            \
                                       D3D10DDI_HSHADER hSh, D3D10DDI_HRTSHADER hRTSh,        \
                                       CONST D3D11_1DDIARG_STAGE_IO_SIGNATURES *sigs)         \
{                                                                                             \
    FRONT_DEVICE(hDevice, )                                                                   \
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2CreateShader); \
    SigBuffer sb;                                                                             \
    dev->hosted.pfnCreate##Name(hDevice, code, hSh, hRTSh, TranslateSig(sigs, &sb));          \
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2ShaderDone); \
}
FRONT_SHADER(VertexShader)
FRONT_SHADER(GeometryShader)
FRONT_SHADER(PixelShader)
#undef FRONT_SHADER

static SIZE_T APIENTRY ThunkCalcGsSoSize(D3D10DDI_HDEVICE hDevice,
                                         CONST D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *args,
                                         CONST D3D11_1DDIARG_STAGE_IO_SIGNATURES *sigs)
{
    FRONT_DEVICE(hDevice, 0)
    SoBuffer so;
    SigBuffer sb;
    if (!TranslateSo(args, &so)) return 0;
    return dev->hosted.pfnCalcPrivateGeometryShaderWithStreamOutput(hDevice, &so.arg, TranslateSig(sigs, &sb));
}

static VOID APIENTRY ThunkCreateGsSo(D3D10DDI_HDEVICE hDevice,
                                     CONST D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *args,
                                     D3D10DDI_HSHADER hSh, D3D10DDI_HRTSHADER hRTSh,
                                     CONST D3D11_1DDIARG_STAGE_IO_SIGNATURES *sigs)
{
    FRONT_DEVICE(hDevice, )
    SoBuffer so;
    SigBuffer sb;
    if (!TranslateSo(args, &so)) { CreateFailed(dev); return; }
    dev->hosted.pfnCreateGeometryShaderWithStreamOutput(hDevice, &so.arg, hSh, hRTSh, TranslateSig(sigs, &sb));
}

static VOID APIENTRY ThunkDestroyDevice(D3D10DDI_HDEVICE hDevice)
{
    FRONT_DEVICE(hDevice, )
    if (dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2DestroyDev);
    PFND3D10DDI_DESTROYDEVICE hosted = dev->hosted.pfnDestroyDevice;
    RetireDevice(dev);
    hosted(hDevice);
}

static VOID APIENTRY BodyDiscard(D3D10DDI_HDEVICE, D3D11DDI_HANDLETYPE, VOID *, CONST D3D10_DDI_RECT *, UINT) {}
static VOID APIENTRY BodyAssignDebugBinary(D3D10DDI_HDEVICE, D3D10DDI_HSHADER, UINT, CONST VOID *) {}
static VOID APIENTRY BodyCheckDeferredSizes(D3D10DDI_HDEVICE, UINT *sizes, D3D11DDI_HANDLESIZE *)
{
    if (sizes) *sizes = 0;
}

static VOID APIENTRY BodyClearView(D3D10DDI_HDEVICE hDevice, D3D11DDI_HANDLETYPE viewType, VOID *hView,
                                   CONST FLOAT color[4], CONST D3D10_DDI_RECT *rects, UINT numRects)
{
    FRONT_DEVICE(hDevice, )
    if (numRects) {
        if (g_HostedClearView) {
            g_HostedClearView(hDevice, (UINT)viewType, hView, color, rects, numRects);
        }
        return;
    }
    if (viewType == D3D10DDI_HT_RENDERTARGETVIEW) {
        D3D10DDI_HRENDERTARGETVIEW v = { hView };
        FLOAT rgba[4] = { color[0], color[1], color[2], color[3] };
        dev->hosted.pfnClearRenderTargetView(hDevice, v, rgba);
    } else if (viewType == D3D10DDI_HT_DEPTHSTENCILVIEW) {
        D3D10DDI_HDEPTHSTENCILVIEW v = { hView };
        dev->hosted.pfnClearDepthStencilView(hDevice, v, D3D10_DDI_CLEAR_DEPTH, color[0], 0);
    }
}

static VOID APIENTRY BodyCheckDirectFlipSupport(D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE,
                                                D3D10DDI_HRESOURCE, UINT, BOOL *supported)
{
    if (supported) *supported = FALSE;
}

// ============================================================================
// 10_0-Unreachable Refusals (Never Called at FL 10_0 / THREADING 0)
// ============================================================================

#define REF_VOID(Name, Params)   static VOID APIENTRY Ref##Name Params {}
#define REF_SIZE(Name, Params)   static SIZE_T APIENTRY Ref##Name Params { return 0; }
#define REF_HR(Name, Params)     static HRESULT APIENTRY Ref##Name Params { return E_NOTIMPL; }
#define REF_CREATE(Name, Params) static VOID APIENTRY Ref##Name Params { FRONT_DEVICE(hDevice, ) CreateFailed(dev); }

REF_VOID(DrawIndexedInstancedIndirect, (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, UINT))
REF_VOID(DrawInstancedIndirect,        (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, UINT))

#define REF_STAGE(S)                                                                               \
    REF_VOID(S##SetSrv, (D3D10DDI_HDEVICE, UINT, UINT, CONST D3D10DDI_HSHADERRESOURCEVIEW *))      \
    REF_VOID(S##SetSh,  (D3D10DDI_HDEVICE, D3D10DDI_HSHADER))                                      \
    REF_VOID(S##SetSmp, (D3D10DDI_HDEVICE, UINT, UINT, CONST D3D10DDI_HSAMPLER *))                 \
    REF_VOID(S##SetCb,  (D3D10DDI_HDEVICE, UINT, UINT, CONST D3D10DDI_HRESOURCE *, CONST UINT *, CONST UINT *))
REF_STAGE(Hs)
REF_STAGE(Ds)
REF_STAGE(Cs)
#undef REF_STAGE

REF_CREATE(CreateHullShader,   (D3D10DDI_HDEVICE hDevice, CONST UINT *, D3D10DDI_HSHADER, D3D10DDI_HRTSHADER, CONST D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES *))
REF_CREATE(CreateDomainShader, (D3D10DDI_HDEVICE hDevice, CONST UINT *, D3D10DDI_HSHADER, D3D10DDI_HRTSHADER, CONST D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES *))
REF_SIZE(CalcTessShaderSize,   (D3D10DDI_HDEVICE, CONST UINT *, CONST D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES *))
REF_CREATE(CreateComputeShader,(D3D10DDI_HDEVICE hDevice, CONST UINT *, D3D10DDI_HSHADER, D3D10DDI_HRTSHADER))

REF_VOID(CmdListExec,          (D3D10DDI_HDEVICE, D3D11DDI_HCOMMANDLIST))
REF_SIZE(CalcDefHandleSize,    (D3D10DDI_HDEVICE, D3D11DDI_HANDLETYPE, VOID *))
REF_SIZE(CalcDefCtxSize,       (D3D10DDI_HDEVICE, CONST D3D11DDIARG_CALCPRIVATEDEFERREDCONTEXTSIZE *))
REF_CREATE(CreateDefCtx,       (D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATEDEFERREDCONTEXT *))
REF_VOID(AbandonCmdList,       (D3D10DDI_HDEVICE))
REF_SIZE(CalcCmdListSize,      (D3D10DDI_HDEVICE, CONST D3D11DDIARG_CREATECOMMANDLIST *))
REF_CREATE(CreateCmdList,      (D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATECOMMANDLIST *, D3D11DDI_HCOMMANDLIST, D3D11DDI_HRTCOMMANDLIST))
REF_VOID(DestroyCmdList,       (D3D10DDI_HDEVICE, D3D11DDI_HCOMMANDLIST))
REF_VOID(RecycleCmdList,       (D3D10DDI_HDEVICE, D3D11DDI_HCOMMANDLIST))
REF_HR(RecycleCreateCmdList,   (D3D10DDI_HDEVICE, CONST D3D11DDIARG_CREATECOMMANDLIST *, D3D11DDI_HCOMMANDLIST, D3D11DDI_HRTCOMMANDLIST))
REF_HR(RecycleCreateDefCtx,    (D3D10DDI_HDEVICE, CONST D3D11DDIARG_CREATEDEFERREDCONTEXT *))
REF_VOID(RecycleDestroyCmdList,(D3D10DDI_HDEVICE, D3D11DDI_HCOMMANDLIST))

#define SET_SH_IFACES(S)                                                                                \
static VOID APIENTRY Thunk##S##SetShaderWithIfaces(D3D10DDI_HDEVICE hDevice, D3D10DDI_HSHADER hSh,      \
                                                   UINT numIfaces, CONST UINT *, CONST D3D11DDIARG_POINTERDATA *) \
{                                                                                                       \
    FRONT_DEVICE(hDevice, )                                                                             \
    if (!numIfaces) dev->hosted.pfn##S##SetShader(hDevice, hSh);                                        \
}
SET_SH_IFACES(Ps)
SET_SH_IFACES(Vs)
SET_SH_IFACES(Gs)
#undef SET_SH_IFACES

REF_VOID(HsSetShIfaces, (D3D10DDI_HDEVICE, D3D10DDI_HSHADER, UINT, CONST UINT *, CONST D3D11DDIARG_POINTERDATA *))
REF_VOID(DsSetShIfaces, (D3D10DDI_HDEVICE, D3D10DDI_HSHADER, UINT, CONST UINT *, CONST D3D11DDIARG_POINTERDATA *))
REF_VOID(CsSetShIfaces, (D3D10DDI_HDEVICE, D3D10DDI_HSHADER, UINT, CONST UINT *, CONST D3D11DDIARG_POINTERDATA *))

REF_SIZE(CalcUavSize,   (D3D10DDI_HDEVICE, CONST D3D11DDIARG_CREATEUNORDEREDACCESSVIEW *))
REF_CREATE(CreateUav,   (D3D10DDI_HDEVICE hDevice, CONST D3D11DDIARG_CREATEUNORDEREDACCESSVIEW *, D3D11DDI_HUNORDEREDACCESSVIEW, D3D11DDI_HRTUNORDEREDACCESSVIEW))
REF_VOID(DestroyUav,    (D3D10DDI_HDEVICE, D3D11DDI_HUNORDEREDACCESSVIEW))
REF_VOID(ClearUavUint,  (D3D10DDI_HDEVICE, D3D11DDI_HUNORDEREDACCESSVIEW, CONST UINT[4]))
REF_VOID(ClearUavFloat, (D3D10DDI_HDEVICE, D3D11DDI_HUNORDEREDACCESSVIEW, CONST FLOAT[4]))
REF_VOID(CsSetUavs,     (D3D10DDI_HDEVICE, UINT, UINT, CONST D3D11DDI_HUNORDEREDACCESSVIEW *, CONST UINT *))
REF_VOID(Dispatch,      (D3D10DDI_HDEVICE, UINT, UINT, UINT))
REF_VOID(DispatchInd,   (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, UINT))
REF_VOID(SetResMinLod,  (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, FLOAT))
REF_VOID(CopyStructCnt, (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, UINT, D3D11DDI_HUNORDEREDACCESSVIEW))

REF_VOID(UpdateTileMappings,  (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, UINT, CONST D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *, CONST D3DWDDM1_3DDI_TILE_REGION_SIZE *, D3D10DDI_HRESOURCE, UINT, CONST UINT *, CONST UINT *, CONST UINT *, UINT))
REF_VOID(CopyTileMappings,    (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, CONST D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *, D3D10DDI_HRESOURCE, CONST D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *, CONST D3DWDDM1_3DDI_TILE_REGION_SIZE *, UINT))
REF_VOID(CopyTiles,           (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, CONST D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *, CONST D3DWDDM1_3DDI_TILE_REGION_SIZE *, D3D10DDI_HRESOURCE, UINT64, UINT))
REF_VOID(UpdateTiles,         (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, CONST D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *, CONST D3DWDDM1_3DDI_TILE_REGION_SIZE *, CONST VOID *, UINT))
REF_VOID(TiledResourceBarrier,(D3D10DDI_HDEVICE, D3D11DDI_HANDLETYPE, VOID *, D3D11DDI_HANDLETYPE, VOID *))
REF_VOID(ResizeTilePool,      (D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, UINT64))
static VOID APIENTRY RefGetMipPacking(D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, UINT *a, UINT *b)
{
    if (a) *a = 0;
    if (b) *b = 0;
}
REF_VOID(SetMarker,     (D3D10DDI_HDEVICE))
REF_VOID(SetMarkerMode, (D3D10DDI_HDEVICE, D3DWDDM1_3DDI_MARKER_TYPE, UINT))

#undef REF_VOID
#undef REF_SIZE
#undef REF_HR
#undef REF_CREATE

// ============================================================================
// Device DDI Table Fillers (All 155 / 164 Slots Populated)
// ============================================================================

static void FillDeviceFuncs(D3D11_1DDI_DEVICEFUNCS *out, const D3D10DDI_DEVICEFUNCS &h)
{
    if (!out) return;
    ZeroMemory(out, sizeof(*out));
    out->pfnDefaultConstantBufferUpdateSubresourceUP = ThunkDefaultCbUpdate;
    out->pfnVsSetConstantBuffers = ThunkVsSetCB;
    out->pfnPsSetShaderResources = h.pfnPsSetShaderResources;
    out->pfnPsSetShader = h.pfnPsSetShader;
    out->pfnPsSetSamplers = h.pfnPsSetSamplers;
    out->pfnVsSetShader = h.pfnVsSetShader;
    out->pfnDrawIndexed = h.pfnDrawIndexed;
    out->pfnDraw = ThunkDraw;
    out->pfnDynamicIABufferMapNoOverwrite = h.pfnDynamicIABufferMapNoOverwrite;
    out->pfnDynamicIABufferUnmap = h.pfnDynamicIABufferUnmap;
    out->pfnDynamicConstantBufferMapDiscard = h.pfnDynamicConstantBufferMapDiscard;
    out->pfnDynamicIABufferMapDiscard = h.pfnDynamicIABufferMapDiscard;
    out->pfnDynamicConstantBufferUnmap = h.pfnDynamicConstantBufferUnmap;
    out->pfnPsSetConstantBuffers = ThunkPsSetCB;
    out->pfnIaSetInputLayout = h.pfnIaSetInputLayout;
    out->pfnIaSetVertexBuffers = h.pfnIaSetVertexBuffers;
    out->pfnIaSetIndexBuffer = h.pfnIaSetIndexBuffer;
    out->pfnDrawIndexedInstanced = h.pfnDrawIndexedInstanced;
    out->pfnDrawInstanced = h.pfnDrawInstanced;
    out->pfnDynamicResourceMapDiscard = h.pfnDynamicResourceMapDiscard;
    out->pfnDynamicResourceUnmap = h.pfnDynamicResourceUnmap;
    out->pfnGsSetConstantBuffers = ThunkGsSetCB;
    out->pfnGsSetShader = h.pfnGsSetShader;
    out->pfnIaSetTopology = h.pfnIaSetTopology;
    out->pfnStagingResourceMap = h.pfnStagingResourceMap;
    out->pfnStagingResourceUnmap = h.pfnStagingResourceUnmap;
    out->pfnVsSetShaderResources = h.pfnVsSetShaderResources;
    out->pfnVsSetSamplers = h.pfnVsSetSamplers;
    out->pfnGsSetShaderResources = h.pfnGsSetShaderResources;
    out->pfnGsSetSamplers = h.pfnGsSetSamplers;
    out->pfnSetRenderTargets = ThunkSetRenderTargets;
    out->pfnShaderResourceViewReadAfterWriteHazard = h.pfnShaderResourceViewReadAfterWriteHazard;
    out->pfnResourceReadAfterWriteHazard = h.pfnResourceReadAfterWriteHazard;
    out->pfnSetBlendState = h.pfnSetBlendState;
    out->pfnSetDepthStencilState = h.pfnSetDepthStencilState;
    out->pfnSetRasterizerState = h.pfnSetRasterizerState;
    out->pfnQueryEnd = h.pfnQueryEnd;
    out->pfnQueryBegin = h.pfnQueryBegin;
    out->pfnResourceCopyRegion = ThunkCopyRegion;
    out->pfnResourceUpdateSubresourceUP = ThunkUpdateSubresourceUP;
    out->pfnSoSetTargets = h.pfnSoSetTargets;
    out->pfnDrawAuto = h.pfnDrawAuto;
    out->pfnSetViewports = h.pfnSetViewports;
    out->pfnSetScissorRects = h.pfnSetScissorRects;
    out->pfnClearRenderTargetView = ThunkClearRtv;
    out->pfnClearDepthStencilView = h.pfnClearDepthStencilView;
    out->pfnSetPredication = h.pfnSetPredication;
    out->pfnQueryGetData = h.pfnQueryGetData;
    out->pfnFlush = ThunkFlush;
    out->pfnGenMips = h.pfnGenMips;
    out->pfnResourceCopy = h.pfnResourceCopy;
    out->pfnResourceResolveSubresource = h.pfnResourceResolveSubresource;
    out->pfnResourceMap = h.pfnResourceMap;
    out->pfnResourceUnmap = h.pfnResourceUnmap;
    out->pfnResourceIsStagingBusy = h.pfnResourceIsStagingBusy;
    out->pfnRelocateDeviceFuncs = ThunkRelocate;
    out->pfnCalcPrivateResourceSize = ThunkCalcResSize;
    out->pfnCalcPrivateOpenedResourceSize = h.pfnCalcPrivateOpenedResourceSize;
    out->pfnCreateResource = ThunkCreateRes;
    out->pfnOpenResource = ThunkOpenRes;
    out->pfnDestroyResource = h.pfnDestroyResource;
    out->pfnCalcPrivateShaderResourceViewSize = ThunkCalcSrvSize;
    out->pfnCreateShaderResourceView = ThunkCreateSrv;
    out->pfnDestroyShaderResourceView = h.pfnDestroyShaderResourceView;
    out->pfnCalcPrivateRenderTargetViewSize = h.pfnCalcPrivateRenderTargetViewSize;
    out->pfnCreateRenderTargetView = ThunkCreateRtv;
    out->pfnDestroyRenderTargetView = h.pfnDestroyRenderTargetView;
    out->pfnCalcPrivateDepthStencilViewSize = ThunkCalcDsvSize;
    out->pfnCreateDepthStencilView = ThunkCreateDsv;
    out->pfnDestroyDepthStencilView = h.pfnDestroyDepthStencilView;
    out->pfnCalcPrivateElementLayoutSize = h.pfnCalcPrivateElementLayoutSize;
    out->pfnCreateElementLayout = h.pfnCreateElementLayout;
    out->pfnDestroyElementLayout = h.pfnDestroyElementLayout;
    out->pfnCalcPrivateBlendStateSize = ThunkCalcBlendSize;
    out->pfnCreateBlendState = ThunkCreateBlend;
    out->pfnDestroyBlendState = h.pfnDestroyBlendState;
    out->pfnCalcPrivateDepthStencilStateSize = h.pfnCalcPrivateDepthStencilStateSize;
    out->pfnCreateDepthStencilState = h.pfnCreateDepthStencilState;
    out->pfnDestroyDepthStencilState = h.pfnDestroyDepthStencilState;
    out->pfnCalcPrivateRasterizerStateSize = ThunkCalcRastSize;
    out->pfnCreateRasterizerState = ThunkCreateRast;
    out->pfnDestroyRasterizerState = h.pfnDestroyRasterizerState;
    out->pfnCalcPrivateShaderSize = ThunkCalcShaderSize;
    out->pfnCreateVertexShader = ThunkCreateVertexShader;
    out->pfnCreateGeometryShader = ThunkCreateGeometryShader;
    out->pfnCreatePixelShader = ThunkCreatePixelShader;
    out->pfnCalcPrivateGeometryShaderWithStreamOutput = ThunkCalcGsSoSize;
    out->pfnCreateGeometryShaderWithStreamOutput = ThunkCreateGsSo;
    out->pfnDestroyShader = h.pfnDestroyShader;
    out->pfnCalcPrivateSamplerSize = h.pfnCalcPrivateSamplerSize;
    out->pfnCreateSampler = h.pfnCreateSampler;
    out->pfnDestroySampler = h.pfnDestroySampler;
    out->pfnCalcPrivateQuerySize = h.pfnCalcPrivateQuerySize;
    out->pfnCreateQuery = h.pfnCreateQuery;
    out->pfnDestroyQuery = h.pfnDestroyQuery;
    out->pfnCheckFormatSupport = ThunkCheckFormatSupport;
    out->pfnCheckMultisampleQualityLevels = h.pfnCheckMultisampleQualityLevels;
    out->pfnCheckCounterInfo = h.pfnCheckCounterInfo;
    out->pfnCheckCounter = h.pfnCheckCounter;
    out->pfnDestroyDevice = ThunkDestroyDevice;
    out->pfnSetTextFilterSize = h.pfnSetTextFilterSize;
    out->pfnResourceConvert = h.pfnResourceCopy;
    out->pfnResourceConvertRegion = ThunkCopyRegion;
    out->pfnDrawIndexedInstancedIndirect = RefDrawIndexedInstancedIndirect;
    out->pfnDrawInstancedIndirect = RefDrawInstancedIndirect;
    out->pfnCommandListExecute = RefCmdListExec;
    out->pfnHsSetShaderResources = RefHsSetSrv;
    out->pfnHsSetShader = RefHsSetSh;
    out->pfnHsSetSamplers = RefHsSetSmp;
    out->pfnHsSetConstantBuffers = RefHsSetCb;
    out->pfnDsSetShaderResources = RefDsSetSrv;
    out->pfnDsSetShader = RefDsSetSh;
    out->pfnDsSetSamplers = RefDsSetSmp;
    out->pfnDsSetConstantBuffers = RefDsSetCb;
    out->pfnCreateHullShader = RefCreateHullShader;
    out->pfnCreateDomainShader = RefCreateDomainShader;
    out->pfnCheckDeferredContextHandleSizes = BodyCheckDeferredSizes;
    out->pfnCalcDeferredContextHandleSize = RefCalcDefHandleSize;
    out->pfnCalcPrivateDeferredContextSize = RefCalcDefCtxSize;
    out->pfnCreateDeferredContext = RefCreateDefCtx;
    out->pfnAbandonCommandList = RefAbandonCmdList;
    out->pfnCalcPrivateCommandListSize = RefCalcCmdListSize;
    out->pfnCreateCommandList = RefCreateCmdList;
    out->pfnDestroyCommandList = RefDestroyCmdList;
    out->pfnCalcPrivateTessellationShaderSize = RefCalcTessShaderSize;
    out->pfnPsSetShaderWithIfaces = ThunkPsSetShaderWithIfaces;
    out->pfnVsSetShaderWithIfaces = ThunkVsSetShaderWithIfaces;
    out->pfnGsSetShaderWithIfaces = ThunkGsSetShaderWithIfaces;
    out->pfnHsSetShaderWithIfaces = RefHsSetShIfaces;
    out->pfnDsSetShaderWithIfaces = RefDsSetShIfaces;
    out->pfnCsSetShaderWithIfaces = RefCsSetShIfaces;
    out->pfnCreateComputeShader = RefCreateComputeShader;
    out->pfnCsSetShader = RefCsSetSh;
    out->pfnCsSetShaderResources = RefCsSetSrv;
    out->pfnCsSetSamplers = RefCsSetSmp;
    out->pfnCsSetConstantBuffers = RefCsSetCb;
    out->pfnCalcPrivateUnorderedAccessViewSize = RefCalcUavSize;
    out->pfnCreateUnorderedAccessView = RefCreateUav;
    out->pfnDestroyUnorderedAccessView = RefDestroyUav;
    out->pfnClearUnorderedAccessViewUint = RefClearUavUint;
    out->pfnClearUnorderedAccessViewFloat = RefClearUavFloat;
    out->pfnCsSetUnorderedAccessViews = RefCsSetUavs;
    out->pfnDispatch = RefDispatch;
    out->pfnDispatchIndirect = RefDispatchInd;
    out->pfnSetResourceMinLOD = RefSetResMinLod;
    out->pfnCopyStructureCount = RefCopyStructCnt;
    out->pfnRecycleCommandList = RefRecycleCmdList;
    out->pfnRecycleCreateCommandList = RefRecycleCreateCmdList;
    out->pfnRecycleCreateDeferredContext = RefRecycleCreateDefCtx;
    out->pfnRecycleDestroyCommandList = RefRecycleDestroyCmdList;
    out->pfnDiscard = BodyDiscard;
    out->pfnAssignDebugBinary = BodyAssignDebugBinary;
    out->pfnDynamicConstantBufferMapNoOverwrite = h.pfnResourceMap;
    out->pfnCheckDirectFlipSupport = BodyCheckDirectFlipSupport;
    out->pfnClearView = BodyClearView;
}

static void FillDeviceFuncs13(D3DWDDM1_3DDI_DEVICEFUNCS *out, const D3D10DDI_DEVICEFUNCS &h)
{
    if (!out) return;
    ZeroMemory(out, sizeof(*out));
    D3D11_1DDI_DEVICEFUNCS head;
    FillDeviceFuncs(&head, h);
    memcpy(out, &head, sizeof(head));
    out->pfnRelocateDeviceFuncs           = ThunkRelocate13;
    out->pfnCheckMultisampleQualityLevels = ThunkCheckMsaa13;
    out->pfnUpdateTileMappings            = RefUpdateTileMappings;
    out->pfnCopyTileMappings              = RefCopyTileMappings;
    out->pfnCopyTiles                     = RefCopyTiles;
    out->pfnUpdateTiles                   = RefUpdateTiles;
    out->pfnTiledResourceBarrier          = RefTiledResourceBarrier;
    out->pfnGetMipPacking                 = RefGetMipPacking;
    out->pfnResizeTilePool                = RefResizeTilePool;
    out->pfnSetMarker                     = RefSetMarker;
    out->pfnSetMarkerMode                 = RefSetMarkerMode;
}

// ============================================================================
// DXGI 1.2 / 1.3 Base Function Tables (BD-198 Compliant MPO-Inert + Present1)
// ============================================================================

static HRESULT APIENTRY DxgiPresentWrap(DXGI_DDI_ARG_PRESENT *args)
{
    if (!args || !g_HostedPresent) return E_INVALIDARG;
    NotePresent(args->hDevice, 1);
    return g_HostedPresent(args);
}

static HRESULT APIENTRY DxgiResolveSharedResource(DXGI_DDI_ARG_RESOLVESHAREDRESOURCE *)
{
    return S_OK;
}

static HRESULT APIENTRY DxgiBlt1(DXGI_DDI_ARG_BLT1 *args)
{
    if (!args) return E_INVALIDARG;
    if (!g_HostedBlt) return E_NOTIMPL;
    NotePresent(args->hDevice, 2);
    DXGI_DDI_ARG_BLT blt;
    blt.hDevice        = args->hDevice;
    blt.hDstResource   = args->hDstResource;
    blt.DstSubresource = args->DstSubresource;
    blt.DstLeft        = args->DstLeft;
    blt.DstTop         = args->DstTop;
    blt.DstRight       = args->DstRight;
    blt.DstBottom      = args->DstBottom;
    blt.hSrcResource   = args->hSrcResource;
    blt.SrcSubresource = args->SrcSubresource;
    blt.Flags          = args->Flags;
    blt.Rotate         = args->Rotate;
    return g_HostedBlt(&blt);
}

static HRESULT APIENTRY DxgiOfferResources(DXGI_DDI_ARG_OFFERRESOURCES *) { return S_OK; }

static HRESULT APIENTRY DxgiReclaimResources(DXGI_DDI_ARG_RECLAIMRESOURCES *args)
{
    if (!args) return E_INVALIDARG;
    if (args->pDiscarded) {
        for (UINT i = 0; i < args->Resources; ++i) args->pDiscarded[i] = FALSE;
    }
    return S_OK;
}

// BD-198: Win11 d3d11.dll treats ANY non-S_OK from MPO caps as DriverInternalError!
static HRESULT APIENTRY DxgiSetDisplayModeWrap(DXGI_DDI_ARG_SETDISPLAYMODE *args)
{
    if (!args) return E_INVALIDARG;
    D3D10DDI_HDEVICE dh = { (void *)args->hDevice };
    Device *dev = DeviceOf(dh);
    if (dev && dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2SetDispMode);
    return (dev && dev->hosted_dxgi.pfnSetDisplayMode) ? dev->hosted_dxgi.pfnSetDisplayMode(args) : E_NOTIMPL;
}

static HRESULT APIENTRY DxgiGetMpoCaps(DXGI_DDI_ARG_GETMULTIPLANEOVERLAYCAPS *args)
{
    if (!args) return E_INVALIDARG;
    D3D10DDI_HDEVICE dh = { (void *)args->hDevice };
    Device *dev = DeviceOf(dh);
    if (dev && dev->adapter) SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2MpoCaps);
    ZeroMemory(&args->MultiplaneOverlayCaps, sizeof(args->MultiplaneOverlayCaps));
    args->MultiplaneOverlayCaps.MaxPlanes           = 1;
    args->MultiplaneOverlayCaps.NumCapabilityGroups = 0;
    return S_OK;
}

static HRESULT APIENTRY DxgiGetMpoFilterRange(void *) { return S_OK; }

static HRESULT APIENTRY DxgiCheckMpoSupport(DXGI_DDI_ARG_CHECKMULTIPLANEOVERLAYSUPPORT *args)
{
    if (!args) return E_INVALIDARG;
    args->Supported = FALSE;
    return S_OK;
}

static HRESULT APIENTRY DxgiPresentMpo(DXGI_DDI_ARG_PRESENTMULTIPLANEOVERLAY *args)
{
    if (!args) return E_INVALIDARG;
    if (!g_HostedMpo) return DXGI_ERROR_UNSUPPORTED;
    NotePresent(args->hDevice, 3);
    return g_HostedMpo(args);
}

static HRESULT APIENTRY DxgiGetMpoGroupCaps(DXGI_DDI_ARG_GETMULTIPLANEOVERLAYGROUPCAPS *args)
{
    if (!args) return E_INVALIDARG;
    ZeroMemory(&args->MultiplaneOverlayGroupCaps, sizeof(args->MultiplaneOverlayGroupCaps));
    return S_OK;
}

static HRESULT APIENTRY DxgiReserved(void *) { return DXGI_ERROR_UNSUPPORTED; }

static HRESULT APIENTRY DxgiPresent1(DXGI_DDI_ARG_PRESENT1 *args)
{
    if (!args) return E_INVALIDARG;
    if (!g_HostedPresent) return E_NOTIMPL;
    if (!args->SurfacesToPresent || !args->phSurfacesToPresent) return E_INVALIDARG;
    NotePresent(args->hDevice, 4);
    const DXGI_DDI_ARG_PRESENTSURFACE &last = args->phSurfacesToPresent[args->SurfacesToPresent - 1];
    DXGI_DDI_ARG_PRESENT p;
    ZeroMemory(&p, sizeof(p));
    p.hDevice             = args->hDevice;
    p.hSurfaceToPresent   = last.hSurface;
    p.SrcSubResourceIndex = last.SubResourceIndex;
    p.hDstResource        = args->hDstResource;
    p.DstSubResourceIndex = args->DstSubResourceIndex;
    p.pDXGIContext        = args->pDXGIContext;
    p.Flags               = args->Flags;
    p.FlipInterval        = args->FlipInterval;
    return g_HostedPresent(&p);
}

static HRESULT APIENTRY DxgiCheckPresentDuration(DXGI_DDI_ARG_CHECKPRESENTDURATIONSUPPORT *args)
{
    if (!args) return E_INVALIDARG;
    args->ClosestSmallerDuration = 0;
    args->ClosestLargerDuration  = 0;
    return S_OK;
}

static void FillDxgiFuncs(DXGI1_2_DDI_BASE_FUNCTIONS *out, const DXGI_DDI_BASE_FUNCTIONS &h)
{
    if (!out) return;
    g_HostedBlt     = h.pfnBlt;
    g_HostedPresent = h.pfnPresent;
    out->pfnPresent                          = DxgiPresentWrap;
    out->pfnGetGammaCaps                     = h.pfnGetGammaCaps;
    out->pfnSetDisplayMode                   = DxgiSetDisplayModeWrap;
    out->pfnSetResourcePriority              = h.pfnSetResourcePriority;
    out->pfnQueryResourceResidency           = h.pfnQueryResourceResidency;
    out->pfnRotateResourceIdentities         = h.pfnRotateResourceIdentities;
    out->pfnBlt                              = h.pfnBlt;
    if (!out->pfnResolveSharedResource) out->pfnResolveSharedResource = DxgiResolveSharedResource;
    out->pfnBlt1                             = DxgiBlt1;
    out->pfnOfferResources                   = DxgiOfferResources;
    out->pfnReclaimResources                 = DxgiReclaimResources;
    out->pfnGetMultiplaneOverlayCaps         = DxgiGetMpoCaps;
    out->pfnGetMultiplaneOverlayFilterRange  = DxgiGetMpoFilterRange;
    out->pfnCheckMultiplaneOverlaySupport    = DxgiCheckMpoSupport;
    out->pfnPresentMultiplaneOverlay         = DxgiPresentMpo;
}

static void FillDxgiFuncs13(DXGI1_3_DDI_BASE_FUNCTIONS *out, const DXGI_DDI_BASE_FUNCTIONS &h)
{
    if (!out) return;
    DXGI1_2_DDI_BASE_FUNCTIONS head;
    memcpy(&head, out, sizeof(head));
    FillDxgiFuncs(&head, h);
    memcpy(out, &head, sizeof(head));
    out->pfnGetMultiplaneOverlayCaps         = DxgiGetMpoCaps;
    out->pfnGetMultiplaneOverlayGroupCaps    = DxgiGetMpoGroupCaps;
    out->pfnReserved1                        = DxgiReserved;
    out->pfnPresentMultiplaneOverlay         = DxgiPresentMpo;
    out->pfnReserved2                        = DxgiReserved;
    out->pfnPresent1                         = DxgiPresent1;
    out->pfnCheckPresentDurationSupport      = DxgiCheckPresentDuration;
}

// ============================================================================
// Adapter DDI Entries (GetSupportedVersions, GetCaps, CalcPrivateDeviceSize, CreateDevice)
// ============================================================================

static bool IsFrontInterface(UINT iface)
{
    return iface == D3D11_1_DDI_INTERFACE_VERSION ||
           iface == D3DWDDM1_3_DDI_INTERFACE_VERSION;
}

static SIZE_T FrontOffset(SIZE_T hostedSize)
{
    const SIZE_T align = sizeof(void *) * 2;
    return (hostedSize + align - 1) & ~(align - 1);
}

static HRESULT APIENTRY AdapterGetSupportedVersions(D3D10DDI_HADAPTER hAdapter, UINT32 *entries, UINT64 *versions)
{
    Adapter *a = AdapterOf(hAdapter);
    if (!a || !entries) return E_INVALIDARG;

    UINT32 hostedCount = 0;
    HRESULT hr = a->hosted.pfnGetSupportedVersions(hAdapter, &hostedCount, nullptr);
    if (FAILED(hr)) return hr;

    const UINT32 total = hostedCount + 1u; // + D3D11_1_DDI_SUPPORTED (proven Win11 DWM default)
    if (!versions) {
        *entries = total;
        return S_OK;
    }
    if (*entries < total) return E_OUTOFMEMORY;

    UINT32 written = *entries;
    hr = a->hosted.pfnGetSupportedVersions(hAdapter, &written, versions);
    if (FAILED(hr)) return hr;
    if (written != hostedCount || written + 1u > total) return E_UNEXPECTED;

    versions[written] = D3D11_1_DDI_SUPPORTED;
    *entries = total;

    SendDiagStage(a->rt_adapter, a->query_adapter_info, kStageGetVersions);
    return S_OK;
}

template <typename T>
static HRESULT WriteCaps(const D3D10_2DDIARG_GETCAPS *args, const T &val)
{
    if (!args->pData || args->DataSize != sizeof(T)) return E_INVALIDARG;
    memcpy(args->pData, &val, sizeof(T));
    return S_OK;
}

static HRESULT APIENTRY AdapterGetCaps(D3D10DDI_HADAPTER hAdapter, const D3D10_2DDIARG_GETCAPS *args)
{
    Adapter *a = AdapterOf(hAdapter);
    if (!a || !args) return E_INVALIDARG;

    switch (args->Type) {
    case D3D11DDICAPS_THREADING: {
        D3D11DDI_THREADING_CAPS c = { 0 };
        return WriteCaps(args, c);
    }
    case D3D11DDICAPS_SHADER: {
        D3D11DDI_SHADER_CAPS c = { 0 };
        return WriteCaps(args, c);
    }
    case D3D11DDICAPS_3DPIPELINESUPPORT: {
        D3D11DDI_3DPIPELINESUPPORT_CAPS c;
        c.Caps = D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_10_0);
        SendDiagStage(a->rt_adapter, a->query_adapter_info, kStageGetCaps3D);
        return WriteCaps(args, c);
    }
    case D3D11_1DDICAPS_D3D11_OPTIONS: {
        D3D11_1DDI_D3D11_OPTIONS_DATA c = { FALSE, FALSE };
        return WriteCaps(args, c);
    }
    case D3D11_1DDICAPS_ARCHITECTURE_INFO: {
        D3D11_1DDI_ARCHITECTURE_INFO_DATA c = { FALSE };
        return WriteCaps(args, c);
    }
    case D3D11_1DDICAPS_SHADER_MIN_PRECISION_SUPPORT: {
        D3D11_DDI_SHADER_MIN_PRECISION_SUPPORT_DATA c = { 0, 0 };
        return WriteCaps(args, c);
    }
    case D3DWDDM1_3DDICAPS_D3D11_OPTIONS1: {
        D3DWDDM1_3DDI_D3D11_OPTIONS_DATA1 c = { 0 };
        return WriteCaps(args, c);
    }
    case D3DWDDM1_3DDICAPS_MARKER: {
        D3DWDDM1_3DDI_MARKER_TYPE c = D3DWDDM1_3DDI_MARKER_TYPE_NONE;
        return WriteCaps(args, c);
    }
    default:
        break;
    }

    if (args->Type < D3D11DDICAPS_THREADING) {
        return a->hosted.pfnGetCaps(hAdapter, args);
    }
    if (!args->pData || !args->DataSize) return E_INVALIDARG;
    ZeroMemory(args->pData, args->DataSize);
    return S_OK;
}

static SIZE_T APIENTRY AdapterCalcPrivateDeviceSize(D3D10DDI_HADAPTER hAdapter,
                                                    const D3D10DDIARG_CALCPRIVATEDEVICESIZE *args)
{
    Adapter *a = AdapterOf(hAdapter);
    if (!a || !args) return 0;
    if (!IsFrontInterface(args->Interface)) {
        return a->hosted.pfnCalcPrivateDeviceSize(hAdapter, args);
    }
    D3D10DDIARG_CALCPRIVATEDEVICESIZE hArgs = *args;
    hArgs.Interface = D3D10_0_DDI_INTERFACE_VERSION;
    const SIZE_T hosted = a->hosted.pfnCalcPrivateDeviceSize(hAdapter, &hArgs);
    if (!hosted) return 0;

    AcquireSRWLockExclusive(&g_StateLock);
    a->hosted_device_size = hosted;
    a->size_version       = args->Version;
    a->size_flags         = args->Flags;
    a->size_valid         = 1;
    ReleaseSRWLockExclusive(&g_StateLock);
    return FrontOffset(hosted) + sizeof(Device);
}

static HRESULT APIENTRY AdapterCreateDevice(D3D10DDI_HADAPTER hAdapter, D3D10DDIARG_CREATEDEVICE *args)
{
    Adapter *a = AdapterOf(hAdapter);
    if (!a || !args) return E_INVALIDARG;

    SendDiagStage(a->rt_adapter, a->query_adapter_info, kStageCreateDevIn);

    if (!IsFrontInterface(args->Interface)) {
        HRESULT hr = a->hosted.pfnCreateDevice(hAdapter, args);
        SendDiagStage(a->rt_adapter, a->query_adapter_info, SUCCEEDED(hr) ? kStageCreateDevOk : kStageCreateDevFail);
        if (args->pKTCallbacks) {
            SendDiagEscape(a->rt_adapter.handle, args->hRTDevice.handle, args->pKTCallbacks->pfnEscapeCb, 6, args->Interface, (UINT32)hr);
        }
        return hr;
    }

    const bool wddm13 = (args->Interface == D3DWDDM1_3_DDI_INTERFACE_VERSION);
    if (!args->hDrvDevice.pDrvPrivate || !args->p11_1DeviceFuncs) return E_INVALIDARG;

    D3D10DDIARG_CALCPRIVATEDEVICESIZE sizeArgs;
    ZeroMemory(&sizeArgs, sizeof(sizeArgs));
    sizeArgs.Interface = D3D10_0_DDI_INTERFACE_VERSION;
    sizeArgs.Version   = args->Version;
    sizeArgs.Flags     = args->Flags;
    const SIZE_T hostedSize = a->hosted.pfnCalcPrivateDeviceSize(hAdapter, &sizeArgs);
    if (!hostedSize) return E_FAIL;

    if (a->size_valid && a->size_version == args->Version &&
        a->size_flags == args->Flags && a->hosted_device_size != hostedSize) {
        return E_FAIL;
    }

    Device *record = (Device *)((BYTE *)args->hDrvDevice.pDrvPrivate + FrontOffset(hostedSize));
    ZeroMemory(record, sizeof(*record));
    record->magic             = kDeviceMagic;
    record->self              = record;
    record->adapter           = a;
    record->um                = args->pUMCallbacks;
    if (args->pUMCallbacks) {
        record->um_wrap = *args->pUMCallbacks;
        record->um_wrap.pfnSetErrorCb = WrapSetErrorCb;
    }
    if (args->pKTCallbacks) {
        record->kt = *args->pKTCallbacks;
        record->kt_wrap = *args->pKTCallbacks;
        if (record->kt.pfnAllocateCb)     record->kt_wrap.pfnAllocateCb     = WrapAllocateCb;
        if (record->kt.pfnLock2Cb)        record->kt_wrap.pfnLock2Cb        = WrapLock2Cb;
        if (record->kt.pfnMakeResidentCb) record->kt_wrap.pfnMakeResidentCb = WrapMakeResidentCb;
    }
    record->hKmtDevice        = args->hRTDevice.handle;
    record->hRTDevice         = args->hRTDevice;
    record->hRTCoreLayer      = args->hRTCoreLayer;
    record->interface_version = args->Interface;
    record->create_flags      = args->Flags;

    D3D10DDIARG_CREATEDEVICE hostedArgs = *args;
    hostedArgs.Interface    = D3D10_0_DDI_INTERFACE_VERSION;
    hostedArgs.pDeviceFuncs = &record->hosted;
    if (args->pUMCallbacks) hostedArgs.pUMCallbacks = &record->um_wrap;
    if (args->pKTCallbacks) hostedArgs.pKTCallbacks = &record->kt_wrap;

    const HRESULT hr = a->hosted.pfnCreateDevice(hAdapter, &hostedArgs);
    SendDiagStage(a->rt_adapter, a->query_adapter_info, SUCCEEDED(hr) ? kStageCreateDevOk : kStageCreateDevFail);
    SendDiagEscape(a->rt_adapter.handle, record->hKmtDevice, record->kt.pfnEscapeCb, 6, args->Interface, (UINT32)hr);
    if (FAILED(hr)) return hr;

    args->hDrvDevice            = hostedArgs.hDrvDevice;
    args->ppfnRetrieveSubObject = hostedArgs.ppfnRetrieveSubObject;

    if (args->DXGIBaseDDI.pDXGIDDIBaseFunctions3) {
        memcpy(&record->hosted_dxgi, args->DXGIBaseDDI.pDXGIDDIBaseFunctions3, sizeof(record->hosted_dxgi));
        if (wddm13) FillDxgiFuncs13(args->DXGIBaseDDI.pDXGIDDIBaseFunctions4, record->hosted_dxgi);
        else        FillDxgiFuncs(args->DXGIBaseDDI.pDXGIDDIBaseFunctions3, record->hosted_dxgi);
    }

    if (!PublishDevice(args->hDrvDevice.pDrvPrivate, record)) {
        record->hosted.pfnDestroyDevice(args->hDrvDevice);
        return E_OUTOFMEMORY;
    }

    if (wddm13) FillDeviceFuncs13(args->pWDDM1_3DeviceFuncs, record->hosted);
    else        FillDeviceFuncs(args->p11_1DeviceFuncs, record->hosted);

    return hr;
}

static HRESULT APIENTRY AdapterClose(D3D10DDI_HADAPTER hAdapter)
{
    Adapter *a = AdapterOf(hAdapter);
    if (!a) return E_INVALIDARG;
    const PFND3D10DDI_CLOSEADAPTER hosted = a->hosted.pfnCloseAdapter;
    AcquireSRWLockExclusive(&g_StateLock);
    for (UINT i = 0; i < kAdapterSlots; ++i) {
        if (&g_Adapters[i] == a) {
            ZeroMemory(&g_Adapters[i], sizeof(g_Adapters[i]));
            g_AdapterUsed[i] = false;
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_StateLock);
    return hosted(hAdapter);
}

static bool InstallFront(D3D10DDIARG_OPENADAPTER *args)
{
    if (!args || !args->pAdapterFuncs_2 || !args->hAdapter.pDrvPrivate) return false;
    const D3D10_2DDI_ADAPTERFUNCS &hosted = *args->pAdapterFuncs_2;
    if (!hosted.pfnCalcPrivateDeviceSize || !hosted.pfnCreateDevice || !hosted.pfnCloseAdapter ||
        !hosted.pfnGetSupportedVersions || !hosted.pfnGetCaps) {
        return false;
    }

    Adapter *slot = nullptr;
    AcquireSRWLockExclusive(&g_StateLock);
    for (UINT i = 0; i < kAdapterSlots; ++i) {
        if (g_AdapterUsed[i]) continue;
        ZeroMemory(&g_Adapters[i], sizeof(g_Adapters[i]));
        g_Adapters[i].hosted_adapter = args->hAdapter.pDrvPrivate;
        g_Adapters[i].hosted         = hosted;
        g_Adapters[i].rt_adapter     = args->hRTAdapter;
        g_Adapters[i].query_adapter_info =
            args->pAdapterCallbacks ? args->pAdapterCallbacks->pfnQueryAdapterInfoCb : nullptr;
        g_AdapterUsed[i] = true;
        slot = &g_Adapters[i];
        break;
    }
    ReleaseSRWLockExclusive(&g_StateLock);
    if (!slot) return false;

    args->pAdapterFuncs_2->pfnCalcPrivateDeviceSize = AdapterCalcPrivateDeviceSize;
    args->pAdapterFuncs_2->pfnCreateDevice          = AdapterCreateDevice;
    args->pAdapterFuncs_2->pfnCloseAdapter          = AdapterClose;
    args->pAdapterFuncs_2->pfnGetSupportedVersions  = AdapterGetSupportedVersions;
    args->pAdapterFuncs_2->pfnGetCaps               = AdapterGetCaps;
    return true;
}

static HMODULE g_SelfMod = nullptr;
static PVOID   g_VehHandle = nullptr;
static volatile LONG g_CrashLogged = 0;

static LONG CALLBACK SantoniUmdCrashHook(EXCEPTION_POINTERS *ep)
{
    if (!ep || !ep->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION &&
        code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_STACK_OVERFLOW &&
        code != 0xC0000409u && /* STATUS_STACK_BUFFER_OVERRUN / FAST_FAIL */
        code != 0x40000015u)   /* STATUS_FATAL_APP_EXIT / abort() */
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    if (InterlockedCompareExchange(&g_CrashLogged, 1, 0) != 0) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    ULONG_PTR addr = (ULONG_PTR)ep->ExceptionRecord->ExceptionAddress;
    UINT32 encodedRva = 0;
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)addr, &mod) && mod) {
        UINT32 rva = (UINT32)((addr - (ULONG_PTR)mod) & 0x3FFFFFFFu);
        if (mod == g_HostedMod)     encodedRva = 0x80000000u | rva; // SantoniD3d10.dll
        else if (mod == g_SelfMod)  encodedRva = 0x40000000u | rva; // SantoniD3d11.dll
        else                        encodedRva = rva;               // external DLL
    }

    // Lock-free peek at first live device to report crash code + RVA to kernel registry
    Device *dev = g_Devices[0].record;
    if (dev && dev->magic == kDeviceMagic && dev->adapter) {
        if (code != EXCEPTION_STACK_OVERFLOW) {
            SendDiagStage2(dev->adapter->rt_adapter, dev->adapter->query_adapter_info, kS2Crash);
        }
        SendDiagEscape(dev->adapter->rt_adapter.handle, dev->hKmtDevice, dev->kt.pfnEscapeCb,
                       12, (UINT32)code, encodedRva);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace santonid3d11

// ============================================================================
// DLL Entrypoints
// ============================================================================

extern "C" HRESULT APIENTRY OpenAdapter10(D3D10DDIARG_OPENADAPTER *args)
{
    using namespace santonid3d11;
    if (!args) return E_INVALIDARG;
    PFND3DDDI_QUERYADAPTERINFOCB qai =
        args->pAdapterCallbacks ? args->pAdapterCallbacks->pfnQueryAdapterInfoCb : nullptr;
    SendDiagStage(args->hRTAdapter, qai, kStageOpen10Enter);

    DWORD loadErr = 0;
    if (!LoadHostedD3d10(&loadErr) || !g_HostedOpen10) {
        SendDiagStage(args->hRTAdapter, qai, kStageLoadFail);
        return E_FAIL;
    }
    HRESULT hr = g_HostedOpen10(args);
    SendDiagStage(args->hRTAdapter, qai, SUCCEEDED(hr) ? kStageHostedOk : kStageHostedFail);
    return hr;
}

extern "C" HRESULT APIENTRY OpenAdapter10_2(D3D10DDIARG_OPENADAPTER *args)
{
    using namespace santonid3d11;
    if (!args) return E_INVALIDARG;
    PFND3DDDI_QUERYADAPTERINFOCB qai =
        args->pAdapterCallbacks ? args->pAdapterCallbacks->pfnQueryAdapterInfoCb : nullptr;
    SendDiagStage(args->hRTAdapter, qai, kStageOpen10_2Enter);

    DWORD loadErr = 0;
    if (!LoadHostedD3d10(&loadErr) || !g_HostedOpen10_2) {
        SendDiagStage(args->hRTAdapter, qai, kStageLoadFail);
        return E_FAIL;
    }
    HRESULT hr = g_HostedOpen10_2(args);
    SendDiagStage(args->hRTAdapter, qai, SUCCEEDED(hr) ? kStageHostedOk : kStageHostedFail);
    if (SUCCEEDED(hr)) {
        (void)InstallFront(args);
    }
    return hr;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    using namespace santonid3d11;
    if (reason == DLL_PROCESS_ATTACH) {
        g_SelfMod = (HMODULE)hInst;
        g_VehHandle = AddVectoredExceptionHandler(1, SantoniUmdCrashHook);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_VehHandle) {
            RemoveVectoredExceptionHandler(g_VehHandle);
            g_VehHandle = nullptr;
        }
    }
    return TRUE;
}
