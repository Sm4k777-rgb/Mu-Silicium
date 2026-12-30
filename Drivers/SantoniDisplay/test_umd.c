//
// test_umd.c — Standalone ARM64 D3D11.1 UMD CreateDevice Diagnostic (No Reboot Needed!)
// Loads sibling SantoniD3d11.dll -> SantoniD3d10.dll directly on the KMDOD desktop,
// enables SANTONI_D3D_DIAG=1, and calls OpenAdapter10_2 -> GetSupportedVersions ->
// GetCaps(3DPIPELINESUPPORT) -> CalcPrivateDeviceSize -> CreateDevice inside SEH,
// printing exact stage trace, HRESULT, or crash module+RVA!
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

static HRESULT APIENTRY MockQueryAdapterInfo(HANDLE hAdapter, CONST D3DDDICB_QUERYADAPTERINFO *pData)
{
    (void)hAdapter;
    if (pData && pData->pPrivateDriverData && pData->PrivateDriverDataSize) {
        if (pData->PrivateDriverDataSize >= 0x1000 && pData->PrivateDriverDataSize < 0x1020) {
            printf("  [QAI StageBit] bit=%u\n", (unsigned)(pData->PrivateDriverDataSize - 0x1000));
            fflush(stdout);
        }
        memset(pData->pPrivateDriverData, 0, pData->PrivateDriverDataSize);
    }
    return S_OK;
}

static HRESULT APIENTRY MockCreateContextVirtual(HANDLE hDevice, D3DDDICB_CREATECONTEXTVIRTUAL *pData)
{
    (void)hDevice;
    printf("  [KT] pfnCreateContextVirtualCb called (EngineAffinity=0x%X)\n",
           pData ? pData->EngineAffinity : 0);
    fflush(stdout);
    if (pData) pData->hContext = (HANDLE)(ULONG_PTR)0x12340001;
    return S_OK;
}

static HRESULT APIENTRY MockDestroyContext(HANDLE hDevice, CONST D3DDDICB_DESTROYCONTEXT *pData)
{
    (void)hDevice; (void)pData;
    printf("  [KT] pfnDestroyContextCb called\n");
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

static void APIENTRY MockSetError(D3D10DDI_HRTCORELAYER hCore, HRESULT hr)
{
    (void)hCore;
    printf("  [UM] pfnSetErrorCb hr=0x%08lX\n", (unsigned long)hr);
    fflush(stdout);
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
            c == EXCEPTION_STACK_OVERFLOW || c == 0xC0000409 /* FAST_FAIL */) {
            PrintCrashLocation(c, ep->ExceptionRecord->ExceptionAddress);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

int main(void)
{
    SetEnvironmentVariableA("SANTONI_D3D_DIAG", "1");
    AddVectoredExceptionHandler(1, VectoredCrashLogger);

    printf("=== Santoni D3D11.1 + Freedreno UMD Live CreateDevice Test ===\n");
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
    printf("    Count hr=0x%08lX nVer=%u\n", (unsigned long)hr, nVer);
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
    csz.Version   = 0;
    csz.Flags     = 0;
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
    ktCbs.pfnCreateContextVirtualCb = MockCreateContextVirtual;
    ktCbs.pfnDestroyContextCb       = MockDestroyContext;
    ktCbs.pfnEscapeCb               = MockEscape;

    D3D10DDI_CORELAYER_DEVICECALLBACKS umCbs;
    ZeroMemory(&umCbs, sizeof(umCbs));
    umCbs.pfnSetErrorCb = MockSetError;

    D3D10DDIARG_CREATEDEVICE cd;
    ZeroMemory(&cd, sizeof(cd));
    cd.hRTDevice.handle                    = (HANDLE)(ULONG_PTR)0xDD000001;
    cd.Interface                           = D3D11_1_DDI_INTERFACE_VERSION;
    cd.Version                             = 0;
    cd.pKTCallbacks                        = &ktCbs;
    cd.p11_1DeviceFuncs                    = &devFuncs;
    cd.hDrvDevice.pDrvPrivate              = devMem;
    cd.DXGIBaseDDI.pDXGIBaseCallbacks      = &dxgiCbs;
    cd.DXGIBaseDDI.pDXGIDDIBaseFunctions3  = &dxgiFuncs;
    cd.hRTCoreLayer.handle                 = (HANDLE)(ULONG_PTR)0xCC000001;
    cd.pUMCallbacks                        = &umCbs;
    cd.Flags                               = 0;

    printf("[6] Calling CreateDevice(D3D11_1)...\n");
    fflush(stdout);
    hr = E_FAIL;
    __try {
        hr = adpFuncs.pfnCreateDevice(oa.hAdapter, &cd);
    } __except (FilterSeh(GetExceptionInformation())) {
        PrintCrashLocation(g_ExcCode, g_ExcAddr);
        return 5;
    }
    printf("    CreateDevice hr=0x%08lX pfnDraw=%p pfnPresent=%p\n",
           (unsigned long)hr, (void *)devFuncs.pfnDraw, (void *)dxgiFuncs.pfnPresent);
    fflush(stdout);

    if (SUCCEEDED(hr) && devFuncs.pfnCheckFormatSupport) {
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

    if (SUCCEEDED(hr) && devFuncs.pfnDestroyDevice) {
        printf("[7] Calling DestroyDevice...\n");
        fflush(stdout);
        devFuncs.pfnDestroyDevice(cd.hDrvDevice);
    }
    if (adpFuncs.pfnCloseAdapter) {
        adpFuncs.pfnCloseAdapter(oa.hAdapter);
    }
    free(devMem);
    printf("=== DONE ===\n");
    return SUCCEEDED(hr) ? 0 : 6;
}
