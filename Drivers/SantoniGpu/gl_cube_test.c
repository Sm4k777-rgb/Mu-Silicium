/*
 * gl_cube_test.c — Santoni Adreno 505 (FD505) Hardware OpenGL 3D Test
 *
 * Dynamically loads local opengl32.dll (Mesa Freedreno ARM64) next to the .exe,
 * prints GL_VENDOR / GL_RENDERER / GL_VERSION / GLSL info, compiles a real
 * GLSL shader (testing ir3 compiler + Adreno 505 SP/TP/RB/GMEM pipeline!),
 * renders a smooth-shaded spinning 3D cube with depth testing, verifies a
 * rendered pixel via glReadPixels on frame 10, and shows live FPS in title bar.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <gl/GL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER              0x8B31
#define GL_FRAGMENT_SHADER            0x8B30
#define GL_COMPILE_STATUS             0x8B81
#define GL_LINK_STATUS                0x8B82
#define GL_SHADING_LANGUAGE_VERSION   0x8B8C
#endif

typedef char GLchar;
typedef GLuint (APIENTRY *PFN_glCreateShader)(GLenum);
typedef void   (APIENTRY *PFN_glShaderSource)(GLuint, GLsizei, const GLchar **, const GLint *);
typedef void   (APIENTRY *PFN_glCompileShader)(GLuint);
typedef void   (APIENTRY *PFN_glGetShaderiv)(GLuint, GLenum, GLint *);
typedef void   (APIENTRY *PFN_glGetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
typedef GLuint (APIENTRY *PFN_glCreateProgram)(void);
typedef void   (APIENTRY *PFN_glAttachShader)(GLuint, GLuint);
typedef void   (APIENTRY *PFN_glLinkProgram)(GLuint);
typedef void   (APIENTRY *PFN_glGetProgramiv)(GLuint, GLenum, GLint *);
typedef void   (APIENTRY *PFN_glGetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
typedef void   (APIENTRY *PFN_glUseProgram)(GLuint);
typedef GLint  (APIENTRY *PFN_glGetUniformLocation)(GLuint, const GLchar *);
typedef void   (APIENTRY *PFN_glUniform1f)(GLint, GLfloat);

static PFN_glCreateShader       p_glCreateShader;
static PFN_glShaderSource       p_glShaderSource;
static PFN_glCompileShader      p_glCompileShader;
static PFN_glGetShaderiv        p_glGetShaderiv;
static PFN_glGetShaderInfoLog   p_glGetShaderInfoLog;
static PFN_glCreateProgram      p_glCreateProgram;
static PFN_glAttachShader       p_glAttachShader;
static PFN_glLinkProgram        p_glLinkProgram;
static PFN_glGetProgramiv       p_glGetProgramiv;
static PFN_glGetProgramInfoLog  p_glGetProgramInfoLog;
static PFN_glUseProgram         p_glUseProgram;
static PFN_glGetUniformLocation p_glGetUniformLocation;
static PFN_glUniform1f          p_glUniform1f;

static volatile int g_running = 1;
static int g_width = 640, g_height = 640;
static int g_use_glsl = 1;
static GLuint g_prog = 0;
static GLint g_u_time = -1;

static const char *kVS =
    "#version 120\n"
    "varying vec3 vColor;\n"
    "varying vec3 vNormal;\n"
    "void main() {\n"
    "   vColor = gl_Color.rgb;\n"
    "   vNormal = normalize(gl_NormalMatrix * gl_Normal);\n"
    "   gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;\n"
    "}\n";

static const char *kFS =
    "#version 120\n"
    "uniform float uTime;\n"
    "varying vec3 vColor;\n"
    "varying vec3 vNormal;\n"
    "void main() {\n"
    "   vec3 L = normalize(vec3(0.6, 0.8, 1.0));\n"
    "   float ndl = max(dot(normalize(vNormal), L), 0.18);\n"
    "   float spec = pow(max(dot(reflect(-L, normalize(vNormal)), vec3(0.0, 0.0, 1.0)), 0.0), 24.0);\n"
    "   float pulse = 0.90 + 0.10 * sin(uTime * 3.0);\n"
    "   vec3 col = vColor * ndl * pulse + vec3(0.35) * spec;\n"
    "   gl_FragColor = vec4(col, 1.0);\n"
    "}\n";

static GLuint
compile_shader(GLenum type, const char *src)
{
    GLuint s = p_glCreateShader(type);
    p_glShaderSource(s, 1, &src, NULL);
    p_glCompileShader(s);
    GLint ok = 0;
    p_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512] = {0};
        p_glGetShaderInfoLog(s, sizeof(log) - 1, NULL, log);
        printf("[GLSL] Shader compile failed: %s\n", log);
        return 0;
    }
    return s;
}

static void
init_glsl(void)
{
    p_glCreateShader       = (PFN_glCreateShader)wglGetProcAddress("glCreateShader");
    p_glShaderSource       = (PFN_glShaderSource)wglGetProcAddress("glShaderSource");
    p_glCompileShader      = (PFN_glCompileShader)wglGetProcAddress("glCompileShader");
    p_glGetShaderiv        = (PFN_glGetShaderiv)wglGetProcAddress("glGetShaderiv");
    p_glGetShaderInfoLog   = (PFN_glGetShaderInfoLog)wglGetProcAddress("glGetShaderInfoLog");
    p_glCreateProgram      = (PFN_glCreateProgram)wglGetProcAddress("glCreateProgram");
    p_glAttachShader       = (PFN_glAttachShader)wglGetProcAddress("glAttachShader");
    p_glLinkProgram        = (PFN_glLinkProgram)wglGetProcAddress("glLinkProgram");
    p_glGetProgramiv       = (PFN_glGetProgramiv)wglGetProcAddress("glGetProgramiv");
    p_glGetProgramInfoLog  = (PFN_glGetProgramInfoLog)wglGetProcAddress("glGetProgramInfoLog");
    p_glUseProgram         = (PFN_glUseProgram)wglGetProcAddress("glUseProgram");
    p_glGetUniformLocation = (PFN_glGetUniformLocation)wglGetProcAddress("glGetUniformLocation");
    p_glUniform1f          = (PFN_glUniform1f)wglGetProcAddress("glUniform1f");

    if (!p_glCreateShader || !p_glCreateProgram || !p_glUseProgram) {
        printf("[GLSL] Shaders unavailable, using Fixed-Function pipeline.\n");
        g_use_glsl = 0;
        return;
    }
    GLuint vs = compile_shader(GL_VERTEX_SHADER, kVS);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, kFS);
    if (!vs || !fs) {
        g_use_glsl = 0;
        return;
    }
    g_prog = p_glCreateProgram();
    p_glAttachShader(g_prog, vs);
    p_glAttachShader(g_prog, fs);
    p_glLinkProgram(g_prog);
    GLint ok = 0;
    p_glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512] = {0};
        p_glGetProgramInfoLog(g_prog, sizeof(log) - 1, NULL, log);
        printf("[GLSL] Link failed: %s\n", log);
        g_prog = 0;
        g_use_glsl = 0;
        return;
    }
    g_u_time = p_glGetUniformLocation(g_prog, "uTime");
    printf("[GLSL] Shader program %u compiled & linked on Adreno 505 ir3!\n", g_prog);
}

static void
set_perspective(double fovy_deg, double aspect, double znear, double zfar)
{
    double f = 1.0 / tan(fovy_deg * 3.14159265358979323846 / 360.0);
    GLdouble m[16] = {
        f / aspect, 0, 0, 0,
        0, f, 0, 0,
        0, 0, (zfar + znear) / (znear - zfar), -1.0,
        0, 0, (2.0 * zfar * znear) / (znear - zfar), 0
    };
    glLoadMatrixd(m);
}

static void
draw_cube(void)
{
    glBegin(GL_QUADS);
    /* Front (+Z) - vibrant cyan/blue */
    glNormal3f(0, 0, 1);
    glColor3f(0.15f, 0.75f, 1.0f); glVertex3f(-1, -1,  1);
    glColor3f(0.25f, 0.95f, 0.8f); glVertex3f( 1, -1,  1);
    glColor3f(0.10f, 0.55f, 1.0f); glVertex3f( 1,  1,  1);
    glColor3f(0.45f, 0.85f, 1.0f); glVertex3f(-1,  1,  1);

    /* Back (-Z) - magenta/purple */
    glNormal3f(0, 0, -1);
    glColor3f(0.95f, 0.20f, 0.65f); glVertex3f(-1, -1, -1);
    glColor3f(0.75f, 0.15f, 0.95f); glVertex3f(-1,  1, -1);
    glColor3f(1.00f, 0.35f, 0.75f); glVertex3f( 1,  1, -1);
    glColor3f(0.85f, 0.15f, 0.45f); glVertex3f( 1, -1, -1);

    /* Top (+Y) - gold/yellow */
    glNormal3f(0, 1, 0);
    glColor3f(1.00f, 0.85f, 0.15f); glVertex3f(-1,  1, -1);
    glColor3f(1.00f, 0.65f, 0.10f); glVertex3f(-1,  1,  1);
    glColor3f(1.00f, 0.95f, 0.35f); glVertex3f( 1,  1,  1);
    glColor3f(0.95f, 0.75f, 0.15f); glVertex3f( 1,  1, -1);

    /* Bottom (-Y) - emerald green */
    glNormal3f(0, -1, 0);
    glColor3f(0.15f, 0.85f, 0.35f); glVertex3f(-1, -1, -1);
    glColor3f(0.30f, 0.95f, 0.45f); glVertex3f( 1, -1, -1);
    glColor3f(0.10f, 0.75f, 0.55f); glVertex3f( 1, -1,  1);
    glColor3f(0.20f, 0.90f, 0.25f); glVertex3f(-1, -1,  1);

    /* Right (+X) - fiery orange/red */
    glNormal3f(1, 0, 0);
    glColor3f(1.00f, 0.30f, 0.15f); glVertex3f( 1, -1, -1);
    glColor3f(1.00f, 0.55f, 0.15f); glVertex3f( 1,  1, -1);
    glColor3f(1.00f, 0.20f, 0.30f); glVertex3f( 1,  1,  1);
    glColor3f(0.95f, 0.40f, 0.10f); glVertex3f( 1, -1,  1);

    /* Left (-X) - indigo/violet */
    glNormal3f(-1, 0, 0);
    glColor3f(0.35f, 0.30f, 1.00f); glVertex3f(-1, -1, -1);
    glColor3f(0.55f, 0.25f, 0.95f); glVertex3f(-1, -1,  1);
    glColor3f(0.25f, 0.45f, 1.00f); glVertex3f(-1,  1,  1);
    glColor3f(0.65f, 0.35f, 1.00f); glVertex3f(-1,  1, -1);
    glEnd();
}

static LRESULT CALLBACK
wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        g_width  = LOWORD(lp);
        g_height = HIWORD(lp);
        if (g_width < 1) g_width = 1;
        if (g_height < 1) g_height = 1;
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { g_running = 0; return 0; }
        if (wp == VK_SPACE && g_prog) { g_use_glsl = !g_use_glsl; return 0; }
        break;
    case WM_CLOSE:
    case WM_DESTROY:
        g_running = 0;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("=== Santoni Adreno 505 OpenGL 3D Hardware Benchmark ===\n");

    HMODULE hGl = LoadLibraryA("opengl32.dll");
    char glPath[MAX_PATH] = "(not loaded)";
    if (hGl) GetModuleFileNameA(hGl, glPath, sizeof(glPath));
    printf("Loaded OpenGL : %s\n", glPath);

    WNDCLASSA wc = {0};
    wc.style         = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = wnd_proc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = "SantoniGLCubeClass";
    RegisterClassA(&wc);

    RECT r = { 0, 0, g_width, g_height };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowA(
        "SantoniGLCubeClass",
        "Santoni Adreno 505 3D Test (Initializing...)",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        40, 40, r.right - r.left, r.bottom - r.top,
        NULL, NULL, wc.hInstance, NULL
    );
    if (!hwnd) {
        printf("[FAIL] CreateWindowA failed (%lu)\n", GetLastError());
        return 1;
    }

    HDC hdc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {0};
    pfd.nSize        = sizeof(pfd);
    pfd.nVersion     = 1;
    pfd.dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType   = PFD_TYPE_RGBA;
    pfd.cColorBits   = 32;
    pfd.cDepthBits   = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType   = PFD_MAIN_PLANE;

    typedef int  (WINAPI *PFN_wglChoosePixelFormat)(HDC, const PIXELFORMATDESCRIPTOR *);
    typedef BOOL (WINAPI *PFN_wglSetPixelFormat)(HDC, int, const PIXELFORMATDESCRIPTOR *);
    typedef BOOL (WINAPI *PFN_wglSwapBuffers)(HDC);
    PFN_wglChoosePixelFormat pWglChoosePF = hGl ? (PFN_wglChoosePixelFormat)GetProcAddress(hGl, "wglChoosePixelFormat") : NULL;
    PFN_wglSetPixelFormat    pWglSetPF    = hGl ? (PFN_wglSetPixelFormat)GetProcAddress(hGl, "wglSetPixelFormat") : NULL;
    PFN_wglSwapBuffers       pWglSwap     = hGl ? (PFN_wglSwapBuffers)GetProcAddress(hGl, "wglSwapBuffers") : NULL;

    int pf = pWglChoosePF ? pWglChoosePF(hdc, &pfd) : ChoosePixelFormat(hdc, &pfd);
    BOOL setOk = pWglSetPF ? pWglSetPF(hdc, pf, &pfd) : SetPixelFormat(hdc, pf, &pfd);
    if (!pf || !setOk) {
        printf("[FAIL] Choose/SetPixelFormat failed (pf=%d err=%lu)\n", pf, GetLastError());
        return 2;
    }

    HGLRC rc = wglCreateContext(hdc);
    if (!rc || !wglMakeCurrent(hdc, rc)) {
        printf("[FAIL] wglCreateContext/MakeCurrent failed (%lu)\n", GetLastError());
        return 3;
    }

    const char *vendor   = (const char *)glGetString(GL_VENDOR);
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    const char *version  = (const char *)glGetString(GL_VERSION);
    const char *glsl     = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);

    printf("GL_VENDOR   : %s\n", vendor   ? vendor   : "(null)");
    printf("GL_RENDERER : %s\n", renderer ? renderer : "(null)");
    printf("GL_VERSION  : %s\n", version  ? version  : "(null)");
    printf("GLSL        : %s\n", glsl     ? glsl     : "(null)");

    init_glsl();

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);

    LARGE_INTEGER freq, t0, t_fps, t_now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    t_fps = t0;

    unsigned long total_frames = 0;
    unsigned long fps_frames = 0;
    int pixel_checked = 0;

    MSG msg;
    while (g_running) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_running = 0;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_running) break;

        QueryPerformanceCounter(&t_now);
        float elapsed = (float)((double)(t_now.QuadPart - t0.QuadPart) / (double)freq.QuadPart);

        glViewport(0, 0, g_width, g_height);
        glClearColor(0.06f, 0.08f, 0.14f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glMatrixMode(GL_PROJECTION);
        set_perspective(45.0, (double)g_width / (double)g_height, 0.1, 100.0);

        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(0.0f, 0.0f, -5.0f);
        glRotatef(elapsed * 55.0f, 1.0f, 0.0f, 0.0f);
        glRotatef(elapsed * 85.0f, 0.0f, 1.0f, 0.0f);
        glRotatef(elapsed * 30.0f, 0.0f, 0.0f, 1.0f);

        if (p_glUseProgram) {
            if (g_use_glsl && g_prog) {
                p_glUseProgram(g_prog);
                if (g_u_time >= 0) p_glUniform1f(g_u_time, elapsed);
            } else {
                p_glUseProgram(0);
            }
        }

        draw_cube();

        if (!pixel_checked && total_frames == 10) {
            unsigned char px[4] = {0, 0, 0, 0};
            glReadPixels(g_width / 2, g_height / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            printf("[VERIFY] Frame 10 center pixel RGBA=(%u, %u, %u, %u) glErr=0x%X\n",
                   px[0], px[1], px[2], px[3], (unsigned)glGetError());
            pixel_checked = 1;
        }

        if (pWglSwap) pWglSwap(hdc); else SwapBuffers(hdc);
        total_frames++;
        fps_frames++;

        double dt_fps = (double)(t_now.QuadPart - t_fps.QuadPart) / (double)freq.QuadPart;
        if (dt_fps >= 0.5) {
            double fps = (double)fps_frames / dt_fps;
            char title[256];
            snprintf(title, sizeof(title),
                     "Adreno 505 3D | %s | %.1f FPS | %s | ESC=Quit SPACE=Mode",
                     renderer ? renderer : "GPU",
                     fps,
                     (g_use_glsl && g_prog) ? "GLSL" : "FFP");
            SetWindowTextA(hwnd, title);
            t_fps = t_now;
            fps_frames = 0;
        }
    }

    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(rc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);
    printf("Done. Rendered %lu frames.\n", total_frames);
    return 0;
}
