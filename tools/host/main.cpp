// Desktop harness: renders the real engine headless with Mesa (no Android needed).
// Usage: host <assetDir> <out.ppm> preset x z yaw pitch hour [rain] [fog]
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include "../../app/src/main/cpp/engine.h"

int main(int argc, char **argv) {
    if (argc < 9) return 2;
    auto getDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = getDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    eglInitialize(dpy, nullptr, nullptr);
    const EGLint ca[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                         EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLConfig cfg; EGLint n;
    eglChooseConfig(dpy, ca, &cfg, 1, &n);
    const int W = 1280, H = 640;
    const EGLint pa[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_NONE}, xa[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, pa);
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, xa);
    eglMakeCurrent(dpy, surf, surf, ctx);
    printf("GL: %s\n", glGetString(GL_VERSION));
    std::string root = argv[1];
    Engine engine([root](const std::string &name, size_t off, size_t len) {
        std::vector<uint8_t> out;
        FILE *f = fopen((root + "/" + name).c_str(), "rb");
        if (!f) return out;
        if (!len) { fseek(f, 0, SEEK_END); len = ftell(f) - off; }
        fseek(f, long(off), SEEK_SET);
        out.resize(len);
        out.resize(fread(out.data(), 1, len, f));
        fclose(f);
        return out;
    }, size_t(512) << 20);
    engine.resize(W, H);
    engine.surfaceCreated();
    static const Settings presets[4] = {
        {512, .5f, 0, false, false, false, false, false, .15f, 90},
        {1024, .7f, 1, true, false, false, false, false, .45f, 150},
        {2048, .85f, 2, true, true, true, false, true, .7f, 220},
        {2048, 1.f, 3, true, true, true, true, true, 1.f, 320}};
    engine.setSettings(presets[atoi(argv[3])]);
    engine.restore(atof(argv[4]), atof(argv[5]), atof(argv[6]), atof(argv[8]), 0);
    engine.command(C_CYCLE, 0);
    engine.command(C_RAIN, argc > 9 ? atof(argv[9]) : 0);
    engine.command(C_FOG, argc > 10 ? atof(argv[10]) : 0);
    Input in;
    float st[S_COUNT];
    for (int i = 0; i < 400; i++) {
        in.lookY = i == 0 ? float(atof(argv[7])) : 0;
        engine.frame(.25f, in, st);
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        if (i > 4 && st[S_LOAD] >= 1 && (argc <= 9 || st[S_RAIN] >= atof(argv[9]))) break;
    }
    in.lookY = 0;
    auto t0 = std::chrono::steady_clock::now();
    engine.frame(.033f, in, st);
    glFinish();
    float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::vector<uint32_t> px; int w, h;
    engine.capture(px, w, h);
    FILE *f = fopen(argv[2], "wb");
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; y--)
        for (int x = 0; x < w; x++) fwrite(&px[size_t(y) * w + x], 1, 3, f);
    fclose(f);
    printf("size %dx%d frame %.0fms mem %.0fMB load %.2f missing %.0f pos %.1f %.1f %.1f glerr 0x%x\n",
           w, h, ms, st[S_MEM], st[S_LOAD], st[S_MISSING], st[S_X], st[S_Y], st[S_Z], glGetError());
    return 0;
}
