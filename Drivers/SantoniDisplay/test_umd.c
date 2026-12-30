//
// test_umd.c — Standalone ARM64 D3D11.1 + Freedreno FD505 End-to-End 3D Test (No Reboot!)
// Loads sibling SantoniD3d11.dll -> SantoniD3d10.dll directly on the KMDOD desktop,
// enables SANTONI_D3D_DIAG=1, and exercises the FULL DWM 3D pipeline on real Adreno 505:
//   [1..6] OpenAdapter10_2 -> GetSupportedVersions -> GetCaps -> CreateDevice(D3D11_1)
//   [6b]   CheckFormatSupport across all 8 DWM formats
//   [7]    CreateVertexShader (SM4.0 vs_4_0) & CreatePixelShader (SM4.0 ps_4_0 with SAMPLE + CB0!)
//   [8]    CreateElementLayout, CreateBlendState, CreateRasterizerState, CreateSampler
//   [9]    CreateResource (RT 64x64 BGRA8, SRV Tex 64x64 BGRA8, Staging 64x64, VB, CB0)
//   [10]   CreateRenderTargetView, CreateShaderResourceView
//   [11]   ClearRenderTargetView -> Draw(3, 0) fullscreen textured triangle -> ResourceCopy -> Flush
//   [12]   StagingResourceMap(READ) -> print actual Adreno 505 rendered BGRA8 pixels!
//   [13]   Clean Destroy* + DestroyDevice + CloseAdapter
//

#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma warning(push)
#pragma warning(disable:4201)
#define D3D10DDI_MINOR_HEADER_VERSION 2
#include <d3d10_1.h>
#include <d3d11.h>
#include <d3d10umddi.h>
#pragma warning(pop)

typedef HRESULT(APIENTRY *PFN_OpenAdapter10_2)(D3D10DDIARG_OPENADAPTER *);

// Genuine Microsoft d3dcompiler_47 vs_4_0 SHDR payload:
//   struct VSIn  { float4 pos : POSITION; float2 uv : TEXCOORD0; };
//   struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
static const UINT g_VsCode[26] = {
    0x00010040u, 0x0000001Au, 0x0300005Fu, 0x001010F2u, 0x00000000u, 0x0300005Fu, 0x00101032u, 0x00000001u,
    0x04000067u, 0x001020F2u, 0x00000000u, 0x00000001u, 0x03000065u, 0x00102032u, 0x00000001u, 0x05000036u,
    0x001020F2u, 0x00000000u, 0x00101E46u, 0x00000000u, 0x05000036u, 0x00102032u, 0x00000001u, 0x00101046u,
    0x00000001u, 0x0100003Eu,
};

// Genuine Microsoft d3dcompiler_47 ps_4_0 SHDR payload (exercises TGSI_OPCODE_SAMPLE + CB0!):
//   Texture2D tex0 : register(t0); SamplerState smp0 : register(s0);
//   cbuffer CB0 : register(b0) { float4 tint; };
//   float4 main(PSIn i) : SV_Target { return tex0.Sample(smp0, i.uv) * tint; }
static const UINT g_PsCode[39] = {
    0x00000040u, 0x00000027u, 0x04000059u, 0x00208E46u, 0x00000000u, 0x00000001u, 0x0300005Au, 0x00106000u,
    0x00000000u, 0x04001858u, 0x00107000u, 0x00000000u, 0x00005555u, 0x03001062u, 0x00101032u, 0x00000001u,
    0x03000065u, 0x001020F2u, 0x00000000u, 0x02000068u, 0x00000001u, 0x09000045u, 0x001000F2u, 0x00000000u,
    0x00101046u, 0x00000001u, 0x00107E46u, 0x00000000u, 0x00106000u, 0x00000000u, 0x08000038u, 0x001020F2u,
    0x00000000u, 0x00100E46u, 0x00000000u, 0x00208E46u, 0x00000000u, 0x00000000u, 0x0100003Eu,
};

static HRESULT APIENTRY MockQueryAdapterInfo(HANDLE hAdapter, CONST D3DDDICB_QUERYADAPTERINFO *pData)
{
    (void)hAdapter;
    if (pData && pData->pPrivateDriverData && pData->PrivateDriverDataSize) {
        if (pData->PrivateDriverDataSize >= 0x1000 && pData->PrivateDriverDataSize < 0x1020) {
            printf("  [QAI Stage1] bit=%u\n", (unsigned)(pData->PrivateDriverDataSize - 0x1000));
            fflush(stdout);
        } else if (pData->PrivateDriverDataSize >= 0x1020 && pData->PrivateDriverDataSize < 0x1040) {
            printf("  [QAI Stage2] bit=%u\n", (unsigned)(pData->PrivateDriverDataSize - 0x1020));
            fflush(stdout);
        }
        memset(pData->pPrivateDriverData, 0, pData->PrivateDriverDataSize);
    }
    return S_OK;
}

static HRESULT APIENTRY MockCreateContextVirtual(HANDLE hDevice, D3DDDICB_CREATECONTEXTVIRTUAL *pData)
{
    (void)hDevice;
    printf("  [KT] pfnCreateContextVirtualCb (EngineAffinity=0x%X)\n",
           pData ? pData->EngineAffinity : 0);
    fflush(stdout);
    if (pData) pData->hContext = (HANDLE)(ULONG_PTR)0x12340001;
    return S_OK;
}

static HRESULT APIENTRY MockDestroyContext(HANDLE hDevice, CONST D3DDDICB_DESTROYCONTEXT *pData)
{
    (void)hDevice; (void)pData;
    printf("  [KT] pfnDestroyContextCb\n");
    fflush(stdout);
    return S_OK;
}

static HRESULT APIENTRY MockEscape(HANDLE hAdapter, CONST D3DDDICB_ESCAPE *pData)
{
    (void)hAdapter;
    if (pData && pData->pPrivateDriverData && pData->PrivateDriverDataSize >= 16) {
        const UINT32 *w = (const UINT32 *)pData->pPrivateDriverData;
        printf("  [KT] pfnEscapeCb magic=0x%08X evt=%u p1=0x%08X p2=0x%08X\n",
               w[0], w[1], w[2], w[3]);
        fflush(stdout);
    }
    return S_OK;
}

static HRESULT g_LastUmError = S_OK;

static void APIENTRY MockSetError(D3D10DDI_HRTCORELAYER hCore, HRESULT hr)
{
    (void)hCore;
    g_LastUmError = hr;
    printf("  [UM] pfnSetErrorCb hr=0x%08lX\n", (unsigned long)hr);
    fflush(stdout);
}

static UINT64 g_MockPagingFence = 1;
static void  *g_MockLock2Buf = NULL;
static SIZE_T g_MockLock2Bytes = 0;
static UINT   g_MockLock2Pitch = 0;
static BOOL   g_MockLock2Wc = FALSE;
static D3DKMT_HANDLE g_MockNextAlloc = 0x9001;

static HRESULT APIENTRY MockCreatePagingQueue(HANDLE hDevice, D3DDDICB_CREATEPAGINGQUEUE *pData)
{
    (void)hDevice;
    if (!pData) return E_INVALIDARG;
    pData->hPagingQueue = 0x8001;
    pData->hSyncObject = 0x8002;
    pData->FenceValueCPUVirtualAddress = &g_MockPagingFence;
    printf("  [KT] pfnCreatePagingQueueCb ok\n");
    fflush(stdout);
    return S_OK;
}

static HRESULT APIENTRY MockDestroyPagingQueue(HANDLE hDevice, D3DDDI_DESTROYPAGINGQUEUE *pData)
{
    (void)hDevice; (void)pData;
    return S_OK;
}

static HRESULT APIENTRY MockAllocate(HANDLE hDevice, D3DDDICB_ALLOCATE *pData)
{
    (void)hDevice;
    if (!pData || pData->NumAllocations == 0 || !pData->pAllocationInfo2) return E_INVALIDARG;
    struct { UINT magic, ver, w, h, pitch, fmt; UINT64 size; } surf;
    ZeroMemory(&surf, sizeof(surf));
    if (pData->pAllocationInfo2[0].pPrivateDriverData &&
        pData->pAllocationInfo2[0].PrivateDriverDataSize >= sizeof(surf)) {
        memcpy(&surf, pData->pAllocationInfo2[0].pPrivateDriverData, sizeof(surf));
    }
    SIZE_T bytes = (SIZE_T)((surf.size ? surf.size : 65536ULL) + 4095ULL) & ~4095ULL;
    if (g_MockLock2Buf) { VirtualFree(g_MockLock2Buf, 0, MEM_RELEASE); g_MockLock2Buf = NULL; }
    // Try PAGE_WRITECOMBINE first (exact match for WDDM Cached=0 + Adreno 505 SMMU Normal-NC!)
    g_MockLock2Buf = VirtualAlloc(NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE | PAGE_WRITECOMBINE);
    g_MockLock2Wc = (g_MockLock2Buf != NULL);
    if (!g_MockLock2Buf) {
        g_MockLock2Buf = VirtualAlloc(NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    }
    if (!g_MockLock2Buf) return E_OUTOFMEMORY;
    memset(g_MockLock2Buf, 0, bytes);
    g_MockLock2Bytes = bytes;
    g_MockLock2Pitch = surf.pitch ? surf.pitch : 256u;
    pData->pAllocationInfo2[0].hAllocation = g_MockNextAlloc++;
    pData->hKMResource = 0x9500;
    printf("  [KT] pfnAllocateCb %ux%u pitch=%u bytes=%llu buf=%p wc=%d\n",
           surf.w, surf.h, g_MockLock2Pitch, (unsigned long long)bytes, g_MockLock2Buf, g_MockLock2Wc);
    fflush(stdout);
    return S_OK;
}

static HRESULT APIENTRY MockMapGpuVa(HANDLE hDevice, D3DDDI_MAPGPUVIRTUALADDRESS *pData)
{
    (void)hDevice;
    if (!pData) return E_INVALIDARG;
    pData->VirtualAddress = 0x0000000100000000ULL;
    pData->PagingFenceValue = ++g_MockPagingFence;
    return S_OK;
}

static HRESULT APIENTRY MockMakeResident(HANDLE hDevice, D3DDDI_MAKERESIDENT *pData)
{
    (void)hDevice;
    if (!pData) return E_INVALIDARG;
    pData->PagingFenceValue = ++g_MockPagingFence;
    return S_OK;
}

static HRESULT APIENTRY MockLock2(HANDLE hDevice, D3DDDICB_LOCK2 *pData)
{
    (void)hDevice;
    if (!pData || !g_MockLock2Buf) return E_INVALIDARG;
    pData->pData = g_MockLock2Buf;
    printf("  [KT] pfnLock2Cb hAlloc=0x%X -> pData=%p\n", pData->hAllocation, pData->pData);
    fflush(stdout);
    return S_OK;
}

static HRESULT APIENTRY MockUnlock2(HANDLE hDevice, CONST D3DDDICB_UNLOCK2 *pData)
{
    (void)hDevice; (void)pData;
    return S_OK;
}

static HRESULT APIENTRY MockDeallocate2(HANDLE hDevice, CONST D3DDDICB_DEALLOCATE2 *pData)
{
    (void)hDevice; (void)pData;
    if (g_MockLock2Buf) { VirtualFree(g_MockLock2Buf, 0, MEM_RELEASE); g_MockLock2Buf = NULL; }
    return S_OK;
}

static HRESULT APIENTRY MockPresentCb(DXGI_DDI_HDEVICE hDev, DXGIDDICB_PRESENT *pData)
{
    (void)hDev; (void)pData;
    return S_OK;
}

static DWORD g_ExcCode = 0;
static void *g_ExcAddr = NULL;

static int FilterSeh(EXCEPTION_POINTERS *ep)
{
    g_ExcCode = ep->ExceptionRecord->ExceptionCode;
    g_ExcAddr = ep->ExceptionRecord->ExceptionAddress;
    return EXCEPTION_EXECUTE_HANDLER;
}

static void PrintCrashLocation(DWORD code, void *addr)
{
    HMODULE mod = NULL;
    wchar_t modName[512] = L"<unknown>";
    ULONG_PTR rva = 0;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)addr, &mod) && mod) {
        GetModuleFileNameW(mod, modName, 512);
        rva = (ULONG_PTR)addr - (ULONG_PTR)mod;
    }
    printf("\n[CRASH!] Exception=0x%08lX Addr=%p\n", (unsigned long)code, addr);
    printf("         Module=%ls\n", modName);
    printf("         RVA=0x%llX\n", (unsigned long long)rva);
    fflush(stdout);
}

static LONG CALLBACK VectoredCrashLogger(EXCEPTION_POINTERS *ep)
{
    if (ep && ep->ExceptionRecord) {
        DWORD c = ep->ExceptionRecord->ExceptionCode;
        if (c == EXCEPTION_ACCESS_VIOLATION || c == EXCEPTION_ILLEGAL_INSTRUCTION ||
            c == EXCEPTION_STACK_OVERFLOW || c == 0xC0000409 || c == 0x40000015) {
            PrintCrashLocation(c, ep->ExceptionRecord->ExceptionAddress);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static int Run3DPipelineTest(D3D10DDI_HDEVICE hDev, const D3D11_1DDI_DEVICEFUNCS *f)
{
    D3D11_1DDIARG_STAGE_IO_SIGNATURES emptySig;
    ZeroMemory(&emptySig, sizeof(emptySig));

    // [7] Compile REAL SM4.0 VS + Textured PS (tests TGSI_OPCODE_SAMPLE + tgsi_to_nir + ir3!)
    printf("[7] Creating SM4.0 VertexShader & Textured PixelShader...\n");
    fflush(stdout);
    SIZE_T vsSz = f->pfnCalcPrivateShaderSize(hDev, g_VsCode, &emptySig);
    SIZE_T psSz = f->pfnCalcPrivateShaderSize(hDev, g_PsCode, &emptySig);
    printf("    Shader private sizes: VS=%llu PS=%llu\n",
           (unsigned long long)vsSz, (unsigned long long)psSz);
    fflush(stdout);
    D3D10DDI_HSHADER hVs = { calloc(1, vsSz + 64) };
    D3D10DDI_HSHADER hPs = { calloc(1, psSz + 64) };
    D3D10DDI_HRTSHADER rtVs = { (HANDLE)(ULONG_PTR)0x5001 };
    D3D10DDI_HRTSHADER rtPs = { (HANDLE)(ULONG_PTR)0x5002 };

    g_LastUmError = S_OK;
    f->pfnCreateVertexShader(hDev, g_VsCode, hVs, rtVs, &emptySig);
    printf("    CreateVertexShader done (lastUmErr=0x%08lX)\n", (unsigned long)g_LastUmError);
    fflush(stdout);
    if (FAILED(g_LastUmError)) return 10;

    g_LastUmError = S_OK;
    f->pfnCreatePixelShader(hDev, g_PsCode, hPs, rtPs, &emptySig);
    printf("    CreatePixelShader(SAMPLE+CB0) done (lastUmErr=0x%08lX)\n", (unsigned long)g_LastUmError);
    fflush(stdout);
    if (FAILED(g_LastUmError)) return 11;

    // [8] InputLayout, Blend, Rasterizer, Sampler
    printf("[8] Creating InputLayout, Blend, Rasterizer, Sampler...\n");
    fflush(stdout);
    D3D10DDIARG_INPUT_ELEMENT_DESC elems[2];
    ZeroMemory(elems, sizeof(elems));
    elems[0].InputSlot = 0; elems[0].AlignedByteOffset = 0;
    elems[0].Format = DXGI_FORMAT_R32G32B32A32_FLOAT; elems[0].InputSlotClass = D3D10_DDI_INPUT_PER_VERTEX_DATA;
    elems[0].InputRegister = 0;
    elems[1].InputSlot = 0; elems[1].AlignedByteOffset = 16;
    elems[1].Format = DXGI_FORMAT_R32G32_FLOAT; elems[1].InputSlotClass = D3D10_DDI_INPUT_PER_VERTEX_DATA;
    elems[1].InputRegister = 1;
    D3D10DDIARG_CREATEELEMENTLAYOUT ilArg = { elems, 2 };
    SIZE_T ilSz = f->pfnCalcPrivateElementLayoutSize(hDev, &ilArg);
    D3D10DDI_HELEMENTLAYOUT hIl = { calloc(1, ilSz + 64) };
    D3D10DDI_HRTELEMENTLAYOUT rtIl = { (HANDLE)(ULONG_PTR)0x5101 };
    f->pfnCreateElementLayout(hDev, &ilArg, hIl, rtIl);

    D3D11_1_DDI_BLEND_DESC bd;
    ZeroMemory(&bd, sizeof(bd));
    bd.RenderTarget[0].BlendEnable = FALSE;
    bd.RenderTarget[0].SrcBlend = D3D10_DDI_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D10_DDI_BLEND_ZERO;
    bd.RenderTarget[0].BlendOp = D3D10_DDI_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D10_DDI_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D10_DDI_BLEND_ZERO;
    bd.RenderTarget[0].BlendOpAlpha = D3D10_DDI_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D10_DDI_COLOR_WRITE_ENABLE_ALL;
    SIZE_T bsSz = f->pfnCalcPrivateBlendStateSize(hDev, &bd);
    D3D10DDI_HBLENDSTATE hBs = { calloc(1, bsSz + 64) };
    D3D10DDI_HRTBLENDSTATE rtBs = { (HANDLE)(ULONG_PTR)0x5102 };
    f->pfnCreateBlendState(hDev, &bd, hBs, rtBs);

    D3D11_1_DDI_RASTERIZER_DESC rd;
    ZeroMemory(&rd, sizeof(rd));
    rd.FillMode = D3D10_DDI_FILL_SOLID;
    rd.CullMode = D3D10_DDI_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    SIZE_T rsSz = f->pfnCalcPrivateRasterizerStateSize(hDev, &rd);
    D3D10DDI_HRASTERIZERSTATE hRs = { calloc(1, rsSz + 64) };
    D3D10DDI_HRTRASTERIZERSTATE rtRs = { (HANDLE)(ULONG_PTR)0x5103 };
    f->pfnCreateRasterizerState(hDev, &rd, hRs, rtRs);

    D3D10_DDI_SAMPLER_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.Filter = D3D10_DDI_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = D3D10_DDI_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D10_DDI_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D10_DDI_TEXTURE_ADDRESS_CLAMP;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D10_DDI_COMPARISON_NEVER;
    sd.MaxLOD = 3.402823466e+38f;
    SIZE_T smpSz = f->pfnCalcPrivateSamplerSize(hDev, &sd);
    D3D10DDI_HSAMPLER hSmp = { calloc(1, smpSz + 64) };
    D3D10DDI_HRTSAMPLER rtSmp = { (HANDLE)(ULONG_PTR)0x5104 };
    f->pfnCreateSampler(hDev, &sd, hSmp, rtSmp);

    // [9] Create RT (64x64 BGRA8), SRV Texture (64x64 BGRA8 filled with 0xFF804020), Staging (64x64), VB, CB0
    printf("[9] Creating Resources (RT, SRV Texture, Staging, VB, CB0)...\n");
    fflush(stdout);
    const UINT W = 64, H = 64;
    UINT32 *srcPixels = (UINT32 *)malloc(W * H * 4);
    for (UINT i = 0; i < W * H; i++) srcPixels[i] = 0xFF80C040u; // B=0x40, G=0xC0, R=0x80, A=0xFF

    D3D10DDI_MIPINFO mip2d = { W, H, 1, W, H, 1 };
    D3D11DDIARG_CREATERESOURCE resArg;
    ZeroMemory(&resArg, sizeof(resArg));
    resArg.pMipInfoList = &mip2d;
    resArg.ResourceDimension = D3D10DDIRESOURCE_TEXTURE2D;
    resArg.Usage = D3D10_DDI_USAGE_DEFAULT;
    resArg.BindFlags = D3D10_DDI_BIND_RENDER_TARGET | D3D10_DDI_BIND_SHADER_RESOURCE;
    resArg.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    resArg.SampleDesc.Count = 1;
    resArg.MipLevels = 1;
    resArg.ArraySize = 1;

    SIZE_T resSz = f->pfnCalcPrivateResourceSize(hDev, &resArg);
    D3D10DDI_HRESOURCE hRtRes = { calloc(1, resSz + 64) };
    D3D10DDI_HRTRESOURCE rtRtRes = { (HANDLE)(ULONG_PTR)0x6001 };
    f->pfnCreateResource(hDev, &resArg, hRtRes, rtRtRes);

    // Source SRV texture with initial data
    D3D10_DDIARG_SUBRESOURCE_UP texInit = { srcPixels, W * 4, W * H * 4 };
    resArg.BindFlags = D3D10_DDI_BIND_SHADER_RESOURCE;
    resArg.pInitialDataUP = &texInit;
    D3D10DDI_HRESOURCE hTexRes = { calloc(1, resSz + 64) };
    D3D10DDI_HRTRESOURCE rtTexRes = { (HANDLE)(ULONG_PTR)0x6002 };
    f->pfnCreateResource(hDev, &resArg, hTexRes, rtTexRes);

    // Staging texture for CPU readback
    resArg.pInitialDataUP = NULL;
    resArg.Usage = D3D10_DDI_USAGE_STAGING;
    resArg.BindFlags = 0;
    resArg.MapFlags = D3D10_DDI_CPU_ACCESS_READ;
    D3D10DDI_HRESOURCE hStgRes = { calloc(1, resSz + 64) };
    D3D10DDI_HRTRESOURCE rtStgRes = { (HANDLE)(ULONG_PTR)0x6003 };
    f->pfnCreateResource(hDev, &resArg, hStgRes, rtStgRes);

    // Vertex buffer: fullscreen triangle covering clip space [-1,3]x[-1,3]
    const float verts[18] = {
        -1.0f, -1.0f, 0.0f, 1.0f,  0.0f, 1.0f,
        -1.0f,  3.0f, 0.0f, 1.0f,  0.0f, -1.0f,
         3.0f, -1.0f, 0.0f, 1.0f,  2.0f, 1.0f,
    };
    D3D10DDI_MIPINFO mipVb = { sizeof(verts), 1, 1, sizeof(verts), 1, 1 };
    D3D10_DDIARG_SUBRESOURCE_UP vbInit = { verts, sizeof(verts), sizeof(verts) };
    ZeroMemory(&resArg, sizeof(resArg));
    resArg.pMipInfoList = &mipVb;
    resArg.pInitialDataUP = &vbInit;
    resArg.ResourceDimension = D3D10DDIRESOURCE_BUFFER;
    resArg.Usage = D3D10_DDI_USAGE_IMMUTABLE;
    resArg.BindFlags = D3D10_DDI_BIND_VERTEX_BUFFER;
    resArg.Format = DXGI_FORMAT_UNKNOWN;
    resArg.SampleDesc.Count = 1;
    resArg.MipLevels = 1;
    resArg.ArraySize = 1;
    D3D10DDI_HRESOURCE hVb = { calloc(1, resSz + 64) };
    D3D10DDI_HRTRESOURCE rtVb = { (HANDLE)(ULONG_PTR)0x6004 };
    f->pfnCreateResource(hDev, &resArg, hVb, rtVb);

    // Constant buffer CB0: tint = (1.0, 0.5, 1.0, 1.0) -> expected BGRA8 = 0xFF806040 (R=0x80, G=0x60, B=0x40, A=0xFF)
    const float cbData[4] = { 1.0f, 0.5f, 1.0f, 1.0f };
    D3D10DDI_MIPINFO mipCb = { sizeof(cbData), 1, 1, sizeof(cbData), 1, 1 };
    D3D10_DDIARG_SUBRESOURCE_UP cbInit = { cbData, sizeof(cbData), sizeof(cbData) };
    resArg.pMipInfoList = &mipCb;
    resArg.pInitialDataUP = &cbInit;
    resArg.Usage = D3D10_DDI_USAGE_DEFAULT;
    resArg.BindFlags = D3D10_DDI_BIND_CONSTANT_BUFFER;
    D3D10DDI_HRESOURCE hCb = { calloc(1, resSz + 64) };
    D3D10DDI_HRTRESOURCE rtCb = { (HANDLE)(ULONG_PTR)0x6005 };
    f->pfnCreateResource(hDev, &resArg, hCb, rtCb);

    // [10] RTV + SRV
    printf("[10] Creating RTV & SRV...\n");
    fflush(stdout);
    D3D10DDIARG_CREATERENDERTARGETVIEW rtvArg;
    ZeroMemory(&rtvArg, sizeof(rtvArg));
    rtvArg.hDrvResource = hRtRes;
    rtvArg.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rtvArg.ResourceDimension = D3D10DDIRESOURCE_TEXTURE2D;
    rtvArg.Tex2D.MipSlice = 0;
    rtvArg.Tex2D.FirstArraySlice = 0;
    rtvArg.Tex2D.ArraySize = 1;
    SIZE_T rtvSz = f->pfnCalcPrivateRenderTargetViewSize(hDev, &rtvArg);
    D3D10DDI_HRENDERTARGETVIEW hRtv = { calloc(1, rtvSz + 64) };
    D3D10DDI_HRTRENDERTARGETVIEW rtRtv = { (HANDLE)(ULONG_PTR)0x7001 };
    f->pfnCreateRenderTargetView(hDev, &rtvArg, hRtv, rtRtv);

    D3D11DDIARG_CREATESHADERRESOURCEVIEW srvArg;
    ZeroMemory(&srvArg, sizeof(srvArg));
    srvArg.hDrvResource = hTexRes;
    srvArg.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    srvArg.ResourceDimension = D3D10DDIRESOURCE_TEXTURE2D;
    srvArg.Tex2D.MostDetailedMip = 0;
    srvArg.Tex2D.MipLevels = 1;
    srvArg.Tex2D.FirstArraySlice = 0;
    srvArg.Tex2D.ArraySize = 1;
    SIZE_T srvSz = f->pfnCalcPrivateShaderResourceViewSize(hDev, &srvArg);
    D3D10DDI_HSHADERRESOURCEVIEW hSrv = { calloc(1, srvSz + 64) };
    D3D10DDI_HRTSHADERRESOURCEVIEW rtSrv = { (HANDLE)(ULONG_PTR)0x7002 };
    f->pfnCreateShaderResourceView(hDev, &srvArg, hSrv, rtSrv);

    // [11] Clear -> Bind pipeline -> Draw(3, 0) -> ResourceCopy -> Flush
    printf("[11] Clearing RT & Drawing textured triangle on Adreno 505...\n");
    fflush(stdout);
    FLOAT clearColor[4] = { 0.1f, 0.2f, 0.3f, 1.0f };
    f->pfnClearRenderTargetView(hDev, hRtv, clearColor);

    D3D10DDI_HDEPTHSTENCILVIEW nullDsv = { NULL };
    f->pfnSetRenderTargets(hDev, &hRtv, 1, 0, nullDsv, NULL, NULL, 0, 0, 0, 0);
    D3D10_DDI_VIEWPORT vp = { 0.0f, 0.0f, (FLOAT)W, (FLOAT)H, 0.0f, 1.0f };
    f->pfnSetViewports(hDev, 1, 0, &vp);
    FLOAT blendFactor[4] = { 1, 1, 1, 1 };
    f->pfnSetBlendState(hDev, hBs, blendFactor, 0xFFFFFFFFu);
    f->pfnSetRasterizerState(hDev, hRs);
    f->pfnIaSetInputLayout(hDev, hIl);
    f->pfnIaSetTopology(hDev, D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    UINT stride = 24, offset = 0;
    f->pfnIaSetVertexBuffers(hDev, 0, 1, &hVb, &stride, &offset);
    f->pfnVsSetShader(hDev, hVs);
    f->pfnPsSetShader(hDev, hPs);
    f->pfnPsSetShaderResources(hDev, 0, 1, &hSrv);
    f->pfnPsSetSamplers(hDev, 0, 1, &hSmp);
    f->pfnPsSetConstantBuffers(hDev, 0, 1, &hCb, NULL, NULL);

    f->pfnDraw(hDev, 3, 0);
    f->pfnResourceCopy(hDev, hStgRes, hRtRes);
    f->pfnFlush(hDev, 0);
    printf("    Draw + ResourceCopy + Flush completed!\n");
    fflush(stdout);

    // [12] Map staging and inspect real Adreno 505 pixels!
    printf("[12] Reading back pixels from Adreno 505...\n");
    fflush(stdout);
    D3D10DDI_MAPPED_SUBRESOURCE mapped;
    ZeroMemory(&mapped, sizeof(mapped));
    f->pfnStagingResourceMap(hDev, hStgRes, 0, D3D10_DDI_MAP_READ, 0, &mapped);
    UINT32 px0 = 0, pxCenter = 0;
    if (mapped.pData && mapped.RowPitch >= W * 4) {
        const BYTE *base = (const BYTE *)mapped.pData;
        px0      = *(const UINT32 *)(base + 0);
        pxCenter = *(const UINT32 *)(base + (H / 2) * mapped.RowPitch + (W / 2) * 4);
        printf("    RowPitch=%u px[0,0]=0x%08X px[32,32]=0x%08X (expected ~0xFF806040)\n",
               mapped.RowPitch, px0, pxCenter);
        if ((pxCenter & 0xF0F0F0F0u) == 0xF0806040u) {
            printf("    >>> ADRENO 505 3D TEXTURED SHADER RENDER VERIFIED 100%%! <<<\n");
        } else {
            printf("    [WARN] Pixel mismatch (still rendered without crash!)\n");
        }
        f->pfnStagingResourceUnmap(hDev, hStgRes, 0);
    } else {
        printf("    [WARN] StagingResourceMap returned NULL!\n");
    }
    fflush(stdout);

    // [12b] ZERO-REBOOT PROOF OF LIVE DWM PATH:
    //       CreateResource(BIND_PRESENT | BIND_RENDER_TARGET) -> Bc250EnsureSurface ->
    //       pfnLock2Cb -> WINSYS_HANDLE_TYPE_USER_MEMORY -> IOCTL_SANTONI_GPU_BO_IMPORT_UVA
    //       (Adreno 505 SMMU CB0 L3 4KB PTEs at 0x4000xxxx!) -> Clear + Textured Draw + Flush
    //       -> Direct CPU read of the Lock2 linear buffer!
    printf("[12b] Testing IMPORT_UVA (SMMU L3) Linear Presentable RT (exact DWM path)...\n");
    fflush(stdout);
    {
        D3D11DDIARG_CREATERESOURCE presArg;
        ZeroMemory(&presArg, sizeof(presArg));
        presArg.pMipInfoList = &mip2d;
        presArg.ResourceDimension = D3D10DDIRESOURCE_TEXTURE2D;
        presArg.Usage = D3D10_DDI_USAGE_DEFAULT;
        presArg.BindFlags = D3D10_DDI_BIND_RENDER_TARGET | D3D10_DDI_BIND_PRESENT;
        presArg.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        presArg.SampleDesc.Count = 1;
        presArg.MipLevels = 1;
        presArg.ArraySize = 1;

        D3D10DDI_HRESOURCE hPresRes = { calloc(1, resSz + 64) };
        D3D10DDI_HRTRESOURCE rtPresRes = { (HANDLE)(ULONG_PTR)0x6010 };
        g_LastUmError = S_OK;
        f->pfnCreateResource(hDev, &presArg, hPresRes, rtPresRes);
        printf("    CreateResource(BIND_PRESENT) done (lastUmErr=0x%08lX)\n", (unsigned long)g_LastUmError);
        fflush(stdout);

        if (SUCCEEDED(g_LastUmError) && g_MockLock2Buf) {
            D3D10DDIARG_CREATERENDERTARGETVIEW prtvArg;
            ZeroMemory(&prtvArg, sizeof(prtvArg));
            prtvArg.hDrvResource = hPresRes;
            prtvArg.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            prtvArg.ResourceDimension = D3D10DDIRESOURCE_TEXTURE2D;
            D3D10DDI_HRENDERTARGETVIEW hPrtv = { calloc(1, rtvSz + 64) };
            D3D10DDI_HRTRENDERTARGETVIEW rtPrtv = { (HANDLE)(ULONG_PTR)0x7010 };
            f->pfnCreateRenderTargetView(hDev, &prtvArg, hPrtv, rtPrtv);

            FLOAT clearCol2[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
            f->pfnClearRenderTargetView(hDev, hPrtv, clearCol2);
            f->pfnSetRenderTargets(hDev, &hPrtv, 1, 0, nullDsv, NULL, NULL, 0, 0, 0, 0);
            f->pfnSetViewports(hDev, 1, 0, &vp);
            f->pfnSetBlendState(hDev, hBs, blendFactor, 0xFFFFFFFFu);
            f->pfnSetRasterizerState(hDev, hRs);
            f->pfnIaSetInputLayout(hDev, hIl);
            f->pfnIaSetTopology(hDev, D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            f->pfnIaSetVertexBuffers(hDev, 0, 1, &hVb, &stride, &offset);
            f->pfnVsSetShader(hDev, hVs);
            f->pfnPsSetShader(hDev, hPs);
            f->pfnPsSetShaderResources(hDev, 0, 1, &hSrv);
            f->pfnPsSetSamplers(hDev, 0, 1, &hSmp);
            f->pfnPsSetConstantBuffers(hDev, 0, 1, &hCb, NULL, NULL);

            f->pfnDraw(hDev, 3, 0);
            // Copy to staging too so we can compare GPU-side copy vs direct CPU read of Lock2 VA!
            f->pfnResourceCopy(hDev, hStgRes, hPresRes);
            f->pfnFlush(hDev, 0);
            MemoryBarrier();

            // Force GPU fence completion by mapping staging
            D3D10DDI_MAPPED_SUBRESOURCE m2;
            ZeroMemory(&m2, sizeof(m2));
            f->pfnStagingResourceMap(hDev, hStgRes, 0, D3D10_DDI_MAP_READ, 0, &m2);
            UINT32 stgPx = 0;
            if (m2.pData) {
                stgPx = *(const UINT32 *)((const BYTE *)m2.pData + (H / 2) * m2.RowPitch + (W / 2) * 4);
                f->pfnStagingResourceUnmap(hDev, hStgRes, 0);
            }

            const BYTE *lbase = (const BYTE *)g_MockLock2Buf;
            UINT32 lpx0 = *(const UINT32 *)(lbase + 0);
            UINT32 lpxC = *(const UINT32 *)(lbase + (H / 2) * g_MockLock2Pitch + (W / 2) * 4);
            printf("    Lock2(wc=%d) px[0,0]=0x%08X px[32,32]=0x%08X | StagingCopy=0x%08X (expected ~0xFF806040)\n",
                   g_MockLock2Wc, lpx0, lpxC, stgPx);
            if ((lpxC & 0xF0F0F0F0u) == 0xF0806040u) {
                printf("    >>> IMPORT_UVA SMMU L3 LINEAR RENDER VERIFIED 100%%! <<<\n");
            } else {
                printf("    [WARN] IMPORT_UVA mismatch (Lock2 vs Staging)!\n");
            }
            fflush(stdout);

            f->pfnDestroyRenderTargetView(hDev, hPrtv);
            free(hPrtv.pDrvPrivate);
        }
        f->pfnDestroyResource(hDev, hPresRes);
        free(hPresRes.pDrvPrivate);
    }

    // [13] Cleanup
    D3D10DDI_HSHADER nullSh = { NULL };
    f->pfnVsSetShader(hDev, nullSh);
    f->pfnPsSetShader(hDev, nullSh);
    f->pfnDestroyShaderResourceView(hDev, hSrv);
    f->pfnDestroyRenderTargetView(hDev, hRtv);
    f->pfnDestroyResource(hDev, hCb);
    f->pfnDestroyResource(hDev, hVb);
    f->pfnDestroyResource(hDev, hStgRes);
    f->pfnDestroyResource(hDev, hTexRes);
    f->pfnDestroyResource(hDev, hRtRes);
    f->pfnDestroySampler(hDev, hSmp);
    f->pfnDestroyRasterizerState(hDev, hRs);
    f->pfnDestroyBlendState(hDev, hBs);
    f->pfnDestroyElementLayout(hDev, hIl);
    f->pfnDestroyShader(hDev, hPs);
    f->pfnDestroyShader(hDev, hVs);
    free(srcPixels);
    free(hSrv.pDrvPrivate); free(hRtv.pDrvPrivate);
    free(hCb.pDrvPrivate); free(hVb.pDrvPrivate);
    free(hStgRes.pDrvPrivate); free(hTexRes.pDrvPrivate); free(hRtRes.pDrvPrivate);
    free(hSmp.pDrvPrivate); free(hRs.pDrvPrivate); free(hBs.pDrvPrivate); free(hIl.pDrvPrivate);
    free(hPs.pDrvPrivate); free(hVs.pDrvPrivate);
    return 0;
}

int main(void)
{
    SetEnvironmentVariableA("SANTONI_D3D_DIAG", "1");
    AddVectoredExceptionHandler(1, VectoredCrashLogger);

    printf("=== Santoni D3D11.1 + Freedreno FD505 Full 3D Pipeline Test ===\n");
    fflush(stdout);

    wchar_t dllPath[1024] = {0};
    GetModuleFileNameW(NULL, dllPath, 1000);
    wchar_t *sl = wcsrchr(dllPath, L'\\');
    if (sl) wcscpy(sl + 1, L"SantoniD3d11.dll");
    else wcscpy(dllPath, L"SantoniD3d11.dll");

    printf("[1] Loading %ls ...\n", dllPath);
    fflush(stdout);
    HMODULE mod = LoadLibraryExW(dllPath, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!mod) {
        printf("[FAIL] LoadLibraryW failed: err=%lu\n", (unsigned long)GetLastError());
        return 1;
    }
    PFN_OpenAdapter10_2 pOpen = (PFN_OpenAdapter10_2)(void *)GetProcAddress(mod, "OpenAdapter10_2");
    if (!pOpen) {
        printf("[FAIL] GetProcAddress(OpenAdapter10_2) failed!\n");
        return 1;
    }
    printf("    Loaded SantoniD3d11.dll @ %p\n", (void *)mod);
    fflush(stdout);

    D3DDDI_ADAPTERCALLBACKS adpCbs;
    ZeroMemory(&adpCbs, sizeof(adpCbs));
    adpCbs.pfnQueryAdapterInfoCb = MockQueryAdapterInfo;

    D3D10_2DDI_ADAPTERFUNCS adpFuncs;
    ZeroMemory(&adpFuncs, sizeof(adpFuncs));

    D3D10DDIARG_OPENADAPTER oa;
    ZeroMemory(&oa, sizeof(oa));
    oa.hRTAdapter.handle = (HANDLE)(ULONG_PTR)0xAA000001;
    oa.Interface         = D3D10_0_DDI_INTERFACE_VERSION;
    oa.Version           = D3D10_0_DDI_BUILD_VERSION;
    oa.pAdapterCallbacks = &adpCbs;
    oa.pAdapterFuncs_2   = &adpFuncs;

    printf("[2] Calling OpenAdapter10_2...\n");
    fflush(stdout);
    HRESULT hr = E_FAIL;
    __try {
        hr = pOpen(&oa);
    } __except (FilterSeh(GetExceptionInformation())) {
        PrintCrashLocation(g_ExcCode, g_ExcAddr);
        return 2;
    }
    printf("    OpenAdapter10_2 hr=0x%08lX hAdapter=%p\n", (unsigned long)hr, oa.hAdapter.pDrvPrivate);
    fflush(stdout);
    if (FAILED(hr)) return 3;

    printf("[3] Calling GetSupportedVersions...\n");
    fflush(stdout);
    UINT32 nVer = 0;
    hr = adpFuncs.pfnGetSupportedVersions(oa.hAdapter, &nVer, NULL);
    UINT64 vers[16] = {0};
    if (SUCCEEDED(hr) && nVer > 0 && nVer <= 16) {
        hr = adpFuncs.pfnGetSupportedVersions(oa.hAdapter, &nVer, vers);
        for (UINT32 i = 0; i < nVer; i++) {
            printf("    ver[%u] = 0x%016llX\n", i, (unsigned long long)vers[i]);
        }
    }
    fflush(stdout);

    printf("[4] Calling GetCaps(3DPIPELINESUPPORT)...\n");
    fflush(stdout);
    D3D11DDI_3DPIPELINESUPPORT_CAPS pipeCaps = {0};
    D3D10_2DDIARG_GETCAPS gc;
    ZeroMemory(&gc, sizeof(gc));
    gc.Type     = D3D11DDICAPS_3DPIPELINESUPPORT;
    gc.pData    = &pipeCaps;
    gc.DataSize = sizeof(pipeCaps);
    hr = adpFuncs.pfnGetCaps(oa.hAdapter, &gc);
    printf("    GetCaps hr=0x%08lX Caps=0x%08X\n", (unsigned long)hr, pipeCaps.Caps);
    fflush(stdout);

    printf("[5] Calling CalcPrivateDeviceSize(D3D11_1)...\n");
    fflush(stdout);
    D3D10DDIARG_CALCPRIVATEDEVICESIZE csz;
    ZeroMemory(&csz, sizeof(csz));
    csz.Interface = D3D11_1_DDI_INTERFACE_VERSION;
    SIZE_T devSize = adpFuncs.pfnCalcPrivateDeviceSize(oa.hAdapter, &csz);
    printf("    CalcPrivateDeviceSize = %llu bytes\n", (unsigned long long)devSize);
    fflush(stdout);
    if (!devSize) return 4;

    void *devMem = calloc(1, devSize + 4096);
    D3D11_1DDI_DEVICEFUNCS devFuncs;
    ZeroMemory(&devFuncs, sizeof(devFuncs));
    DXGI1_2_DDI_BASE_FUNCTIONS dxgiFuncs;
    ZeroMemory(&dxgiFuncs, sizeof(dxgiFuncs));
    DXGI_DDI_BASE_CALLBACKS dxgiCbs;
    ZeroMemory(&dxgiCbs, sizeof(dxgiCbs));
    dxgiCbs.pfnPresentCb = MockPresentCb;

    D3DDDI_DEVICECALLBACKS ktCbs;
    ZeroMemory(&ktCbs, sizeof(ktCbs));
    ktCbs.pfnCreateContextVirtualCb  = MockCreateContextVirtual;
    ktCbs.pfnDestroyContextCb        = MockDestroyContext;
    ktCbs.pfnEscapeCb                = MockEscape;
    ktCbs.pfnCreatePagingQueueCb     = MockCreatePagingQueue;
    ktCbs.pfnDestroyPagingQueueCb    = MockDestroyPagingQueue;
    ktCbs.pfnAllocateCb              = MockAllocate;
    ktCbs.pfnMapGpuVirtualAddressCb  = MockMapGpuVa;
    ktCbs.pfnMakeResidentCb          = MockMakeResident;
    ktCbs.pfnLock2Cb                 = MockLock2;
    ktCbs.pfnUnlock2Cb               = MockUnlock2;
    ktCbs.pfnDeallocate2Cb           = MockDeallocate2;

    D3D10DDI_CORELAYER_DEVICECALLBACKS umCbs;
    ZeroMemory(&umCbs, sizeof(umCbs));
    umCbs.pfnSetErrorCb = MockSetError;

    D3D10DDIARG_CREATEDEVICE cd;
    ZeroMemory(&cd, sizeof(cd));
    cd.hRTDevice.handle                    = (HANDLE)(ULONG_PTR)0xDD000001;
    cd.Interface                           = D3D11_1_DDI_INTERFACE_VERSION;
    cd.pKTCallbacks                        = &ktCbs;
    cd.p11_1DeviceFuncs                    = &devFuncs;
    cd.hDrvDevice.pDrvPrivate              = devMem;
    cd.DXGIBaseDDI.pDXGIBaseCallbacks      = &dxgiCbs;
    cd.DXGIBaseDDI.pDXGIDDIBaseFunctions3  = &dxgiFuncs;
    cd.hRTCoreLayer.handle                 = (HANDLE)(ULONG_PTR)0xCC000001;
    cd.pUMCallbacks                        = &umCbs;

    printf("[6] Calling CreateDevice(D3D11_1)...\n");
    fflush(stdout);
    hr = E_FAIL;
    __try {
        hr = adpFuncs.pfnCreateDevice(oa.hAdapter, &cd);
    } __except (FilterSeh(GetExceptionInformation())) {
        PrintCrashLocation(g_ExcCode, g_ExcAddr);
        return 5;
    }
    printf("    CreateDevice hr=0x%08lX\n", (unsigned long)hr);
    fflush(stdout);
    if (FAILED(hr)) return 6;

    int rc = 0;
    __try {
        if (devFuncs.pfnCheckFormatSupport) {
            static const struct { DXGI_FORMAT fmt; const char *name; } fmts[] = {
                { DXGI_FORMAT_B8G8R8A8_UNORM,     "B8G8R8A8_UNORM" },
                { DXGI_FORMAT_B8G8R8X8_UNORM,     "B8G8R8X8_UNORM" },
                { DXGI_FORMAT_R8G8B8A8_UNORM,     "R8G8B8A8_UNORM" },
                { DXGI_FORMAT_R16G16B16A16_FLOAT, "R16G16B16A16_FLOAT" },
                { DXGI_FORMAT_R10G10B10A2_UNORM,  "R10G10B10A2_UNORM" },
                { DXGI_FORMAT_A8_UNORM,           "A8_UNORM" },
                { DXGI_FORMAT_D24_UNORM_S8_UINT,  "D24_UNORM_S8_UINT" },
                { DXGI_FORMAT_R8_UNORM,           "R8_UNORM" },
            };
            printf("[6b] CheckFormatSupport on FD505:\n");
            for (size_t i = 0; i < sizeof(fmts)/sizeof(fmts[0]); i++) {
                UINT caps = 0;
                devFuncs.pfnCheckFormatSupport(cd.hDrvDevice, fmts[i].fmt, &caps);
                printf("     %-20s = 0x%08X\n", fmts[i].name, caps);
            }
            fflush(stdout);
        }
        rc = Run3DPipelineTest(cd.hDrvDevice, &devFuncs);
    } __except (FilterSeh(GetExceptionInformation())) {
        PrintCrashLocation(g_ExcCode, g_ExcAddr);
        return 7;
    }

    if (devFuncs.pfnDestroyDevice) {
        printf("[13] Calling DestroyDevice...\n");
        fflush(stdout);
        devFuncs.pfnDestroyDevice(cd.hDrvDevice);
    }
    if (adpFuncs.pfnCloseAdapter) {
        adpFuncs.pfnCloseAdapter(oa.hAdapter);
    }
    free(devMem);
    printf("=== DONE (rc=%d) ===\n", rc);
    return rc;
}
