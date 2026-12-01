import ctypes, os, sys, time

lib = "libSDL2-2.0.so.0"
sdl = ctypes.CDLL(lib)
sdl.SDL_GetError.restype = ctypes.c_char_p

class Rect(ctypes.Structure):
    _fields_ = [("x", ctypes.c_int), ("y", ctypes.c_int), ("w", ctypes.c_int), ("h", ctypes.c_int)]

sdl.SDL_GetCurrentVideoDriver.restype = ctypes.c_char_p
sdl.SDL_GetNumVideoDisplays.restype = ctypes.c_int
sdl.SDL_GetDisplayBounds.argtypes = [ctypes.c_int, ctypes.POINTER(Rect)]
sdl.SDL_GetDisplayName.restype = ctypes.c_char_p
sdl.SDL_GetDisplayName.argtypes = [ctypes.c_int]
sdl.SDL_CreateWindow.restype = ctypes.c_void_p
sdl.SDL_CreateWindow.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int,
                                 ctypes.c_int, ctypes.c_int, ctypes.c_uint32]
sdl.SDL_GetWindowSize.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int)]
sdl.SDL_CreateRenderer.restype = ctypes.c_void_p
sdl.SDL_CreateRenderer.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_uint32]
sdl.SDL_RenderFillRect.argtypes = [ctypes.c_void_p, ctypes.POINTER(Rect)]
sdl.SDL_DestroyRenderer.argtypes = [ctypes.c_void_p]
sdl.SDL_DestroyWindow.argtypes = [ctypes.c_void_p]

def err():
    return sdl.SDL_GetError().decode("utf-8", "replace")

rc = sdl.SDL_Init(0x20)  # SDL_INIT_VIDEO
print("SDL_Init:", rc, err() if rc else "")
print("driver  :", sdl.SDL_GetCurrentVideoDriver())
n = sdl.SDL_GetNumVideoDisplays()
print("displays:", n)
for i in range(n):
    r = Rect()
    sdl.SDL_GetDisplayBounds(i, ctypes.byref(r))
    print("  display %d: %d,%d %dx%d name=%s" % (i, r.x, r.y, r.w, r.h, sdl.SDL_GetDisplayName(i)))

win = sdl.SDL_CreateWindow(b"probe", 0x2FFF0000, 0x2FFF0000, 1024, 768, 0x4)  # SHOWN
print("window  :", hex(win) if win else "NULL", "" if win else err())
if win:
    w = ctypes.c_int(); h = ctypes.c_int()
    sdl.SDL_GetWindowSize(win, ctypes.byref(w), ctypes.byref(h))
    print("winsize :", w.value, "x", h.value)
    ren = sdl.SDL_CreateRenderer(win, -1, 2 | 4)  # ACCELERATED | PRESENTVSYNC
    print("renderer:", hex(ren) if ren else "NULL", "" if ren else err())
    if ren:
        sdl.SDL_SetRenderDrawColor(ren, 10, 14, 19, 255)
        sdl.SDL_RenderClear(ren)
        for i, c in enumerate([(61,220,132), (90,167,240), (245,185,66)]):
            r = Rect(); r.x = 40 + i * 320; r.y = 60; r.w = 280; r.h = 300
            sdl.SDL_SetRenderDrawColor(ren, *c, 255)
            sdl.SDL_RenderFillRect(ren, ctypes.byref(r))
        sdl.SDL_RenderPresent(ren)
        time.sleep(1.2)
        sdl.SDL_DestroyRenderer(ren)
    sdl.SDL_DestroyWindow(win)
sdl.SDL_Quit()
print("OK")
