#!/usr/bin/env python3
# 验证 SDL2 在 Weston 下能否把两个窗口分别全屏到两块屏
import ctypes

SDL = ctypes.CDLL("libSDL2-2.0.so.0")

def proto(name, res, *args):
    f = getattr(SDL, name)
    f.argtypes = list(args)
    f.restype = res
    return f

SDL_Init = proto("SDL_Init", ctypes.c_int, ctypes.c_uint32)
SDL_GetError = proto("SDL_GetError", ctypes.c_char_p)
SDL_GetNumVideoDisplays = proto("SDL_GetNumVideoDisplays", ctypes.c_int)
SDL_CreateWindow = proto("SDL_CreateWindow", ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_uint32)
SDL_CreateRenderer = proto("SDL_CreateRenderer", ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_uint32)
SDL_SetWindowPosition = proto("SDL_SetWindowPosition", None, ctypes.c_void_p, ctypes.c_int, ctypes.c_int)
SDL_SetWindowFullscreen = proto("SDL_SetWindowFullscreen", ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32)
SDL_GetWindowDisplayIndex = proto("SDL_GetWindowDisplayIndex", ctypes.c_int, ctypes.c_void_p)
SDL_GetWindowSize = proto("SDL_GetWindowSize", None, ctypes.c_void_p, ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int))
SDL_SetRenderDrawColor = proto("SDL_SetRenderDrawColor", ctypes.c_int, ctypes.c_void_p, ctypes.c_uint8, ctypes.c_uint8, ctypes.c_uint8, ctypes.c_uint8)
SDL_RenderClear = proto("SDL_RenderClear", ctypes.c_int, ctypes.c_void_p)
SDL_RenderPresent = proto("SDL_RenderPresent", None, ctypes.c_void_p)
SDL_RenderReadPixels = proto("SDL_RenderReadPixels", ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_int)
SDL_Delay = proto("SDL_Delay", None, ctypes.c_uint32)
SDL_DestroyWindow = proto("SDL_DestroyWindow", None, ctypes.c_void_p)
SDL_Quit = proto("SDL_Quit", None)

print("init", SDL_Init(0x20), "displays", SDL_GetNumVideoDisplays())

def make(disp, color):
    x = 0x2FFF0000 | disp
    w = SDL_CreateWindow(f"probe{disp}".encode(), x, 0, 1024, 768, 0)
    err = SDL_GetError().decode()
    print(f"win{disp}", w, ("err=" + err) if not w else "")
    SDL_SetWindowPosition(w, disp * 1024, 0)
    r = SDL_CreateRenderer(w, -1, 0x00000002 | 0x00000004)
    print(f"ren{disp}", r)
    SDL_SetRenderDrawColor(r, *color, 255)
    SDL_RenderClear(r)
    ww, hh = ctypes.c_int(), ctypes.c_int()
    SDL_GetWindowSize(w, ctypes.byref(ww), ctypes.byref(hh))
    print(f"size{disp}", ww.value, hh.value, "dispIndex", SDL_GetWindowDisplayIndex(w))
    return w, r

w0, r0 = make(0, (30, 180, 110))
w1, r1 = make(1, (60, 110, 210))

# 读回两张窗口的内容，确认渲染的是不同画面
for i, (w, r) in enumerate(((w0, r0), (w1, r1))):
    buf = ctypes.create_string_buffer(1024 * 768 * 4)
    rc = SDL_RenderReadPixels(r, None, 0x16462004, buf, 1024 * 4)
    data = bytes(buf)
    rgb = bytearray(1024 * 768 * 3)
    for j in range(1024 * 768):
        rgb[j * 3:j * 3 + 3] = data[j * 4:j * 4 + 3]
    with open(f"/tmp/probe{i}.ppm", "wb") as f:
        f.write(b"P6\n1024 768\n255\n")
        f.write(bytes(rgb))
    print(f"readpx{i} rc={rc} first={data[0:4].hex()}")

SDL_RenderPresent(r0)
SDL_RenderPresent(r1)
SDL_Delay(300)
SDL_DestroyWindow(w0)
SDL_DestroyWindow(w1)
SDL_Quit()
print("DONE")
