//
// d3d11_diag.c — Live Direct3D 11 Hardware Adapter Diagnostic for Santoni Adreno 505
// Enumerates DXGI adapters and attempts D3D11CreateDevice directly on each adapter,
// printing exact Feature Level & HRESULT so we can diagnose D3D11 UMD loading live!
//

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi.h>
#include <d3d11.h>
#include <stdio.h>

int main(void)
{
    printf("=== Santoni Adreno 505 Direct3D 11 / DXGI Diagnostic ===\n");

    IDXGIFactory1 *factory = NULL;
    HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
    if (FAILED(hr) || !factory) {
        printf("[FAIL] CreateDXGIFactory1 hr=0x%08lX\n", (unsigned long)hr);
        return 1;
    }

    for (UINT i = 0; ; i++) {
        IDXGIAdapter1 *adapter = NULL;
        hr = factory->lpVtbl->EnumAdapters1(factory, i, &adapter);
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(hr) || !adapter) continue;

        DXGI_ADAPTER_DESC1 desc;
        ZeroMemory(&desc, sizeof(desc));
        adapter->lpVtbl->GetDesc1(adapter, &desc);
        printf("\nAdapter [%u]: %ls\n", i, desc.Description);
        printf("  Vendor=0x%04X Device=0x%04X Flags=0x%X DedicatedVRAM=%lluMB SharedSys=%lluMB\n",
               desc.VendorId, desc.DeviceId, desc.Flags,
               (unsigned long long)(desc.DedicatedVideoMemory / (1024ULL * 1024ULL)),
               (unsigned long long)(desc.SharedSystemMemory / (1024ULL * 1024ULL)));

        static const D3D_FEATURE_LEVEL levels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };
        D3D_FEATURE_LEVEL outLevel = 0;
        ID3D11Device *dev = NULL;
        ID3D11DeviceContext *ctx = NULL;

        hr = D3D11CreateDevice(
            (IDXGIAdapter *)adapter,
            D3D_DRIVER_TYPE_UNKNOWN,
            NULL,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels, 4,
            D3D11_SDK_VERSION,
            &dev, &outLevel, &ctx);

        if (SUCCEEDED(hr) && dev) {
            printf("  [PASS] D3D11CreateDevice SUCCEEDED! FeatureLevel=0x%X\n", (unsigned)outLevel);
            if (ctx) ctx->lpVtbl->Release(ctx);
            dev->lpVtbl->Release(dev);
        } else {
            printf("  [FAIL] D3D11CreateDevice FAILED! hr=0x%08lX\n", (unsigned long)hr);
        }

        adapter->lpVtbl->Release(adapter);
    }

    factory->lpVtbl->Release(factory);
    return 0;
}
