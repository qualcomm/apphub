# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Clipping scanner: opens windows / dialogs of QCOM-SmartDesk, screenshots them (PrintWindow, per-monitor DPI aware)
and reports controls that lie outside the dialog's client area, static / button texts that do not fit their control,
and dialogs larger than the work area.

usage: python tests/clip_scan.py <QCOM-SmartDesk.exe> <out_dir> <en|zh> <writer|sheet|slides|pdf|home|all> [first_id last_id]
Dialogs are opened by posting WM_COMMAND ids to the module window (every id of the module's range is tried); each new
top-level window is captured, checked and closed. Exit code 1 when a problem was found."""
import ctypes, ctypes.wintypes as wt, os, subprocess, sys, time
import win32gui, win32con, win32process
from PIL import Image

try:
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
except Exception:
    pass
user32, gdi32 = ctypes.windll.user32, ctypes.windll.gdi32
user32.GetDC.restype = ctypes.c_void_p
gdi32.CreateCompatibleDC.restype = ctypes.c_void_p
gdi32.CreateCompatibleBitmap.restype = ctypes.c_void_p
gdi32.CreateFontW.restype = ctypes.c_void_p
gdi32.SelectObject.restype = ctypes.c_void_p
for fn in (gdi32.SelectObject, gdi32.DeleteObject, gdi32.DeleteDC, user32.ReleaseDC, user32.DrawTextW, user32.PrintWindow, gdi32.GetDIBits):
    fn.argtypes = None

SKIP_CLASSES = {"#32768", "tooltips_class32", "SysShadow", "IME", "MSCTFIME UI", "Default IME"}


def capture(h, path):
    l, t, r, b = win32gui.GetWindowRect(h)
    w, hh = r - l, b - t
    hdc = user32.GetDC(h)
    mdc = gdi32.CreateCompatibleDC(ctypes.c_void_p(hdc))
    bmp = gdi32.CreateCompatibleBitmap(ctypes.c_void_p(hdc), w, hh)
    gdi32.SelectObject(ctypes.c_void_p(mdc), ctypes.c_void_p(bmp))
    user32.PrintWindow(h, ctypes.c_void_p(mdc), 2)

    class BIH(ctypes.Structure):
        _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG), ("biPlanes", wt.WORD), ("biBitCount", wt.WORD),
                    ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG),
                    ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD)]
    bi = BIH(ctypes.sizeof(BIH), w, -hh, 1, 32, 0, 0, 0, 0, 0, 0)
    buf = ctypes.create_string_buffer(w * hh * 4)
    gdi32.GetDIBits(ctypes.c_void_p(mdc), ctypes.c_void_p(bmp), 0, hh, buf, ctypes.byref(bi), 0)
    Image.frombuffer("RGBA", (w, hh), buf, "raw", "BGRA", 0, 1).convert("RGB").save(path)
    gdi32.DeleteObject(ctypes.c_void_p(bmp)); gdi32.DeleteDC(ctypes.c_void_p(mdc)); user32.ReleaseDC(h, ctypes.c_void_p(hdc))


def text_size(text, face, dpi, maxw=0, wrap=False, pt=9):
    """Size of the text in the given font (wrap: word-broken into maxw)."""
    text = text.replace("&&", "\0").replace("&", "").replace("\0", "&")
    hdc = user32.GetDC(None)
    f = gdi32.CreateFontW(-(pt * dpi // 72), 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 5, 0, face)
    old = gdi32.SelectObject(ctypes.c_void_p(hdc), ctypes.c_void_p(f))
    rc = wt.RECT(0, 0, maxw if wrap else 0, 0)
    flags = 0x400 | 0x800 | ((0x10) if wrap else 0)  # DT_CALCRECT | DT_NOPREFIX | DT_WORDBREAK
    if not wrap:
        flags |= 0x20  # DT_SINGLELINE
    user32.DrawTextW(ctypes.c_void_p(hdc), text, -1, ctypes.byref(rc), flags)
    gdi32.SelectObject(ctypes.c_void_p(hdc), ctypes.c_void_p(old)); gdi32.DeleteObject(ctypes.c_void_p(f)); user32.ReleaseDC(None, ctypes.c_void_p(hdc))
    return rc.right - rc.left, rc.bottom - rc.top


def children(h):
    out = []
    c = win32gui.GetWindow(h, win32con.GW_CHILD)
    while c:
        out.append(c)
        c = win32gui.GetWindow(c, win32con.GW_HWNDNEXT)
    return out


def check_window(h, lang):
    """Returns a list of problem strings for a dialog-like window."""
    probs = []
    dpi = user32.GetDpiForWindow(h)
    cl = win32gui.GetClientRect(h)
    cw, ch = cl[2], cl[3]
    wl, wtp, wr, wb = win32gui.GetWindowRect(h)
    mon = ctypes.windll.user32.MonitorFromWindow(h, 2)

    class MI(ctypes.Structure):
        _fields_ = [("cb", wt.DWORD), ("rc", wt.RECT), ("work", wt.RECT), ("fl", wt.DWORD)]
    mi = MI(); mi.cb = ctypes.sizeof(MI)
    ctypes.windll.user32.GetMonitorInfoW(mon, ctypes.byref(mi))
    wk = mi.work
    if wl < wk.left - 2 or wtp < wk.top - 2 or wr > wk.right + 2 or wb > wk.bottom + 2:
        probs.append(f"window {wl},{wtp},{wr},{wb} exceeds work area {wk.left},{wk.top},{wk.right},{wk.bottom}")
    cls = win32gui.GetClassName(h)
    face = "Microsoft YaHei UI" if (cls.startswith("QCSD") and lang == "zh") else "Segoe UI"
    kids = children(h)
    ccl = [win32gui.GetClassName(c).lower() for c in kids]
    # system message boxes / common dialogs size themselves: only check our own dialogs' texts
    system = cls == "#32770" and (set(ccl) <= {"static", "button"} or win32gui.GetWindowText(h) in ("Find", "Replace", "Open", "Save As", "Font", "Color", "查找", "替换", "打开", "另存为", "字体", "颜色"))
    for c in kids:
        if not win32gui.IsWindowVisible(c):
            continue
        ccls = win32gui.GetClassName(c)
        l, t, r, b = win32gui.GetWindowRect(c)
        (x0, y0) = win32gui.ScreenToClient(h, (l, t))
        (x1, y1) = win32gui.ScreenToClient(h, (r, b))
        txt = win32gui.GetWindowText(c)
        nm = f"{ccls}#{win32gui.GetDlgCtrlID(c)}'{txt[:30]}'"
        if x0 < -1 or y0 < -1 or x1 > cw + 1 or y1 > ch + 1:
            probs.append(f"outside client ({x0},{y0},{x1},{y1}) of {cw}x{ch}: {nm}")
        w, hh = x1 - x0, y1 - y0
        st = win32gui.GetWindowLong(c, win32con.GWL_STYLE)
        if not txt or system:
            continue
        up = ccls.upper()
        if up == "STATIC":
            kind = st & 0x1F
            if kind in (0, 1, 2, 0xC):  # SS_LEFT / CENTER / RIGHT / LEFTNOWORDWRAP
                if kind == 0xC:
                    tw, th = text_size(txt, face, dpi)
                    if tw > w + 1:
                        probs.append(f"static text wider than control ({tw}>{w}): {nm}")
                else:
                    tw, th = text_size(txt, face, dpi, w, True)
                    if th > hh + 2:
                        probs.append(f"static text taller than control ({th}>{hh}): {nm}")
        elif up == "BUTTON":
            kind = st & 0xF
            ml = bool(st & 0x2000)
            if kind in (0, 1):
                tw, th = text_size(txt, face, dpi)
                if tw + 8 * dpi // 96 > w:
                    probs.append(f"button label wider than button ({tw}+pad>{w}): {nm}")
            elif kind in (2, 3, 4, 5, 6, 9):
                avail = w - 20 * dpi // 96
                tw, th = text_size(txt, face, dpi, avail, ml)
                if (not ml and tw > avail) or (ml and th > hh + 2):
                    probs.append(f"check/radio text does not fit ({tw}>{avail}): {nm}")
    return probs


class Session:
    def __init__(self, exe, args, lang, want_cls):
        self.exe, self.args, self.lang, self.want_cls = exe, args, lang, want_cls
        self.start()

    def tops(self):
        out = []

        def cb(h, _):
            if win32gui.IsWindowVisible(h) and win32process.GetWindowThreadProcessId(h)[1] == self.proc.pid \
                    and win32gui.GetClassName(h) not in SKIP_CLASSES:
                out.append(h)
            return True
        win32gui.EnumWindows(cb, None)
        return out

    def start(self):
        self.proc = subprocess.Popen([self.exe, "--lang", self.lang] + self.args)
        self.main = 0
        for _ in range(60):
            time.sleep(0.4)
            for h in self.tops():
                if win32gui.GetClassName(h) == self.want_cls:
                    self.main = h
            if self.main:
                break
        time.sleep(1.2)
        self.base = set(self.tops())

    def alive(self):
        return self.proc.poll() is None and win32gui.IsWindow(self.main)

    def close_extras(self):
        for _ in range(6):
            extra = [h for h in self.tops() if h not in self.base]
            if not extra:
                return True
            for h in extra:
                win32gui.PostMessage(h, win32con.WM_CLOSE, 0, 0)
                win32gui.PostMessage(h, win32con.WM_COMMAND, 2, 0)  # IDCANCEL
            time.sleep(0.4)
        return False

    def stop(self):
        if self.proc.poll() is None:
            self.proc.kill()


def sweep(exe, out, lang, kind, ids, args, want_cls, setup=None, delay=0.5):
    os.makedirs(out, exist_ok=True)
    s = Session(exe, args, lang, want_cls)
    if setup:
        setup(s)
    bad = []
    n = 0
    for i in ids:
        if not s.alive():
            s.stop()
            s = Session(exe, args, lang, want_cls)
            if setup:
                setup(s)
        win32gui.PostMessage(s.main, win32con.WM_COMMAND, i, 0)
        t0 = time.time()
        extra = []
        while time.time() - t0 < delay:
            time.sleep(0.1)
            extra = [h for h in s.tops() if h not in s.base]
            if extra:
                time.sleep(0.5)
                extra = [h for h in s.tops() if h not in s.base]
                break
        for k, h in enumerate(extra):
            name = f"{kind}_{lang}_{i}" + (f"_{k}" if k else "")
            title = win32gui.GetWindowText(h)
            try:
                capture(h, os.path.join(out, name + ".png"))
                p = check_window(h, lang)
            except Exception as e:
                p = [f"error {e}"]
            n += 1
            print(f"[{kind}/{lang}] id {i} class={win32gui.GetClassName(h)} title={title!r} -> {'OK' if not p else 'PROBLEMS'}", flush=True)
            for q in p:
                print("    " + q, flush=True)
                bad.append((i, title, q))
        if extra and not s.close_extras():
            s.stop()
            s = Session(exe, args, lang, want_cls)
            if setup:
                setup(s)
    s.stop()
    print(f"[{kind}/{lang}] {n} windows opened, {len(bad)} problems")
    return bad


if __name__ == "__main__":
    exe, out, lang, which = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4]
    lo = int(sys.argv[5]) if len(sys.argv) > 5 else None
    hi = int(sys.argv[6]) if len(sys.argv) > 6 else None
    common = [i for i in list(range(100, 109)) if i not in (100, 101, 102, 103, 104, 105, 106)] + [111, 113, 114, 136, 137, 240, 241, 242, 243]
    kinds = {
        "writer": (["--writer"], "QCSDWriterWnd", range(1000, 1200)),
        "sheet": (["--sheet"], "QCSDSheetWnd", range(2000, 2420)),
        "slides": (["--slides"], "QCSDSlidesWnd", range(3000, 3460)),
        "pdf": ([os.path.abspath("tests/pdfedit/word.pdf")], "QCSDPdfWnd", range(4000, 4560)),
    }
    bad = []
    for k, (args, cls, rng) in kinds.items():
        if which not in (k, "all"):
            continue
        ids = list(common) + (list(range(lo, hi + 1)) if lo else list(rng))
        bad += sweep(exe, out, lang, k, ids, args, cls)
    sys.exit(1 if bad else 0)
