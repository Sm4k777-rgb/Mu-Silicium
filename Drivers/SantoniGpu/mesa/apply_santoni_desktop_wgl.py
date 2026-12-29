#!/usr/bin/env python3
"""
apply_santoni_desktop_wgl.py

Applies Santoni Windows 11 ARM64 desktop WGL + GDI StretchDIBits presentation
patches on top of Mesa 26.2.7 + megler-w10m patches:
  1. fd_d3dkmt_wgl_present() in winsys/freedreno/d3dkmt/fd_d3dkmt_winsys.c
     (maps linear GPU render target via texture_map(PIPE_MAP_READ) and blits
     to desktop Win32 HDC via StretchDIBits + BITMAPV5HEADER).
  2. Hooks fd_d3dkmt_wgl_present() into targets/wgl/wgl.c :: wgl_present().
  3. Forces PIPE_BIND_LINEAR on desktop WGL front/back display targets in
     frontends/wgl/stw_st.c so Adreno 505 renders linear scanout-ready surfaces
     without tiling artifacts or CPU detiling overhead.
  4. Replaces wgl_heap_count.c private-heap UCRT override (which used 8-byte
     headers and Win10 GetProcessHeap assumptions) with a clean stub so
     Windows 11 ARM64 SDK 26100 UCRT keeps 16-byte aligned allocations.
"""

import pathlib
import re
import sys

def replace_exact(path: pathlib.Path, old: str, new: str, label: str) -> None:
    text = path.read_text(encoding="utf-8")
    if old not in text:
        raise RuntimeError(f"[{label}] anchor not found in {path}")
    if text.count(old) != 1:
        raise RuntimeError(f"[{label}] anchor matched {text.count(old)} times in {path}")
    path.write_text(text.replace(old, new, 1), encoding="utf-8")
    print(f"Patched {path} ({label})")

def main() -> None:
    mesa = pathlib.Path(sys.argv[1]).resolve()

    # 1. fd_d3dkmt_public.h: declare fd_d3dkmt_wgl_present()
    pub_h = mesa / "src/gallium/winsys/freedreno/d3dkmt/fd_d3dkmt_public.h"
    replace_exact(
        pub_h,
        "struct pipe_screen;\nstruct pipe_screen_config;\nstruct stw_winsys_framebuffer;",
        "struct pipe_screen;\nstruct pipe_context;\nstruct pipe_resource;\nstruct pipe_screen_config;\nstruct stw_winsys_framebuffer;",
        "fd_d3dkmt_public.h fwd decls",
    )
    replace_exact(
        pub_h,
        "struct pipe_screen *\nfd_d3dkmt_screen_create(const struct pipe_screen_config *config);",
        "struct pipe_screen *\nfd_d3dkmt_screen_create(const struct pipe_screen_config *config);\n\n"
        "void\nfd_d3dkmt_wgl_present(struct pipe_screen *screen,\n"
        "                      struct pipe_context *ctx,\n"
        "                      struct pipe_resource *res,\n"
        "                      HDC hDC);",
        "fd_d3dkmt_public.h present decl",
    )

    # 2. fd_d3dkmt_winsys.c: implement fd_d3dkmt_wgl_present() via StretchDIBits
    winsys_c = mesa / "src/gallium/winsys/freedreno/d3dkmt/fd_d3dkmt_winsys.c"
    winsys_text = winsys_c.read_text(encoding="utf-8")
    present_impl = r'''
#include <string.h>
#include "pipe/p_context.h"
#include "util/box.h"
#include "util/format/u_format.h"

void
fd_d3dkmt_wgl_present(struct pipe_screen *screen,
                      struct pipe_context *ctx,
                      struct pipe_resource *res,
                      HDC hDC)
{
   if (!screen || !res || !hDC)
      return;

   struct pipe_context *tmp_ctx = NULL;
   if (!ctx) {
      tmp_ctx = screen->context_create(screen, NULL, 0);
      if (!tmp_ctx)
         return;
      ctx = tmp_ctx;
   }

   struct pipe_box box;
   u_box_2d(0, 0, res->width0, res->height0, &box);

   struct pipe_transfer *xfer = NULL;
   void *ptr = ctx->texture_map(ctx, res, 0, PIPE_MAP_READ, &box, &xfer);
   if (ptr && xfer) {
      unsigned cpp = util_format_get_blocksize(res->format);
      unsigned bpp = util_format_get_blocksizebits(res->format);
      if (cpp > 0 && xfer->stride >= res->width0 * cpp) {
         BITMAPV5HEADER bmi;
         memset(&bmi, 0, sizeof(bmi));
         bmi.bV5Size        = sizeof(BITMAPV5HEADER);
         bmi.bV5Width       = (LONG)(xfer->stride / cpp);
         bmi.bV5Height      = -(LONG)res->height0;
         bmi.bV5Planes      = 1;
         bmi.bV5BitCount    = (WORD)bpp;
         bmi.bV5Compression = BI_RGB;

         enum pipe_format fmt = util_format_linear(res->format);
         if (fmt == PIPE_FORMAT_B5G6R5_UNORM) {
            bmi.bV5Compression = BI_BITFIELDS;
            bmi.bV5RedMask     = 0xF800;
            bmi.bV5GreenMask   = 0x07E0;
            bmi.bV5BlueMask    = 0x001F;
         } else if (fmt == PIPE_FORMAT_B4G4R4A4_UNORM) {
            bmi.bV5Compression = BI_BITFIELDS;
            bmi.bV5RedMask     = 0x0F00;
            bmi.bV5GreenMask   = 0x00F0;
            bmi.bV5BlueMask    = 0x000F;
         } else if (fmt == PIPE_FORMAT_R10G10B10A2_UNORM) {
            bmi.bV5Compression = BI_BITFIELDS;
            bmi.bV5RedMask     = 0x000003FF;
            bmi.bV5GreenMask   = 0x000FFC00;
            bmi.bV5BlueMask    = 0x3FF00000;
         } else if (fmt == PIPE_FORMAT_R8G8B8X8_UNORM ||
                    fmt == PIPE_FORMAT_R8G8B8A8_UNORM) {
            bmi.bV5Compression = BI_BITFIELDS;
            bmi.bV5RedMask     = 0x000000FF;
            bmi.bV5GreenMask   = 0x0000FF00;
            bmi.bV5BlueMask    = 0x00FF0000;
         }

         StretchDIBits(hDC,
                       0, 0, (int)res->width0, (int)res->height0,
                       0, 0, (int)res->width0, (int)res->height0,
                       ptr, (const BITMAPINFO *)&bmi, DIB_RGB_COLORS, SRCCOPY);
      }
      ctx->texture_unmap(ctx, xfer);
   }

   if (tmp_ctx)
      tmp_ctx->destroy(tmp_ctx);
}
'''
    winsys_c.write_text(winsys_text + present_impl, encoding="utf-8")
    print(f"Patched {winsys_c} (fd_d3dkmt_wgl_present)")

    # 3. targets/wgl/wgl.c: route wgl_present() to fd_d3dkmt_wgl_present()
    wgl_c = mesa / "src/gallium/targets/wgl/wgl.c"
    replace_exact(
        wgl_c,
        "#ifdef GALLIUM_LLVMPIPE\n   if (use_llvmpipe) {",
        "#ifdef GALLIUM_FREEDRENO\n   if (use_freedreno) {\n"
        "      fd_d3dkmt_wgl_present(screen, ctx, res, hDC);\n"
        "      return;\n"
        "   }\n#endif\n\n#ifdef GALLIUM_LLVMPIPE\n   if (use_llvmpipe) {",
        "wgl.c wgl_present freedreno",
    )

    # 4. frontends/wgl/stw_st.c: force PIPE_BIND_LINEAR on desktop display targets
    stw_st_c = mesa / "src/gallium/frontends/wgl/stw_st.c"
    replace_exact(
        stw_st_c,
        "         bind = PIPE_BIND_DISPLAY_TARGET |\n"
        "                PIPE_BIND_SAMPLER_VIEW |\n"
        "                PIPE_BIND_RENDER_TARGET;",
        "         bind = PIPE_BIND_DISPLAY_TARGET |\n"
        "                PIPE_BIND_SAMPLER_VIEW |\n"
        "                PIPE_BIND_RENDER_TARGET;\n"
        "#if defined(_WIN32) && !defined(STW_COREWINDOW)\n"
        "         if (!stwfb->fb->winsys_framebuffer)\n"
        "            bind |= PIPE_BIND_LINEAR;\n"
        "#endif",
        "stw_st.c linear display target",
    )

    # 5. targets/wgl/wgl_heap_count.c: keep standard 16-byte aligned ARM64 UCRT heap
    heap_c = mesa / "src/gallium/targets/wgl/wgl_heap_count.c"
    heap_c.write_text(
        "/* Santoni ARM64: keep native Windows 11 UCRT 16-byte aligned heap */\n"
        "#include <stdint.h>\n"
        "void wgl_heap_count_get(int64_t *bytes, int64_t *peak, int32_t *blocks)\n"
        "{\n"
        "   if (bytes)  *bytes  = -1;\n"
        "   if (peak)   *peak   = -1;\n"
        "   if (blocks) *blocks = -1;\n"
        "}\n",
        encoding="utf-8",
    )
    print(f"Patched {heap_c} (safe native ARM64 UCRT heap)")

    # 6. targets/wgl/meson.build: ensure gdi32 is linked when wgl-corewindow=false
    wgl_meson = mesa / "src/gallium/targets/wgl/meson.build"
    wgl_meson_text = wgl_meson.read_text(encoding="utf-8")
    if "gdi32" not in wgl_meson_text:
        replace_exact(
            wgl_meson,
            "gallium_wgl_link_args = []",
            "gallium_wgl_link_args = get_option('wgl-corewindow') ? [] : ['gdi32.lib']",
            "targets/wgl/meson.build link gdi32",
        )

    # 7. src/util/u_math.c: clang-cl on AArch64 defines _MSC_VER but doesn't expose
    #    MSVC's ARM64_FPCR macro without <arm64intr.h>; use inline asm mrs/msr fpcr.
    u_math_c = mesa / "src/util/u_math.c"
    u_math_text = u_math_c.read_text(encoding="utf-8")
    if "#elif DETECT_CC_MSVC\n      fpstate = (unsigned)_ReadStatusReg(ARM64_FPCR);" in u_math_text:
        u_math_text = u_math_text.replace(
            "#elif DETECT_CC_MSVC\n      fpstate = (unsigned)_ReadStatusReg(ARM64_FPCR);",
            "#elif DETECT_CC_MSVC && !defined(__clang__)\n      fpstate = (unsigned)_ReadStatusReg(ARM64_FPCR);",
        )
        u_math_text = u_math_text.replace(
            "#elif DETECT_CC_MSVC\n      _WriteStatusReg(ARM64_FPCR, fpstate);",
            "#elif DETECT_CC_MSVC && !defined(__clang__)\n      _WriteStatusReg(ARM64_FPCR, fpstate);",
        )
        u_math_c.write_text(u_math_text, encoding="utf-8")
        print(f"Patched {u_math_c} (AArch64 clang-cl mrs/msr fpcr)")

    # 8. src/compiler/glsl: remove global `using float16_t = mesa::float16_t;` from ir.h
    #    (which collides with ARM64 clang's <arm_vector_types.h> `typedef __fp16 float16_t;`
    #    pulled in by MSVC 14.52 STL headers) and qualify C++ uses with `mesa::float16_t`.
    ir_h = mesa / "src/compiler/glsl/ir.h"
    replace_exact(
        ir_h,
        "using float16_t = mesa::float16_t;\n",
        "/* Santoni ARM64: avoid colliding with <arm_vector_types.h> float16_t */\n",
        "glsl/ir.h remove global float16_t alias",
    )
    f16_re = re.compile(r'(?<![A-Za-z0-9_:"])float16_t(?![A-Za-z0-9_"])')
    glsl_dir = mesa / "src/compiler/glsl"
    for p in sorted(list(glsl_dir.rglob("*.h")) + list(glsl_dir.rglob("*.cpp"))):
        txt = p.read_text(encoding="utf-8")
        if "float16_t" not in txt:
            continue
        new_lines = []
        changed = 0
        for line in txt.splitlines(keepends=True):
            if "float16_t" in line and '"' not in line and not line.lstrip().startswith(("//", "/*", "*")):
                nline = f16_re.sub("mesa::float16_t", line)
                if nline != line:
                    changed += 1
                    line = nline
            new_lines.append(line)
        if changed:
            p.write_text("".join(new_lines), encoding="utf-8")
            print(f"Patched {p} ({changed} mesa::float16_t qualifications)")

if __name__ == "__main__":
    main()
