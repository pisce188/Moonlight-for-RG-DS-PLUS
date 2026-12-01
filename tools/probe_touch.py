#!/usr/bin/env python3
"""Probe which SDL events a finger tap produces on the lower panel.

Run on the device:
  XDG_RUNTIME_DIR=/var/run WAYLAND_DISPLAY=wayland-0 python3 -u probe_touch.py
Tap / drag on the lower screen while it runs for 25 seconds.
"""
import ctypes
import struct
import sys
import time

SDL_INIT_VIDEO = 0x20
SDL_INIT_EVENTS = 0x4000

SDL = ctypes.CDLL("libSDL2-2.0.so.0")
SDL.SDL_Init.argtypes = [ctypes.c_uint32]
SDL.SDL_CreateWindow.restype = ctypes.c_void_p
SDL.SDL_CreateWindow.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int,
                                 ctypes.c_int, ctypes.c_int, ctypes.c_uint32]
SDL.SDL_SetWindowFullscreen.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
SDL.SDL_PollEvent.argtypes = [ctypes.c_void_p]
SDL.SDL_GetNumTouchDevices.restype = ctypes.c_int
SDL.SDL_GetNumTouchDevices.argtypes = []

NAMES = {
    0x401: "MOUSEBUTTONDOWN", 0x402: "MOUSEBUTTONUP", 0x400: "MOUSEMOTION",
    0x700: "FINGERDOWN", 0x701: "FINGERMOTION", 0x702: "FINGERUP",
    0x500: "JOYAXISMOTION", 0x602: "CONTROLLERBUTTONDOWN", 0x605: "CONTROLLERDEVICEADDED",
    0x100: "KEYDOWN", 0x101: "KEYUP", 0x200: "QUIT",
}


def main():
    rc = SDL.SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)
    print(f"SDL_Init rc={rc}", flush=True)
    win = SDL.SDL_CreateWindow(b"touch-probe", 0x2FFF0001, 0, 1024, 768, 0)
    print(f"window={bool(win)}", flush=True)
    time.sleep(0.4)
    SDL.SDL_SetWindowFullscreen(win, 1)
    print(f"touchDevices={SDL.SDL_GetNumTouchDevices()}", flush=True)
    print("tap the LOWER screen now (25s)...", flush=True)

    buf = ctypes.create_string_buffer(64)
    deadline = time.time() + 25
    seen = 0
    while time.time() < deadline:
        if SDL.SDL_PollEvent(buf):
            etype = struct.unpack_from("<I", buf, 0)[0]
            name = NAMES.get(etype, f"0x{etype:x}")
            extra = ""
            if etype == 0x400:  # motion: x,y at 20,24
                extra = f" x={struct.unpack_from('<i', buf, 20)[0]} y={struct.unpack_from('<i', buf, 24)[0]}"
            elif etype in (0x401, 0x402):
                extra = (f" x={struct.unpack_from('<i', buf, 20)[0]}"
                         f" y={struct.unpack_from('<i', buf, 24)[0]}"
                         f" btn={buf[16]}")
            elif etype == 0x100:
                extra = f" scancode={struct.unpack_from('<i', buf, 16)[0]}"
            print(name + extra, flush=True)
            seen += 1
        else:
            time.sleep(0.005)
    print(f"done, {seen} events", flush=True)


if __name__ == "__main__":
    main()
