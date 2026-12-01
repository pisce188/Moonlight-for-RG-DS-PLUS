#!/usr/bin/env python3
"""Read raw touch events from the gt9xx node to learn its coordinate range."""
import select
import struct
import sys
import time

DEV = sys.argv[1] if len(sys.argv) > 1 else "/dev/input/event1"
FMT = "llHHi"          # timeval (2x long) + type + code + value
SIZE = struct.calcsize(FMT)

CODES = {0: "ABS_X", 1: "ABS_Y", 0x18: "ABS_PRESSURE", 0x35: "MT_X", 0x36: "MT_Y",
         0x39: "TRACKING_ID", 0x3c: "MT_TOOL", 0x14a: "BTN_TOUCH", 0x145: "BTN_TOOL_FINGER"}


def main():
    fd = open(DEV, "rb", buffering=0)
    print(f"listening on {DEV}", flush=True)
    deadline = time.time() + 25
    n = 0
    while time.time() < deadline:
        if not select.select([fd], [], [], 0.2)[0]:
            continue
        data = fd.read(SIZE)
        if not data or len(data) < SIZE:
            continue
        _, _, etype, code, value = struct.unpack(FMT, data)
        if etype in (0, 4):
            continue
        name = CODES.get(code, f"code{code}")
        print(f"type={etype} {name}={value}", flush=True)
        n += 1
    print(f"done, {n} events", flush=True)


if __name__ == "__main__":
    main()
