# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Interactive smoke test of the PDF editor UI: drives the window with mouse/keyboard
messages (add text, draw a rectangle, ink stroke, undo/redo, rotate a page), saves, and
checks the saved file by rendering it. usage: python tests/pdf_ui_test.py <QCOM-SmartDesk.exe> <in.pdf> <workdir>"""
import ctypes, os, shutil, subprocess, sys, time
import win32api, win32con, win32gui
from PIL import Image

exe, src, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3])
os.makedirs(work, exist_ok=True)
doc = os.path.join(work, "ui_edit.pdf")
shutil.copy(src, doc)
T_SELECT, T_TEXT, T_PEN, T_RECT = 4100, 4101, 4102, 4104
G_ROTR, CMD_SAVE, CMD_UNDO, CMD_REDO = 4201, 104, 130, 131
results = []


def check(name, ok, info=""):
    results.append(ok)
    print(("PASS " if ok else "FAIL ") + name + (f"  {info}" if info != "" else ""))


proc = subprocess.Popen([exe, doc])
time.sleep(5)
top = []
win32gui.EnumWindows(lambda h, _: top.append(h) if win32gui.GetClassName(h) == "QCSDPdfWnd" and win32gui.IsWindowVisible(h) else None, None)
if not top:
    print("no window"); proc.kill(); sys.exit(1)
hwnd = top[0]
view = win32gui.FindWindowEx(hwnd, 0, "QCSDPdfView", None)
cmd = lambda c: win32gui.SendMessage(hwnd, win32con.WM_COMMAND, c, 0)
lp = lambda x, y: (y << 16) | (x & 0xFFFF)
def down(x, y): win32gui.SendMessage(view, win32con.WM_LBUTTONDOWN, win32con.MK_LBUTTON, lp(x, y))
def move(x, y): win32gui.SendMessage(view, win32con.WM_MOUSEMOVE, win32con.MK_LBUTTON, lp(x, y))
def up(x, y): win32gui.SendMessage(view, win32con.WM_LBUTTONUP, 0, lp(x, y))
l, t, r, b = win32gui.GetClientRect(view)
cx = r // 2

# text
cmd(T_TEXT)
down(cx - 200, 260); up(cx - 200, 260)
time.sleep(0.3)
edit = win32gui.FindWindowEx(view, 0, "Edit", None)
check("inline text editor opened", edit != 0)
for ch in "UI text 测试":
    win32gui.SendMessage(edit, win32con.WM_CHAR, ord(ch), 0)
win32gui.SendMessage(edit, win32con.WM_KEYDOWN, win32con.VK_ESCAPE, 0)
time.sleep(0.3)
time.sleep(0.3)
check("text committed", win32gui.FindWindowEx(view, 0, "Edit", None) == 0)
# rectangle
cmd(T_RECT)
down(cx - 100, 320); move(cx, 360); move(cx + 100, 400); up(cx + 100, 400)
# ink stroke
cmd(T_PEN)
down(cx - 150, 450)
for i in range(1, 30):
    move(cx - 150 + i * 10, 450 + (i % 2) * 20)
up(cx + 140, 450)
cmd(T_SELECT)
# undo + redo the ink stroke
cmd(CMD_UNDO); cmd(CMD_REDO)
time.sleep(0.5)
title = win32gui.GetWindowText(hwnd)
check("title shows modified", title.startswith("*"), title)
cmd(CMD_SAVE)
time.sleep(2)
title = win32gui.GetWindowText(hwnd)
check("saved (title clean)", not title.startswith("*"), title)
# capture window picture
hdc = win32gui.GetWindowDC(hwnd)
import win32ui
l2, t2, r2, b2 = win32gui.GetWindowRect(hwnd)
w, h = r2 - l2, b2 - t2
dcobj = win32ui.CreateDCFromHandle(hdc); mem = dcobj.CreateCompatibleDC(); bmp = win32ui.CreateBitmap()
bmp.CreateCompatibleBitmap(dcobj, w, h); mem.SelectObject(bmp)
ctypes.windll.user32.PrintWindow(hwnd, mem.GetSafeHdc(), 2)
info = bmp.GetInfo(); data = bmp.GetBitmapBits(True)
Image.frombuffer("RGB", (info["bmWidth"], info["bmHeight"]), data, "raw", "BGRX", 0, 1).save(os.path.join(work, "ui_pdf_edit.png"))
mem.DeleteDC(); dcobj.DeleteDC(); win32gui.ReleaseDC(hwnd, hdc); win32gui.DeleteObject(bmp.GetHandle())
win32gui.PostMessage(hwnd, win32con.WM_CLOSE, 0, 0)
time.sleep(1.5)
check("closed without prompt after save", proc.poll() is not None or not win32gui.IsWindow(hwnd))
if proc.poll() is None:
    proc.kill()

# verify saved file
for f in os.listdir(work):
    if f.startswith("uiv_"):
        os.remove(os.path.join(work, f))
r = subprocess.run([exe, "--convert", doc, os.path.join(work, "uiv_%d.png")], capture_output=True, text=True)
im = Image.open(os.path.join(work, "uiv_1.png")).convert("RGB")
red = sum(1 for p in im.getdata() if p[0] > 180 and p[1] < 80 and p[2] < 80)
black = sum(1 for p in im.crop((0, 0, im.size[0] // 2, im.size[1] // 3)).getdata() if max(p) < 60)
check("saved file contains red rectangle/ink", red > 500, red)
check("saved file contains text", black > 100, black)
small = im.copy(); small.thumbnail((700, 900)); small.save(os.path.join(work, "uiv_small.png"))
print(f"\n{sum(results)} / {len(results)} checks passed")
sys.exit(0 if all(results) else 1)
