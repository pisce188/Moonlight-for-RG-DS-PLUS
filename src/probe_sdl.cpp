// SDL2 / Wayland 能力探头：在掌机上确认视频驱动、输出布局、渲染与读回。
// 编译（arm64 容器）：g++ -O2 -std=c++17 probe_sdl.cpp -o probe_sdl $(pkg-config --cflags --libs sdl2)
#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void dump_driver(void) {
    printf("SDL version      : %d.%d.%d\n", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL);
    printf("video drivers    : %d\n", SDL_GetNumVideoDrivers());
    for (int i = 0; i < SDL_GetNumVideoDrivers(); ++i)
        printf("  [%d] %s\n", i, SDL_GetVideoDriver(i));
    printf("current driver   : %s\n", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "(none)");
    int nd = SDL_GetNumVideoDisplays();
    printf("displays         : %d\n", nd);
    for (int i = 0; i < nd; ++i) {
        SDL_Rect b; SDL_GetDisplayBounds(i, &b);
        SDL_Rect u; SDL_GetDisplayUsableBounds(i, &u);
        float dd = SDL_GetDisplayDPI(i, nullptr, nullptr, nullptr) == 0 ? 0 : 0;
        printf("  display %d: bounds=%d,%d %dx%d usable=%d,%d %dx%d name=%s\n",
               i, b.x, b.y, b.w, b.h, u.x, u.y, u.w, u.h, SDL_GetDisplayName(i));
        int nm = SDL_GetNumDisplayModes(i);
        for (int m = 0; m < nm && m < 4; ++m) {
            SDL_DisplayMode dm; SDL_GetDisplayMode(i, m, &dm);
            printf("    mode[%d] %dx%d@%d fmt=%s\n", m, dm.w, dm.h, dm.refresh_rate, SDL_GetPixelFormatName(dm.format));
        }
        (void)dd;
    }
}

int main(int argc, char **argv) {
    const char *want = (argc > 1) ? argv[1] : nullptr; // 例如 wayland / offscreen
    if (want && *want) SDL_SetHint(SDL_HINT_VIDEODRIVER, want);
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        printf("SDL_Init FAILED: %s\n", SDL_GetError());
        return 1;
    }
    dump_driver();

    int W = 1024, H = 768;
    Uint32 flags = SDL_WINDOW_SHOWN;
    if (argc > 2 && strcmp(argv[2], "fullscreen") == 0) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

    SDL_Window *win = SDL_CreateWindow("probe", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, flags);
    if (!win) { printf("CreateWindow FAILED: %s\n", SDL_GetError()); SDL_Quit(); return 2; }
    int ww = 0, wh = 0; SDL_GetWindowSize(win, &ww, &wh);
    SDL_Surface *surf = SDL_GetWindowSurface(win);
    printf("window           : %dx%d (surface=%s)\n", ww, wh, surf ? "yes" : "no");

    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) {
        printf("accel renderer failed: %s -> trying software\n", SDL_GetError());
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!ren) { printf("CreateRenderer FAILED: %s\n", SDL_GetError()); SDL_DestroyWindow(win); SDL_Quit(); return 3; }
    SDL_RendererInfo ri; SDL_GetRendererInfo(ren, &ri);
    printf("renderer         : %s\n", ri.name);
    printf("renderer flags   : accel=%d vsync=%d target=%d\n",
           (ri.flags & SDL_RENDERER_ACCELERATED) != 0,
           (ri.flags & SDL_RENDERER_PRESENTVSYNC) != 0,
           (ri.flags & SDL_RENDERER_TARGETTEXTURE) != 0);

    // 画三块纯色 + 对角线，验证像素输出
    SDL_SetRenderDrawColor(ren, 10, 14, 19, 255); SDL_RenderClear(ren);
    SDL_Rect r1 = { 40, 40, ww / 3 - 60, wh / 2 - 60 };
    SDL_Rect r2 = { ww / 3 + 20, 40, ww / 3 - 60, wh / 2 - 60 };
    SDL_Rect r3 = { 2 * ww / 3, 40, ww / 3 - 60, wh / 2 - 60 };
    SDL_SetRenderDrawColor(ren, 61, 220, 132, 255); SDL_RenderFillRect(ren, &r1);
    SDL_SetRenderDrawColor(ren, 90, 167, 240, 255); SDL_RenderFillRect(ren, &r2);
    SDL_SetRenderDrawColor(ren, 245, 185, 66, 255); SDL_RenderFillRect(ren, &r3);
    SDL_SetRenderDrawColor(ren, 232, 238, 244, 255);
    SDL_RenderDrawLine(ren, 0, wh - 1, ww - 1, 0);
    SDL_RenderPresent(ren);

    // 读回一帧
    SDL_Surface *shot = SDL_CreateRGBSurfaceWithFormat(0, ww, wh, 32, SDL_PIXELFORMAT_ARGB8888);
    if (shot && SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ARGB8888, shot->pixels, shot->pitch) == 0) {
        const char *out = (argc > 3) ? argv[3] : "/tmp/probe.bmp";
        SDL_SaveBMP(shot, out);
        printf("readback         : %s\n", out);
    } else {
        printf("readback FAILED  : %s\n", SDL_GetError());
    }
    if (shot) SDL_FreeSurface(shot);

    SDL_Delay(1500);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    printf("OK\n");
    return 0;
}
