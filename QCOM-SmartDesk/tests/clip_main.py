# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Screenshots the start page and the Writer/Sheet/Slides/PDF main windows at the default and a small size, per ribbon tab.
usage: python tests/clip_main.py <exe> <out_dir> <en|zh> [width height]"""
import os, sys, time, win32gui, win32con
sys.path.insert(0, os.path.dirname(__file__))
from clip_scan import Session, capture

exe, out, lang = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3]
sizes = [None, (1000, 650)] if len(sys.argv) < 5 else [(int(sys.argv[4]), int(sys.argv[5]))]
os.makedirs(out, exist_ok=True)
apps = {"home": ([], "QCSDHomeWnd"), "writer": (["--writer"], "QCSDWriterWnd"), "sheet": (["--sheet"], "QCSDSheetWnd"),
        "slides": (["--slides"], "QCSDSlidesWnd"), "pdf": ([os.path.abspath("tests/pdfedit/word.pdf")], "QCSDPdfWnd")}
def find_ribbon(h):
    res = []
    def cb(c, _):
        r = win32gui.GetWindowRect(c)
        if win32gui.GetClassName(c).lower().find("ribbon") >= 0: res.append(c)
        return True
    win32gui.EnumChildWindows(h, cb, None)
    return res
for name, (args, cls) in apps.items():
    s = Session(exe, args, lang, cls)
    for sz in sizes:
        win32gui.ShowWindow(s.main, win32con.SW_RESTORE)
        if sz:
            win32gui.SetWindowPos(s.main, 0, 20, 20, sz[0], sz[1], 4)
        time.sleep(0.8)
        tag = f"{name}_{lang}_{'def' if not sz else '%dx%d' % sz}"
        capture(s.main, os.path.join(out, tag + ".png"))
        rb = find_ribbon(s.main)
        if rb:
            rr = win32gui.GetClientRect(rb[0]); 
            # click along the tab row to select each tab
            cl = [(win32gui.GetClassName(c)) for c in rb]
            print(tag, "ribbon", cl, rr)
    s.stop()
