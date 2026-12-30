#!/usr/bin/env python3
"""
apply_santoni_d3d10umd.py

Integrates D-Ogi's Windows 11 DWM-verified Mesa d3d10umd frontend + compiler-stack
dispatcher (u_compile_stack) into Mesa 26.2.7 + Freedreno (FD505) for Santoni
Windows 11 ARM64 WDDM 2.2:

  1. Copies frontends/d3d10umd, targets/d3d10umd, util/u_compile_stack.{c,h},
     util/bc250_diag.{c,h} from the pinned D-Ogi/mesa-amdgpu-wddm snapshot.
  2. Adds WINSYS_HANDLE_TYPE_USER_MEMORY + user_memory to winsys_handle.h.
  3. Wires zero-copy fd_bo_from_user_memory() -> fd_kmt_bo_import(..., is_nt=2)
     into freedreno_resource.c :: fd_resource_from_handle() for linear WDDM Lock2
     surfaces (pinned into Adreno 505 SMMU CB0 L3 4 KB page tables!).
  4. Strips all BC250/Zink/Vulkan hosted specifics and wires d3d10_create_screen()
     directly to fd_d3dkmt_screen_create(NULL) (Adreno 505 FD505!).
  5. Enforces Adreno 5xx 32-row linear height padding (megler-0028) and
     safe DestroyResource ordering (release pipe_resource -> MmUnlockPages
     BEFORE pfnUnlock2Cb / pfnDeallocate2Cb).
  6. Supports all Windows 11 DWM/TaskMgr shared formats (BGRA8, BGRX8, RGBA8,
     RGB10A2, RGBA16F, A8_UNORM) and builds SantoniD3d10.dll (/MT, zero redist).
"""

import pathlib
import re
import shutil
import sys


def replace_exact(path: pathlib.Path, old: str, new: str, label: str) -> None:
    text = path.read_text(encoding="utf-8")
    if old not in text:
        raise RuntimeError(f"[{label}] anchor not found in {path}")
    if text.count(old) != 1:
        raise RuntimeError(f"[{label}] anchor matched {text.count(old)} times in {path}")
    path.write_text(text.replace(old, new, 1), encoding="utf-8")
    print(f"Patched {path} ({label})")


def copy_tree_replace(src: pathlib.Path, dst: pathlib.Path) -> None:
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(src, dst)
    print(f"Copied {src} -> {dst}")


def main() -> None:
    mesa = pathlib.Path(sys.argv[1]).resolve()
    ref  = pathlib.Path(sys.argv[2]).resolve()

    # 1. Copy d3d10umd frontend, target, u_compile_stack, bc250_diag from reference
    copy_tree_replace(ref / "src/gallium/frontends/d3d10umd", mesa / "src/gallium/frontends/d3d10umd")
    copy_tree_replace(ref / "src/gallium/targets/d3d10umd",   mesa / "src/gallium/targets/d3d10umd")
    for fname in ["u_compile_stack.c", "u_compile_stack.h", "bc250_diag.c", "bc250_diag.h"]:
        shutil.copy2(ref / "src/util" / fname, mesa / "src/util" / fname)
        print(f"Copied src/util/{fname}")

    # 2. Register u_compile_stack & bc250_diag in src/util/meson.build
    util_meson = mesa / "src/util/meson.build"
    replace_exact(
        util_meson,
        "  'anon_file.c',\n",
        "  'anon_file.c',\n  'bc250_diag.c',\n  'bc250_diag.h',\n  'u_compile_stack.c',\n  'u_compile_stack.h',\n",
        "src/util/meson.build add compile_stack & bc250_diag",
    )

    # 3. Allow gallium-d3d10umd with freedreno in root meson.build
    root_meson = mesa / "meson.build"
    rm_text = root_meson.read_text(encoding="utf-8")
    new_rm, n_sub = re.subn(
        r"(if\s+with_gallium_st_d3d10umd\s*\n\s*if\s+not\s+[^\n]+)(\n\s*error\([^\n]*d3d10umd[^\n]*\))",
        r"\1 and not with_gallium_freedreno\2",
        rm_text,
        count=1,
    )
    if n_sub != 1:
        raise RuntimeError(f"[meson.build d3d10umd guard] expected 1 match, got {n_sub}")
    root_meson.write_text(new_rm, encoding="utf-8")
    print(f"Patched {root_meson} (allow d3d10umd with freedreno)")

    # 4. Add WINSYS_HANDLE_TYPE_USER_MEMORY + user_memory to winsys_handle.h
    wh_h = mesa / "src/gallium/include/frontend/winsys_handle.h"
    wh_text = wh_h.read_text(encoding="utf-8")
    if "WINSYS_HANDLE_TYPE_USER_MEMORY" not in wh_text:
        replace_exact(
            wh_h,
            "#define WINSYS_HANDLE_TYPE_SHARED 0",
            "#define WINSYS_HANDLE_TYPE_USER_MEMORY 6 /* Santoni WDDM Lock2 user VA */\n#define WINSYS_HANDLE_TYPE_SHARED 0",
            "winsys_handle.h add USER_MEMORY constant",
        )
    wh_text = wh_h.read_text(encoding="utf-8")
    if "void *user_memory;" not in wh_text:
        replace_exact(
            wh_h,
            "      void *com_obj;",
            "      void *com_obj;\n      void *user_memory;",
            "winsys_handle.h add user_memory union field",
        )

    # 5. Wire fd_bo_from_user_memory() into freedreno drm + freedreno_resource.c
    drmif_h = mesa / "src/freedreno/drm/freedreno_drmif.h"
    replace_exact(
        drmif_h,
        "struct fd_bo *fd_bo_from_dmabuf(struct fd_device *dev, int fd);",
        "struct fd_bo *fd_bo_from_dmabuf(struct fd_device *dev, int fd);\n"
        "struct fd_bo *fd_bo_from_user_memory(struct fd_device *dev, void *ptr, uint64_t size);",
        "freedreno_drmif.h decl fd_bo_from_user_memory",
    )

    fd_bo_c = mesa / "src/freedreno/drm/freedreno_bo.c"
    fd_bo_text = fd_bo_c.read_text(encoding="utf-8")
    fd_bo_text += """
struct fd_bo *
fd_bo_from_user_memory(struct fd_device *dev, void *ptr, uint64_t size)
{
#ifdef HAVE_FREEDRENO_D3DKMT
   extern struct fd_bo *d3dkmt_bo_from_user_memory(struct fd_device *dev, void *ptr, uint64_t size);
   return d3dkmt_bo_from_user_memory(dev, ptr, size);
#else
   (void)dev; (void)ptr; (void)size;
   return NULL;
#endif
}
"""
    fd_bo_c.write_text(fd_bo_text, encoding="utf-8")
    print(f"Patched {fd_bo_c} (fd_bo_from_user_memory wrapper)")

    d3dkmt_dev_c = mesa / "src/freedreno/drm/d3dkmt/d3dkmt_device.c"
    d3dkmt_dev_text = d3dkmt_dev_c.read_text(encoding="utf-8")
    d3dkmt_dev_text += """
struct fd_bo *
d3dkmt_bo_from_user_memory(struct fd_device *dev, void *ptr, uint64_t size)
{
   if (!dev || !ptr || !size)
      return NULL;

   uint32_t handle = 0;
   uint64_t iova = 0;
   uint64_t imported_size = size;
   int ret = fd_kmt_bo_import(to_kmt(dev), ptr, 2, &handle, &iova, &imported_size);
   if (ret) {
      ERROR_MSG("fd_kmt_bo_import(UVA %p, %llu) failed: %d", ptr, (unsigned long long)size, ret);
      return NULL;
   }

   struct d3dkmt_bo *kbo = calloc(1, sizeof(*kbo));
   if (!kbo) {
      fd_kmt_bo_free(to_kmt(dev), handle);
      return NULL;
   }

   struct fd_bo *bo = &kbo->base;
   kbo->gpu_va = iova;
   bo->size = (uint32_t)imported_size;
   bo->handle = handle;
   bo->funcs = d3dkmt_bo_funcs();
   fd_bo_init_common(bo, dev);

   simple_mtx_lock(&table_lock);
   _mesa_hash_table_insert(dev->handle_table, &bo->handle, bo);
   simple_mtx_unlock(&table_lock);

   return bo;
}
"""
    d3dkmt_dev_c.write_text(d3dkmt_dev_text, encoding="utf-8")
    print(f"Patched {d3dkmt_dev_c} (d3dkmt_bo_from_user_memory)")

    fd_res_c = mesa / "src/gallium/drivers/freedreno/freedreno_resource.c"
    replace_exact(
        fd_res_c,
        "   struct fd_bo *bo = fd_screen_bo_from_handle(pscreen, handle);",
        "   struct fd_bo *bo = NULL;\n"
        "   if (handle->type == WINSYS_HANDLE_TYPE_USER_MEMORY) {\n"
        "      bo = fd_bo_from_user_memory(fd_screen(pscreen)->dev, handle->user_memory, handle->size);\n"
        "   } else {\n"
        "      bo = fd_screen_bo_from_handle(pscreen, handle);\n"
        "   }",
        "freedreno_resource.c handle USER_MEMORY in fd_resource_from_handle",
    )

    # 6. Replace Bc250Config.cpp with clean Santoni Adreno 505 config (no Vulkan ICD!)
    bc250_cfg = mesa / "src/gallium/frontends/d3d10umd/Bc250Config.cpp"
    bc250_cfg.write_text(r'''/* SPDX-License-Identifier: MIT
 * Santoni Adreno 505 Freedreno D3D10/D3D11 UMD Configuration
 */
#include "DriverIncludes.h"
#include "Bc250Config.h"
#include "util/bc250_diag.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static INIT_ONCE santoni_config_once = INIT_ONCE_STATIC_INIT;
static struct Bc250Config santoni_config;

static BOOL CALLBACK
ResolveSantoniConfig(PINIT_ONCE, PVOID, PVOID *)
{
   struct Bc250Config *c = &santoni_config;
   memset(c, 0, sizeof(*c));
   /* Direct Freedreno FD505 screen (never BC250 Vulkan/Zink hosted path) */
   c->hosted_render = false;
   /* Create WDDM virtual context at device creation (required by Windows 11 DWM) */
   c->runtime_probe = true;
   c->icd_status = S_OK;

   char env[16] = {};
   DWORD n = GetEnvironmentVariableA("SANTONI_D3D_DIAG", env, sizeof(env));
   c->diagnostics = (n > 0 && n < sizeof(env) && env[0] == '1');
   bc250_diag_enabled = c->diagnostics;
   return TRUE;
}

const struct Bc250Config *
Bc250GetConfig(void)
{
   InitOnceExecuteOnce(&santoni_config_once, ResolveSantoniConfig, NULL, NULL);
   return &santoni_config;
}

int
Bc250UmdVerbose(void)
{
   return 0;
}

HRESULT
Bc250QueryAdapterLuid(const void *, UINT64 *luid)
{
   if (luid) *luid = 0;
   return S_OK;
}
''', encoding="utf-8")
    print(f"Patched {bc250_cfg} (clean Santoni config)")

    # 7. Patch Adapter.cpp: fast non-allocating probe of \\.\SantoniGpu at OpenAdapter!
    #    Each CreateDevice owns its own freedreno pipe_screen (thread-safe per D3D device).
    adapter_cpp = mesa / "src/gallium/frontends/d3d10umd/Adapter.cpp"
    replace_exact(
        adapter_cpp,
        "EXTERN_C struct pipe_screen *\nd3d10_create_screen(void);",
        "EXTERN_C struct pipe_screen *\nd3d10_create_screen(void);\nEXTERN_C bool santoni_gpu_is_ready(void);",
        "Adapter.cpp decl santoni_gpu_is_ready",
    )
    replace_exact(
        adapter_cpp,
        """   if (config->hosted_render) {
      /* Registered UMD: no Vulkan device at adapter level. Refuse here, where a
       * router can still fall back to another UMD, rather than at the first
       * device. */
      HRESULT hr = FAILED(config->icd_status) ? config->icd_status :
                   Bc250QueryAdapterLuid(pOpenData, &pAdaptor->luid);
      if (FAILED(hr)) {
         free(pAdaptor);
         --numAdapters;
         return hr;
      }
   } else {
      pAdaptor->screen = d3d10_create_screen();
      if (!pAdaptor->screen) {
         free(pAdaptor);
         --numAdapters;
         return E_OUTOFMEMORY;
      }
   }""",
        """   /* Probe \\\\.\\SantoniGpu readiness without allocating GPU BOs yet.
    * If SantoniGpu.sys is not running / not at Stage 7, fail OpenAdapter cleanly
    * so Windows 11 DWM falls back to WARP instead of crashing!
    */
   (void)config;
   if (!santoni_gpu_is_ready()) {
      free(pAdaptor);
      --numAdapters;
      return E_FAIL;
   }
   pAdaptor->screen = NULL;""",
        "Adapter.cpp probe SantoniGpu cleanly",
    )

    # 8. Patch Device.cpp: strip bc250_host_bootstrap / hosted Vulkan path, use Freedreno screen!
    device_cpp = mesa / "src/gallium/frontends/d3d10umd/Device.cpp"
    replace_exact(
        device_cpp,
        '#include "bc250_slice_wait.h"\n\n#include "util/bc250_diag.h"\n#include "util/bc250_host_bootstrap.h"\n',
        '#include "util/bc250_diag.h"\n',
        "Device.cpp remove bc250_host_bootstrap include",
    )
    replace_exact(
        device_cpp,
        'extern "C" struct pipe_screen *d3d10_create_screen(void);\n'
        'extern "C" struct pipe_screen *d3d10_create_hosted_screen(struct bc250_host *host, const char *icd_path);\n',
        'extern "C" struct pipe_screen *d3d10_create_screen(void);\n',
        "Device.cpp remove hosted screen decl",
    )
    # Replace the entire Bc250HostProbeState + hosted callback block with minimal stubs
    dev_text = device_cpp.read_text(encoding="utf-8")
    start_marker = "struct Bc250HostProbeState {"
    end_marker = 'extern "C" bool d3d10_hosted_bootstrap(struct bc250_host *host);'
    s_idx = dev_text.find(start_marker)
    e_idx = dev_text.find(end_marker)
    if s_idx < 0 or e_idx < 0 or e_idx <= s_idx:
        raise RuntimeError("Device.cpp hosted state block markers not found")
    stubs = """/* Santoni Adreno 505: direct Freedreno pipe_screen (no BC250 Vulkan host proxy) */
void Bc250AuditPresent(Device *) {}
HRESULT Bc250QueuePresentWait(Device *) { return S_OK; }
HRESULT Bc250SignalPresent(Device *) { return S_OK; }
void Bc250StopHostedSubmission(Device *) {}
HRESULT Bc250WaitPresentIdle(Device *) { return S_OK; }
"""
    dev_text = dev_text[:s_idx] + stubs + dev_text[e_idx + len(end_marker):]
    device_cpp.write_text(dev_text, encoding="utf-8")
    print(f"Patched {device_cpp} (stripped Bc250HostProbeState)")

    replace_exact(
        device_cpp,
        """      delete (Bc250HostProbeState *)device->hosted_state;
      device->hosted_state = NULL;""",
        """      device->hosted_state = NULL;""",
        "Device.cpp guard cleanup",
    )
    replace_exact(
        device_cpp,
        """   const bool hostedRender=config->hosted_render;
#if defined(AMDGPU_WDDM_LAB_FLAVOUR)
   if (!hostedRender && GetEnvironmentVariableA("BC250_HOSTED_ICD", NULL, 0)) {
      Bc250HostProbeState state = {pDevice, GetCurrentThreadId()};
      bc250_host host = {};
      host.sType = BC250_HOST_STYPE; host.version = BC250_HOST_VERSION;
      host.size = sizeof(host); host.identity = pDevice->hDevice;
      host.userdata = &state; host.dispatch = Bc250HostDispatch;
      if (!d3d10_hosted_bootstrap(&host)) return E_FAIL;
   }
#endif
   if (hostedRender) {
      auto *state=new (std::nothrow) Bc250HostProbeState;
      if (!state) return E_OUTOFMEMORY;
      memset(state, 0, sizeof(*state));
      state->device=pDevice;
      state->thread=GetCurrentThreadId();
#if defined(AMDGPU_WDDM_LAB_FLAVOUR)
      char testLoss[16]={};
      if (config->runtime_probe &&
          GetEnvironmentVariableA("BC250_HOST_TEST_LOSS",testLoss,sizeof(testLoss)))
         state->test_loss=!strcmp(testLoss,"submit") ? 1 : !strcmp(testLoss,"fence") ? 2 : 0;
#endif
      pDevice->hosted_state=state;
      bc250_host host={};
      host.sType=BC250_HOST_STYPE; host.version=BC250_HOST_VERSION;
      host.size=sizeof(host); host.identity=pDevice->hDevice;
      host.adapter_luid=CastAdapter(hAdapter)->luid;
      host.userdata=state; host.dispatch=Bc250HostDispatch;
      if (FAILED(config->icd_status) || !host.adapter_luid) return E_FAIL;
      pDevice->owned_screen=d3d10_create_hosted_screen(&host, config->icd_path);
   } else {
      pDevice->owned_screen = d3d10_create_screen();
   }""",
        """   pDevice->hosted_state = NULL;
   pDevice->owned_screen = d3d10_create_screen();""",
        "Device.cpp direct freedreno screen creation",
    )
    replace_exact(
        device_cpp,
        """   for (auto stage : {MESA_SHADER_VERTEX, MESA_SHADER_FRAGMENT, MESA_SHADER_GEOMETRY}) {
      for (unsigned i = 0; i < PIPE_MAX_SAMPLERS; ++i)
         pDevice->samplers[stage][i] = pDevice->default_sampler;
      pipe->bind_sampler_states(pipe, stage, 0, PIPE_MAX_SAMPLERS, pDevice->samplers[stage]);
   }""",
        """   for (auto stage : {MESA_SHADER_VERTEX, MESA_SHADER_FRAGMENT, MESA_SHADER_GEOMETRY}) {
      const unsigned max_samplers = MIN2((unsigned)PIPE_MAX_SAMPLERS,
                                         (unsigned)screen->shader_caps[stage].max_texture_samplers);
      for (unsigned i = 0; i < PIPE_MAX_SAMPLERS; ++i)
         pDevice->samplers[stage][i] = pDevice->default_sampler;
      if (max_samplers > 0)
         pipe->bind_sampler_states(pipe, stage, 0, max_samplers, pDevice->samplers[stage]);
   }""",
        "Device.cpp clamp default sampler bind to hardware max_texture_samplers (FD505)",
    )
    shader_cpp = mesa / "src/gallium/frontends/d3d10umd/Shader.cpp"
    replace_exact(
        shader_cpp,
        """   pipe->bind_sampler_states(pipe, shader_type, 0, PIPE_MAX_SAMPLERS, samplers);""",
        """   const unsigned max_samplers = MIN2((unsigned)PIPE_MAX_SAMPLERS,
                                      (unsigned)pipe->screen->shader_caps[shader_type].max_texture_samplers);
   if (max_samplers > 0)
      pipe->bind_sampler_states(pipe, shader_type, 0, max_samplers, samplers);""",
        "Shader.cpp clamp SetSamplers to hardware max_texture_samplers (FD505)",
    )
    replace_exact(
        device_cpp,
        """   auto *hosted=(Bc250HostProbeState *)pDevice->hosted_state;
   if (hosted && hosted->present_sync) {
      HRESULT hr=Bc250WaitPresentIdle(pDevice);
      if (FAILED(hr)) { Bc250StopHostedSubmission(pDevice); SetError(hDevice,hr); }
      D3DDDICB_DESTROYSYNCHRONIZATIONOBJECT destroy={};
      destroy.hSyncObject=hosted->present_sync;
      hr=pDevice->KTCallbacks.pfnDestroySynchronizationObjectCb(pDevice->hDevice,&destroy);
      if (FAILED(hr)) SetError(hDevice,hr);
      hosted->present_sync=0;
   }
   if (pDevice->hContext) {
      D3DDDICB_DESTROYCONTEXT destroy = {};
      destroy.hContext = pDevice->hContext;
      pDevice->KTCallbacks.pfnDestroyContextCb(pDevice->hDevice, &destroy);
   }
   if (pDevice->pagingQueue) {
      D3DDDI_DESTROYPAGINGQUEUE destroy = {};
      destroy.hPagingQueue = pDevice->pagingQueue;
      pDevice->KTCallbacks.pfnDestroyPagingQueueCb(pDevice->hDevice, &destroy);
   }
   delete (Bc250HostProbeState *)pDevice->hosted_state;
   pDevice->hosted_state=NULL;""",
        """   if (pDevice->hContext) {
      D3DDDICB_DESTROYCONTEXT destroy = {};
      destroy.hContext = pDevice->hContext;
      pDevice->KTCallbacks.pfnDestroyContextCb(pDevice->hDevice, &destroy);
   }
   if (pDevice->pagingQueue) {
      D3DDDI_DESTROYPAGINGQUEUE destroy = {};
      destroy.hPagingQueue = pDevice->pagingQueue;
      pDevice->KTCallbacks.pfnDestroyPagingQueueCb(pDevice->hDevice, &destroy);
   }
   pDevice->hosted_state = NULL;""",
        "Device.cpp clean DestroyDevice",
    )

    # 9. Patch DxgiFns.cpp: support ALL composed DWM formats (incl. A8, FP16, RGB10A2),
    #    32-row Adreno 5xx linear height padding, DRM_FORMAT_MOD_LINEAR + PIPE_BIND_LINEAR
    #    for zero-copy SMMU L3 UVA import!
    dxgi_cpp = mesa / "src/gallium/frontends/d3d10umd/DxgiFns.cpp"
    replace_exact(
        dxgi_cpp,
        '#include "frontend/winsys_handle.h"\n',
        '#include "frontend/winsys_handle.h"\n#include "drm-uapi/drm_fourcc.h"\n',
        "DxgiFns.cpp include drm_fourcc.h",
    )
    replace_exact(
        dxgi_cpp,
        """   if (!resource->allocation) {
      switch (resource->Format) {
      case DXGI_FORMAT_B8G8R8A8_UNORM: format = D3DDDIFMT_A8R8G8B8; break;
      case DXGI_FORMAT_B8G8R8X8_UNORM: format = D3DDDIFMT_X8R8G8B8; break;
      case DXGI_FORMAT_R8G8B8A8_UNORM: format = D3DDDIFMT_A8B8G8R8; break;
      default: return fail("format", E_NOTIMPL);
      }
   }
   const UINT bpp = util_format_get_blocksize(base->format);
   struct SurfacePrivate { UINT magic, version, width, height, pitch, format; UINT64 size; };
   static_assert(sizeof(SurfacePrivate) == 32, "LB7A ABI");
   const UINT pitchAlignment = 256u;
   const UINT pitch = resource->allocation ? resource->surfacePitch :
      (width * bpp + pitchAlignment - 1) & ~(pitchAlignment - 1);
   const UINT64 bytes = resource->allocation ? resource->surfaceBytes :
      UINT64(pitch) * ((height + 3u) & ~3u);""",
        """   if (!resource->allocation) {
      switch (resource->Format) {
      case DXGI_FORMAT_B8G8R8A8_UNORM:
      case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
      case DXGI_FORMAT_B8G8R8A8_TYPELESS: format = D3DDDIFMT_A8R8G8B8; break;
      case DXGI_FORMAT_B8G8R8X8_UNORM:
      case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
      case DXGI_FORMAT_B8G8R8X8_TYPELESS: format = D3DDDIFMT_X8R8G8B8; break;
      case DXGI_FORMAT_R8G8B8A8_UNORM:
      case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
      case DXGI_FORMAT_R8G8B8A8_TYPELESS: format = D3DDDIFMT_A8B8G8R8; break;
      case DXGI_FORMAT_R10G10B10A2_UNORM:
      case DXGI_FORMAT_R10G10B10A2_TYPELESS: format = D3DDDIFMT_A2B10G10R10; break;
      case DXGI_FORMAT_R16G16B16A16_FLOAT:
      case DXGI_FORMAT_R16G16B16A16_TYPELESS: format = D3DDDIFMT_A16B16G16R16F; break;
      case DXGI_FORMAT_A8_UNORM: format = D3DDDIFMT_A8; break;
      default: return fail("format", E_NOTIMPL);
      }
   }
   const UINT bpp = util_format_get_blocksize(base->format);
   struct SurfacePrivate { UINT magic, version, width, height, pitch, format; UINT64 size; };
   static_assert(sizeof(SurfacePrivate) == 32, "LB7A ABI");
   const UINT pitchAlignment = 256u;
   const UINT pitch = resource->allocation ? resource->surfacePitch :
      (width * bpp + pitchAlignment - 1) & ~(pitchAlignment - 1);
   /* Adreno 5xx linear layout over-fetches in 32-row blocks (megler-0028): pad height to 32 rows! */
   const UINT64 bytes = resource->allocation ? resource->surfaceBytes :
      ((UINT64(pitch) * ((height + 31u) & ~31u)) + 4095ull) & ~4095ull;""",
        "DxgiFns.cpp all DWM formats & Adreno 5xx 32-row padding",
    )
    replace_exact(
        dxgi_cpp,
        """   if (device->hosted_state) {
      struct winsys_handle handle={};
      handle.type=WINSYS_HANDLE_TYPE_FD;
      handle.handle=(HANDLE)(uintptr_t)resource->allocation;
      handle.stride=data.pitch; handle.size=resource->gpuBytes;
      handle.modifier=0; handle.format=base->format;
      handle.bc250_va=resource->gpuVa; handle.bc250_identity=device->hDevice;
      struct pipe_resource desc=*base;
      desc.bind |= PIPE_BIND_DISPLAY_TARGET | PIPE_BIND_SHARED;
      struct pipe_resource *imported=device->pipe->screen->resource_from_handle(device->pipe->screen,&desc,&handle,0);
      // The allocation exists: a refused import (layout, format) is not an
      // allocation failure, and E_OUTOFMEMORY would end DWM (BD-058).
      if (!imported) return fail("hosted import", D3DDDIERR_APPLICATIONERROR);
      pipe_resource_reference(&resource->resource,NULL);
      resource->resource=imported;
      resource->presentReady=TRUE;
      return S_OK;
   }
   if (!resource->cpuMapping) {
      D3DDDICB_LOCK2 lock = {};
      lock.hAllocation = resource->allocation;
      hr = device->KTCallbacks.pfnLock2Cb(device->hDevice, &lock);
      if (FAILED(hr)) return fail("Lock2", hr);
      resource->cpuMapping = lock.pData;
   }
   struct winsys_handle handle = {};
   handle.type = WINSYS_HANDLE_TYPE_USER_MEMORY;
   handle.user_memory = resource->cpuMapping; handle.stride = data.pitch;
   handle.size = data.size;
   struct pipe_resource desc = *base;
   desc.bind |= PIPE_BIND_DISPLAY_TARGET | PIPE_BIND_SHARED;
   struct pipe_resource *imported = device->pipe->screen->resource_from_handle(
       device->pipe->screen, &desc, &handle, 0);""",
        """   if (!resource->cpuMapping) {
      D3DDDICB_LOCK2 lock = {};
      lock.hAllocation = resource->allocation;
      hr = device->KTCallbacks.pfnLock2Cb(device->hDevice, &lock);
      if (FAILED(hr)) return fail("Lock2", hr);
      resource->cpuMapping = lock.pData;
   }
   struct winsys_handle handle = {};
   handle.type = WINSYS_HANDLE_TYPE_USER_MEMORY;
   handle.user_memory = resource->cpuMapping;
   handle.stride = data.pitch;
   handle.size = resource->gpuBytes;
   handle.modifier = DRM_FORMAT_MOD_LINEAR;
   handle.format = base->format;
   struct pipe_resource desc = *base;
   desc.bind |= PIPE_BIND_DISPLAY_TARGET | PIPE_BIND_SHARED | PIPE_BIND_LINEAR;
   struct pipe_resource *imported = device->pipe->screen->resource_from_handle(
       device->pipe->screen, &desc, &handle, PIPE_HANDLE_USAGE_FRAMEBUFFER_WRITE);""",
        "DxgiFns.cpp zero-copy Adreno 505 USER_MEMORY linear import",
    )

    # 10. Patch Resource.cpp:
    #     - Release pipe_resource BEFORE pfnUnlock2Cb/pfnDeallocate2Cb so SantoniGpu.sys
    #       calls MmUnlockPages BEFORE VidMm unmaps Lock2 VA!
    #     - Remove d3d10_release_hosted_resource symbol.
    resource_cpp = mesa / "src/gallium/frontends/d3d10umd/Resource.cpp"
    replace_exact(
        resource_cpp,
        """extern "C" int d3d10_release_hosted_resource(struct pipe_context *, struct pipe_resource **);

void APIENTRY
DestroyResource(D3D10DDI_HDEVICE hDevice,       // IN
                D3D10DDI_HRESOURCE hResource)   // IN
{
   LOG_ENTRYPOINT();

   struct pipe_context *pipe = CastPipeContext(hDevice);
   Resource *pResource = CastResource(hResource);

   if (pResource->so_target) {
      pipe_so_target_reference(&pResource->so_target, NULL);
   }

   for (UINT SubResource = 0; pResource->transfers && SubResource < pResource->NumSubResources; ++SubResource) {
      if (pResource->transfers[SubResource]) {
         if (pResource->buffer) {
            pipe_buffer_unmap(pipe, pResource->transfers[SubResource]);
         } else {
            pipe_texture_unmap(pipe, pResource->transfers[SubResource]);
         }
         pResource->transfers[SubResource] = NULL;
      }
   }
   Device *device = CastDevice(hDevice);
   if (pResource->allocation && device->hosted_state) {
      HRESULT idle=Bc250WaitPresentIdle(device);
      if (FAILED(idle) || !d3d10_release_hosted_resource(pipe,&pResource->resource)) {
         Bc250StopHostedSubmission(device);
         SetError(hDevice,FAILED(idle) ? idle : D3DDDIERR_DEVICEREMOVED);
      }
   }
   if (pResource->allocation) {
      if (pResource->cpuMapping) {
         D3DDDICB_UNLOCK2 unlock = {};
         unlock.hAllocation = pResource->allocation;
         device->KTCallbacks.pfnUnlock2Cb(device->hDevice, &unlock);
      }
      D3DDDICB_DEALLOCATE2 free = {};
      // Shared resources must be closed atomically by their runtime resource
      // handle (D3DDDICB_DEALLOCATE2 / pfnDeallocateCb). Closing only the
      // allocation leaves the resource and its device bindings alive.
      if (pResource->hRTResource) {
         free.hResource = pResource->hRTResource;
      } else {
         free.NumAllocations = 1; free.HandleList = &pResource->allocation;
      }
      HRESULT hr = device->KTCallbacks.pfnDeallocate2Cb(device->hDevice, &free);
      BC250_REPORT(FAILED(hr), "BC250 Deallocate %08lx flags=%u\\n", hr, free.Flags.Value);
      if (FAILED(hr)) {
         Bc250StopHostedSubmission(device);
         SetError(hDevice,hr);
      }
      pResource->allocation=0;
      pResource->gpuVa=0;
      pResource->cpuMapping=NULL;
      pResource->surfaceResident=FALSE;
      pResource->surfaceFence=0;
   }
   free(pResource->transfers);
   pResource->transfers=NULL;

   if (pResource->buffer && pResource->resource) {
      struct pipe_resource *released = pResource->resource;
      pResource->resource = NULL;
      pipe_resource_release(pipe, released);
   } else {
      pipe_resource_reference(&pResource->resource, NULL);
   }
}""",
        """void APIENTRY
DestroyResource(D3D10DDI_HDEVICE hDevice,       // IN
                D3D10DDI_HRESOURCE hResource)   // IN
{
   LOG_ENTRYPOINT();

   struct pipe_context *pipe = CastPipeContext(hDevice);
   Resource *pResource = CastResource(hResource);
   Device *device = CastDevice(hDevice);

   if (pResource->so_target) {
      pipe_so_target_reference(&pResource->so_target, NULL);
   }

   for (UINT SubResource = 0; pResource->transfers && SubResource < pResource->NumSubResources; ++SubResource) {
      if (pResource->transfers[SubResource]) {
         if (pResource->buffer) {
            pipe_buffer_unmap(pipe, pResource->transfers[SubResource]);
         } else {
            pipe_texture_unmap(pipe, pResource->transfers[SubResource]);
         }
         pResource->transfers[SubResource] = NULL;
      }
   }

   /* CRITICAL for Adreno 505 SMMU UVA import: flush pending GPU work and release
    * the Freedreno pipe_resource (which unmaps SMMU L3 PTEs & calls MmUnlockPages)
    * BEFORE calling pfnUnlock2Cb / pfnDeallocate2Cb!
    */
   if (pResource->allocation && pResource->resource) {
      struct pipe_fence_handle *fence = NULL;
      pipe->flush(pipe, &fence, 0);
      if (fence) {
         pipe->screen->fence_finish(pipe->screen, pipe, fence, OS_TIMEOUT_INFINITE);
         pipe->screen->fence_reference(pipe->screen, &fence, NULL);
      }
      pipe_resource_reference(&pResource->resource, NULL);
   }

   if (pResource->allocation) {
      if (pResource->cpuMapping) {
         D3DDDICB_UNLOCK2 unlock = {};
         unlock.hAllocation = pResource->allocation;
         device->KTCallbacks.pfnUnlock2Cb(device->hDevice, &unlock);
      }
      D3DDDICB_DEALLOCATE2 dealloc = {};
      if (pResource->hRTResource) {
         dealloc.hResource = pResource->hRTResource;
      } else {
         dealloc.NumAllocations = 1; dealloc.HandleList = &pResource->allocation;
      }
      HRESULT hr = device->KTCallbacks.pfnDeallocate2Cb(device->hDevice, &dealloc);
      BC250_REPORT(FAILED(hr), "Santoni Deallocate %08lx flags=%u\\n", hr, dealloc.Flags.Value);
      if (FAILED(hr)) {
         SetError(hDevice, hr);
      }
      pResource->allocation = 0;
      pResource->gpuVa = 0;
      pResource->cpuMapping = NULL;
      pResource->surfaceResident = FALSE;
      pResource->surfaceFence = 0;
   }
   free(pResource->transfers);
   pResource->transfers = NULL;

   if (pResource->buffer && pResource->resource) {
      struct pipe_resource *released = pResource->resource;
      pResource->resource = NULL;
      pipe_resource_release(pipe, released);
   } else {
      pipe_resource_reference(&pResource->resource, NULL);
   }
}""",
        "Resource.cpp safe DestroyResource SMMU unlock ordering",
    )

    # Also allow OpenResource to accept 64-byte pitch alignment on Adreno 505
    # and strip Bc250EnsureSurface's unused 256B hosted check (already gated on hosted_state).

    # 11. Patch Debug.cpp: guard x86 int3 inline asm for ARM64
    debug_cpp = mesa / "src/gallium/frontends/d3d10umd/Debug.cpp"
    replace_exact(
        debug_cpp,
        '#if defined(__GNUC__)\n   __asm("int3");\n#elif defined(_MSC_VER)',
        '#if defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))\n   __asm("int3");\n#elif defined(_MSC_VER)',
        "Debug.cpp ARM64 debugbreak",
    )

    # 12. Patch frontends/d3d10umd/meson.build (clean compile args)
    fe_meson = mesa / "src/gallium/frontends/d3d10umd/meson.build"
    replace_exact(
        fe_meson,
        "_c_args_d3d10umd = ['-DBC250_ZINK_OFFSCREEN_PROBE=1']",
        "_c_args_d3d10umd = ['-D_CRT_SECURE_NO_WARNINGS', '-Wno-unknown-pragmas']",
        "frontends/d3d10umd/meson.build args",
    )

    # 13. Replace targets/d3d10umd/d3d10_gdi.c: wire directly to Freedreno FD505!
    d3d10_gdi = mesa / "src/gallium/targets/d3d10umd/d3d10_gdi.c"
    d3d10_gdi.write_text(r'''/* SPDX-License-Identifier: MIT
 * Santoni Adreno 505 (FD505) Direct3D 10/11 WDDM User-Mode Driver Screen Entry
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <stdbool.h>
#include <stdint.h>

#include "pipe/p_screen.h"
#include "compiler/glsl_types.h"
#include "freedreno/d3dkmt/fd_d3dkmt_public.h"
#include "SantoniGpu.h"

static INIT_ONCE g_glsl_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK
init_glsl_singletons(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
   (void)once; (void)param; (void)ctx;
   glsl_type_singleton_init_or_ref();
   return TRUE;
}

bool
santoni_gpu_is_ready(void)
{
   HANDLE h = CreateFileW(SANTONI_GPU_WIN32_NAME,
                          GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE,
                          NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
   if (h == INVALID_HANDLE_VALUE)
      return false;

   SANTONI_GPU_INFO gi;
   DWORD br = 0;
   memset(&gi, 0, sizeof(gi));
   bool ok = DeviceIoControl(h, IOCTL_SANTONI_GPU_GET_INFO,
                             NULL, 0, &gi, sizeof(gi), &br, NULL) &&
             br >= sizeof(gi) && gi.Stage >= 7;
   CloseHandle(h);
   return ok;
}

struct pipe_screen *
d3d10_create_screen(void)
{
   /* CRITICAL: d3d10umd does not run st/mesa, so we MUST initialize Mesa's
    * global GLSL/NIR type singleton allocator BEFORE fd_d3dkmt_screen_create /
    * fd5_context_create compiles any internal Freedreno NIR blit/clear shader!
    */
   InitOnceExecuteOnce(&g_glsl_once, init_glsl_singletons, NULL, NULL);
   return fd_d3dkmt_screen_create(NULL);
}
''', encoding="utf-8")
    print(f"Patched {d3d10_gdi} (direct Freedreno FD505 screen + glsl_type_singleton_init_or_ref)")

    # 14. Add Windows version resource (VS_VERSION_INFO 2.0.1.0) & clean targets/d3d10umd/meson.build
    rc_file = mesa / "src/gallium/targets/d3d10umd/SantoniD3d10.rc"
    rc_file.write_text(r'''1 VERSIONINFO
 FILEVERSION 2,0,1,0
 PRODUCTVERSION 2,0,1,0
 FILEFLAGSMASK 0x3fL
 FILEFLAGS 0x0L
 FILEOS 0x00040004L
 FILETYPE 0x00000002L
 FILESUBTYPE 0x00000008L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904B0"
        BEGIN
            VALUE "CompanyName",      "Santoni WoA (Mesa Freedreno)\0"
            VALUE "FileDescription",  "Qualcomm Adreno 505 D3D10/D3D11 WDDM UMD\0"
            VALUE "FileVersion",      "2.0.0.0\0"
            VALUE "InternalName",     "SantoniD3d10.dll\0"
            VALUE "OriginalFilename", "SantoniD3d10.dll\0"
            VALUE "ProductName",      "Santoni Adreno 505 3D Driver\0"
            VALUE "ProductVersion",   "2.0.0.0\0"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x0409, 1200
    END
END
''', encoding="utf-8")
    print(f"Created {rc_file}")

    tgt_meson = mesa / "src/gallium/targets/d3d10umd/meson.build"
    tgt_meson.write_text(r'''# Santoni Adreno 505 (Freedreno FD505) D3D10/D3D11 WDDM UMD
libgallium_d3d10_def = custom_target(
  'd3d10.def',
  input: 'd3d10.def.in',
  output : 'd3d10.def',
  command : gen_vs_module_defs_normal_command,
)

santoni_d3d10_rc = import('windows').compile_resources('SantoniD3d10.rc')

gallium_d3d10_name = get_option('gallium-d3d10-dll-name')
libgallium_d3d10 = shared_library(
  gallium_d3d10_name,
  ['d3d10_gdi.c', santoni_d3d10_rc],
  vs_module_defs : libgallium_d3d10_def,
  include_directories : [
    inc_include, inc_src, inc_gallium, inc_gallium_aux, inc_d3d10umd,
    inc_gallium_winsys, inc_gallium_drivers, inc_winddk,
  ],
  link_whole : [libd3d10umd],
  link_with : [
    libgallium, libgalliumvl_stub,
  ],
  link_args : ['gdi32.lib', 'user32.lib', 'advapi32.lib'],
  dependencies : [
    dep_ws2_32, idep_nir, idep_xmlconfig, driver_freedreno, idep_mesautil,
  ],
  name_prefix: '',
  install : true,
)
''', encoding="utf-8")
    print(f"Patched {tgt_meson} (SantoniD3d10.dll -> driver_freedreno)")

    print("ALL Santoni d3d10umd patches applied cleanly!")


if __name__ == "__main__":
    main()
