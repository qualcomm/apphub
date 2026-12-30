# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""UI smoke test helper: start QCOM-SmartDesk with arguments, capture the top window via PrintWindow.
usage: python tests/shot.py <out.png> <wait_seconds> <exe> [args...]"""
import ctypes, ctypes.wintypes as wt, subprocess, sys, time
from PIL import Image

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))  # per-monitor v2: capture the whole window at high DPI
out, wait, exe, args = sys.argv[1], float(sys.argv[2]), sys.argv[3], sys.argv[4:]
proc = subprocess.Popen([exe] + args)
time.sleep(wait)
found = []
EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)
def cb(h, l):
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(h, ctypes.byref(pid))
    if pid.value == proc.pid and user32.IsWindowVisible(h):
        found.append(h)
    return True
user32.EnumWindows(EnumProc(cb), 0)
if not found:
    print("no window"); proc.kill(); sys.exit(1)
h = found[0]
r = wt.RECT()
user32.GetWindowRect(h, ctypes.byref(r))
w, hh = r.right - r.left, r.bottom - r.top
hdc = user32.GetDC(h)
mdc = gdi32.CreateCompatibleDC(hdc)
bmp = gdi32.CreateCompatibleBitmap(hdc, w, hh)
gdi32.SelectObject(mdc, bmp)
user32.PrintWindow(h, mdc, 2)
class BIH(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG), ("biPlanes", wt.WORD), ("biBitCount", wt.WORD),
                ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG),
                ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD)]
bi = BIH(ctypes.sizeof(BIH), w, -hh, 1, 32, 0, 0, 0, 0, 0, 0)
buf = ctypes.create_string_buffer(w * hh * 4)
gdi32.GetDIBits(mdc, bmp, 0, hh, buf, ctypes.byref(bi), 0)
Image.frombuffer("RGBA", (w, hh), buf, "raw", "BGRA", 0, 1).convert("RGB").save(out)
print("saved", out, w, hh, "windows:", len(found))
proc.kill()
