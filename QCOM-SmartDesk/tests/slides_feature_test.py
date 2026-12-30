# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Feature test of QCOM-SmartDesk Slides against the reference presentation app (needs it + pywin32 + PIL).

1. the reference app builds a deck with transitions, animations, a table, speaker notes, preset shapes,
   gradient / shadow, a cropped picture, a group and a rotated shape; QCOM-SmartDesk converts it
   (pptx -> pptx and -> png) and the reference app checks that every feature survived.
2. The QCOM-SmartDesk editor UI is driven with WM_COMMAND / mouse messages: a new deck gets a table,
   transitions, animations, notes, shapes, a group and a theme colour scheme, is saved, and
   the reference app verifies the saved file.
3. Slide show: transitions and animations are played and checked by pixel sampling; the
   presenter view (current / next slide, notes, timer) is opened.
4. Slide sorter view and master/layout preservation of an imported template.
usage: python tests/slides_feature_test.py <QCOM-SmartDesk.exe> <work_dir>
"""
import ctypes, os, subprocess, sys, time, zipfile
import win32api, win32con, win32gui
import win32com.client as win32
from PIL import Image

exe, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(work, exist_ok=True)
P = lambda n: os.path.join(work, n)
results = []
user32 = ctypes.windll.user32
try:
    user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
except Exception:
    pass


def check(name, ok, info=""):
    results.append((name, bool(ok)))
    print(("PASS " if ok else "FAIL ") + name + (f"  {info}" if info != "" else ""), flush=True)


def conv(src, dst):
    if os.path.exists(dst):
        os.remove(dst)
    r = subprocess.run([exe, "--convert", src, dst], capture_output=True, text=True, timeout=180)
    return r.returncode == 0 and (os.path.exists(dst) or "%d" in dst)


def powerpoint():
    for attempt in range(2):
        try:
            return win32.DispatchEx("PowerPoint.Application")
        except Exception:
            if attempt:
                raise
            time.sleep(3)


def open_pres(pp, f):
    for attempt in range(2):
        try:
            return pp.Presentations.Open(os.path.abspath(f), True, False, False)
        except Exception as e:
            if attempt or "RPC" not in str(e):
                raise
            time.sleep(3)


def notes_text(sl):
    try:
        for sh in sl.NotesPage.Shapes:
            if sh.Type == 14 and sh.PlaceholderFormat.Type == 2:  # ppPlaceholderBody
                return sh.TextFrame.TextRange.Text
    except Exception:
        pass
    return ""


def effects(sl):
    out = []
    seq = sl.TimeLine.MainSequence
    for i in range(1, seq.Count + 1):
        e = seq.Item(i)
        out.append((e.Shape.Name, e.EffectType, bool(e.Exit), round(e.Timing.Duration, 2), e.Timing.TriggerType))
    return out


# ------------------------------------------------------------------ 1. PPTX -> QCOM-SmartDesk -> PPTX
src = P("pp_features.pptx")
img = P("crop.png")
Image.new("RGB", (200, 100), (30, 160, 90)).save(img)
pp = powerpoint()
orig = {}
try:
    pres = pp.Presentations.Add(False)
    s1 = pres.Slides.Add(1, 1)
    s1.Shapes(1).TextFrame.TextRange.Text = "Feature deck"
    s1.Shapes(2).TextFrame.TextRange.Text = "Transitions and more"
    s1.SlideShowTransition.EntryEffect = 3849  # ppEffectFadeSmoothly
    s1.SlideShowTransition.Duration = 1.5
    s1.NotesPage.Shapes.Placeholders(2).TextFrame.TextRange.Text = "Speaker notes line 1\rLine 2"
    s2 = pres.Slides.Add(2, 2)
    s2.Shapes(1).TextFrame.TextRange.Text = "Animated"
    s2.Shapes(2).TextFrame.TextRange.Text = "First\rSecond"
    box = s2.Shapes.AddShape(1, 500, 300, 150, 80)
    box.Name = "Box"
    seq = s2.TimeLine.MainSequence
    seq.AddEffect(s2.Shapes(1), 10, 0, 1)  # fade, on click
    e2 = seq.AddEffect(s2.Shapes(2), 2, 0, 3)  # fly in, after previous
    e3 = seq.AddEffect(box, 22, 0, 1)  # wipe
    e3.Exit = -1
    e4 = seq.AddEffect(box, 53, 0, 2)  # zoom, with previous
    e4.Timing.Duration = 0.75
    s2.SlideShowTransition.EntryEffect = 3853  # push
    s3 = pres.Slides.Add(3, 12)  # blank
    tbl = s3.Shapes.AddTable(3, 4, 40, 40, 480, 120)
    tbl.Name = "Tbl"
    t = tbl.Table
    for r in range(1, 4):
        for c in range(1, 5):
            t.Cell(r, c).Shape.TextFrame.TextRange.Text = f"R{r}C{c}"
    t.Cell(2, 1).Merge(t.Cell(2, 2))
    shapes = {"Pent": 12, "Hex": 10, "Star": 92, "Chev": 52, "Call": 105, "Heart": 21, "Cloud": 179, "Diam": 4}
    x = 40
    for nm, k in shapes.items():
        sh = s3.Shapes.AddShape(k, x, 200, 70, 60)
        sh.Name = nm
        x += 80
    g = s3.Shapes.AddShape(1, 40, 300, 120, 60)
    g.Name = "Grad"
    g.Fill.TwoColorGradient(1, 1)
    g.Fill.ForeColor.RGB = 0x0000FF
    g.Fill.BackColor.RGB = 0xFF0000
    g.Shadow.Visible = -1
    rot = s3.Shapes.AddShape(1, 200, 300, 100, 50)
    rot.Name = "Rot"
    rot.Rotation = 30
    pic = s3.Shapes.AddPicture(img, False, True, 340, 300, 200, 100)
    pic.Name = "Pic"
    pic.PictureFormat.CropLeft = 40
    a = s3.Shapes.AddShape(9, 560, 300, 60, 60); a.Name = "GA"
    b = s3.Shapes.AddShape(9, 630, 300, 60, 60); b.Name = "GB"
    grp = s3.Shapes.Range(["GA", "GB"]).Group()
    grp.Name = "Grp"
    s4 = pres.Slides.Add(4, 2)
    s4.Shapes(1).TextFrame.TextRange.Text = "Hidden"
    s4.SlideShowTransition.Hidden = -1
    s4.SlideShowTransition.AdvanceOnTime = -1
    s4.SlideShowTransition.AdvanceTime = 3
    pres.SaveAs(src, 24)
    for sl in pres.Slides:
        orig[sl.SlideIndex] = (sl.SlideShowTransition.EntryEffect, round(sl.SlideShowTransition.Duration, 2), effects(sl))
        orig["layout%d" % sl.SlideIndex] = sl.CustomLayout.Name
    orig["accent1"] = pres.SlideMaster.Theme.ThemeColorScheme(5).RGB
    pres.Close()
except Exception as e:
    check("reference app builds PPTX: the feature deck", False, e)

check("QCOM-SmartDesk converts the feature deck (pptx)", conv(src, P("pp_features_q.pptx")))
check("QCOM-SmartDesk renders the feature deck (png)", conv(src, P("pp_features_%d.png")) and os.path.exists(P("pp_features_3.png")))
if os.path.exists(P("pp_features_3.png")):
    im = Image.open(P("pp_features_3.png")).convert("RGB")
    # gradient shape (red at the top -> blue at the bottom) at (40..160, 300..360) pt of a 960 x 540 pt slide
    k = im.width / 960.0
    top = im.getpixel((int(100 * k), int(303 * k)))
    bottom = im.getpixel((int(100 * k), int(357 * k)))
    check("  gradient fill rendered", top[0] > top[2] + 60 and bottom[2] > bottom[0] + 60, (top, bottom))
    tblpx = im.getpixel((int(60 * k), int(55 * k)))
    acc = orig.get("accent1", 0)
    want = (acc & 255, (acc >> 8) & 255, (acc >> 16) & 255)
    check("  table header rendered with the style colour", all(abs(a - b) < 12 for a, b in zip(tblpx, want)), (tblpx, want))
    band = im.getpixel((int(300 * k), int(130 * k)))
    check("  table body rendered with the banded style tint", band != tblpx and min(band) > 150, band)
try:
    pres = open_pres(pp, P("pp_features_q.pptx"))
    check("reference app opens PPTX: the QCOM-SmartDesk file", pres.Slides.Count == 4, pres.Slides.Count)
    for sl in pres.Slides:
        i = sl.SlideIndex
        if i not in orig:
            continue
        ee, du, ef = orig[i]
        st = sl.SlideShowTransition
        check(f"  slide {i} transition kept", st.EntryEffect == ee and abs(st.Duration - du) < 0.05, (st.EntryEffect, st.Duration, ee, du))
        got = effects(sl)
        check(f"  slide {i} animations kept", got == ef, (got, ef))
    s1, s2, s3, s4 = [pres.Slides(i) for i in range(1, 5)]
    check("  speaker notes kept", notes_text(s1).replace("\r", "\n") == "Speaker notes line 1\nLine 2", repr(notes_text(s1)))
    check("  layouts kept", s1.CustomLayout.Name == orig.get("layout1") and s2.CustomLayout.Name == orig.get("layout2") and s3.CustomLayout.Name == orig.get("layout3"),
          (s1.CustomLayout.Name, s2.CustomLayout.Name, s3.CustomLayout.Name))
    check("  title placeholder kept", s1.Shapes(1).Type == 14 and s1.Shapes(1).PlaceholderFormat.Type in (1, 3), s1.Shapes(1).Type)
    names = {sh.Name: sh for sh in s3.Shapes}
    tb = names.get("Tbl")
    ok = tb is not None and tb.HasTable and tb.Table.Rows.Count == 3 and tb.Table.Columns.Count == 4
    check("  table kept", ok)
    if ok:
        check("  table cell text", tb.Table.Cell(3, 4).Shape.TextFrame.TextRange.Text == "R3C4", tb.Table.Cell(3, 4).Shape.TextFrame.TextRange.Text)
        check("  table merge kept", tb.Table.Cell(2, 1).Shape.Width > tb.Table.Cell(1, 1).Shape.Width * 1.5, (tb.Table.Cell(2, 1).Shape.Width, tb.Table.Cell(1, 1).Shape.Width))
    for nm, k in shapes.items():
        sh = names.get(nm)
        check(f"  shape {nm} kept", sh is not None and sh.AutoShapeType == k, sh.AutoShapeType if sh else None)
    g = names.get("Grad")
    check("  gradient kept", g is not None and g.Fill.Type == 3, g.Fill.Type if g else None)
    check("  shadow kept", g is not None and g.Shadow.Visible == -1)
    r = names.get("Rot")
    check("  rotation kept", r is not None and abs(r.Rotation - 30) < 0.5, r.Rotation if r else None)
    pc = names.get("Pic")
    check("  picture crop kept", pc is not None and abs(pc.PictureFormat.CropLeft - 40) < 1.5, pc.PictureFormat.CropLeft if pc else None)
    gr = names.get("Grp")
    check("  group kept", gr is not None and gr.Type == 6 and gr.GroupItems.Count == 2, gr.Type if gr else None)
    check("  hidden slide + auto advance kept", s4.SlideShowTransition.Hidden == -1 and s4.SlideShowTransition.AdvanceOnTime == -1 and abs(s4.SlideShowTransition.AdvanceTime - 3) < 0.01)
    pres.Close()
except Exception as e:
    check("reference app checks PPTX: the QCOM-SmartDesk file", False, e)

# master / layout decoration of an imported template is drawn and kept
try:
    pres = pp.Presentations.Add(False)
    master = pres.SlideMaster
    deco = master.Shapes.AddShape(1, 0, 0, 960, 40)  # a band across the top of every slide
    deco.Name = "MasterBand"
    deco.Fill.ForeColor.RGB = 0x2020C0  # BGR: red-ish
    deco.Line.Visible = 0
    master.Background.Fill.ForeColor.RGB = 0xF0E0D0
    sl = pres.Slides.Add(1, 12)
    sl.FollowMasterBackground = -1
    tb = sl.Shapes.AddTextbox(1, 100, 200, 400, 50)
    tb.TextFrame.TextRange.Text = "On a template"
    pres.SaveAs(P("pp_master.pptx"), 24)
    nmaster = master.Shapes.Count
    pres.Close()
    check("QCOM-SmartDesk converts a template deck", conv(P("pp_master.pptx"), P("pp_master_q.pptx")) and conv(P("pp_master.pptx"), P("pp_master.png")))
    im = Image.open(P("pp_master.png")).convert("RGB")
    band = im.getpixel((im.width // 2, int(im.height * 20 / 540)))
    bg = im.getpixel((im.width // 2, int(im.height * 400 / 540)))
    check("  master decoration rendered", band[0] > 150 and band[2] < 80, band)
    check("  master background rendered", abs(bg[0] - 0xD0) < 8 and abs(bg[1] - 0xE0) < 8 and abs(bg[2] - 0xF0) < 8, bg)
    pres = open_pres(pp, P("pp_master_q.pptx"))
    sl = pres.Slides(1)
    check("  master shapes kept in the master (not copied to the slide)", pres.SlideMaster.Shapes.Count == nmaster and sl.Shapes.Count == 1,
          (pres.SlideMaster.Shapes.Count, nmaster, sl.Shapes.Count))
    check("  master background kept", pres.SlideMaster.Background.Fill.ForeColor.RGB == 0xF0E0D0, hex(pres.SlideMaster.Background.Fill.ForeColor.RGB))
    pres.Close()
except Exception as e:
    check("template deck", False, e)

# ------------------------------------------------------------------ 2. editor UI -> PPTX
# command ids of src/slides/slideswnd.cpp
CMD_SAVE, CMD_SAVEAS = 104, 105
P_NEW_BLANK, P_SHOW, P_FILL = 3003, 3063, 3045
P_TR_BASE, TR_FADE, TR_PUSH, TR_WIPE = 3100, 1, 2, 3
P_TDIR1, P_TDUR = 3121, 3124
P_AN_FLY, P_AN_ZOOM, P_ADIR_L, P_ASTART_AFTER, P_ADUR = 3143, 3145, 3163, 3166, 3167
P_TBL_SIZE, P_ROW_BELOW, P_COL_RIGHT, P_BORDER_ALL, P_TSTYLE_BASE = 3210, 3241, 3243, 3252, 3270
P_SORTER, P_NORMAL, P_PRESENTER = 3301, 3302, 3303
P_SHAPE_BASE, K_STAR5, K_HEXAGON, K_WEDGE = 3320, 12, 10, 25
P_TEXTBOX = 3020
P_GRAD_LIGHT, P_SHADOW, P_CROP, P_GROUP, P_ALIGN_L, P_ALIGN_R, P_ALIGN_T, P_ALIGN_B = 3372, 3377, 3381, 3382, 3384, 3386, 3387, 3389
P_SCHEME_BASE = 3420
EMU_W, EMU_H = 12192000, 6858000


def windows_of(pid, cls):
    found = []
    def cb(h, _):
        try:
            if win32gui.GetClassName(h) == cls and win32gui.IsWindowVisible(h):
                import win32process
                if win32process.GetWindowThreadProcessId(h)[1] == pid:
                    found.append(h)
        except Exception:
            pass
        return True
    win32gui.EnumWindows(cb, None)
    return found


def wait_window(pid, cls, timeout=15):
    t = time.time()
    while time.time() - t < timeout:
        w = windows_of(pid, cls)
        if w:
            return w[0]
        time.sleep(0.2)
    return 0


def descendants(h):
    out = []
    win32gui.EnumChildWindows(h, lambda c, _: out.append(c) or True, None)
    return out


def ctrl_by_id(top, cid, cls=None):
    for c in descendants(top):
        if win32gui.GetDlgCtrlID(c) == cid and (cls is None or win32gui.GetClassName(c) == cls):
            return c
    return 0


class Editor:
    def __init__(self, args):
        self.proc = subprocess.Popen([exe] + args)
        self.hwnd = wait_window(self.proc.pid, "QCSDSlidesWnd")
        self.canvas = 0
        for _ in range(50):
            time.sleep(0.2)
            try:
                self.canvas = win32gui.FindWindowEx(self.hwnd, 0, "QCSDSlidesCanvas", None)
            except Exception:
                self.canvas = 0
            if self.canvas and win32gui.IsWindowVisible(self.canvas):
                break
        time.sleep(1.5)
        self.dpi = ctypes.windll.user32.GetDpiForWindow(self.hwnd)

    def cmd(self, c, post=False):
        (win32gui.PostMessage if post else win32gui.SendMessage)(self.hwnd, win32con.WM_COMMAND, c, 0)
        time.sleep(0.15)

    def edit_value(self, cid, text):
        e = ctrl_by_id(self.hwnd, cid, "Edit")
        win32gui.SendMessage(e, win32con.WM_SETTEXT, 0, text)
        win32gui.SendMessage(self.hwnd, win32con.WM_COMMAND, (0x0200 << 16) | cid, e)  # EN_KILLFOCUS
        time.sleep(0.1)

    def editor(self):
        for _ in range(20):
            try:
                e = win32gui.FindWindowEx(self.canvas, 0, "Edit", None)
                if e:
                    return e
            except Exception:
                pass
            time.sleep(0.1)
        raise RuntimeError("text editor not found")

    def type(self, text):
        win32gui.SendMessage(self.canvas, win32con.WM_CHAR, ord(text[0]), 0)
        ed = self.editor()
        for ch in text[1:]:
            if ch == "\t":
                win32gui.SendMessage(ed, win32con.WM_KEYDOWN, win32con.VK_TAB, 0)
            else:
                win32gui.SendMessage(ed, win32con.WM_CHAR, ord(ch), 0)
        return ed

    def commit(self):
        ed = self.editor()
        win32gui.SendMessage(ed, win32con.WM_KEYDOWN, win32con.VK_ESCAPE, 0)
        time.sleep(0.1)

    def slide_rect(self):
        l, t, r, b = win32gui.GetClientRect(self.canvas)
        m = self.dpi * 28 // 96
        aw, ah = max(10, r - 2 * m), max(10, b - 2 * m)
        w, h = aw, aw / (16 / 9)
        if h > ah:
            h, w = ah, ah * 16 / 9
        left, top = int((r - w) / 2), int((b - h) / 2)
        return left, top, int(w)

    def at(self, ex, ey):  # EMU -> canvas client point
        left, top, w = self.slide_rect()
        sc = w / EMU_W
        return int(left + ex * sc), int(top + ey * sc)

    def mouse(self, msg, x, y, wp=0):
        win32gui.SendMessage(self.canvas, msg, wp, (y << 16) | (x & 0xFFFF))

    def drag(self, a, b, wp=0, steps=8):
        self.mouse(win32con.WM_LBUTTONDOWN, a[0], a[1], win32con.MK_LBUTTON | wp)
        for i in range(1, steps + 1):
            self.mouse(win32con.WM_MOUSEMOVE, a[0] + (b[0] - a[0]) * i // steps, a[1] + (b[1] - a[1]) * i // steps, win32con.MK_LBUTTON | wp)
        self.mouse(win32con.WM_LBUTTONUP, b[0], b[1], wp)
        time.sleep(0.1)

    def click(self, p, wp=0):
        self.mouse(win32con.WM_LBUTTONDOWN, p[0], p[1], win32con.MK_LBUTTON | wp)
        self.mouse(win32con.WM_LBUTTONUP, p[0], p[1], wp)
        time.sleep(0.1)

    def status(self):
        """Text of the first status bar part (SB_GETTEXTW into a buffer inside the QCOM-SmartDesk process)."""
        st = win32gui.FindWindowEx(self.hwnd, 0, "QCSDStatusBar", None)
        k32 = ctypes.windll.kernel32
        k32.OpenProcess.restype = ctypes.c_void_p
        k32.VirtualAllocEx.restype = ctypes.c_void_p
        k32.VirtualAllocEx.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_ulong, ctypes.c_ulong]
        k32.VirtualFreeEx.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_ulong]
        k32.ReadProcessMemory.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
        hp = k32.OpenProcess(0x0008 | 0x0010 | 0x0020 | 0x0400, False, self.proc.pid)
        mem = k32.VirtualAllocEx(hp, None, 2048, 0x3000, 0x04)
        ctypes.windll.user32.SendMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_void_p]
        ctypes.windll.user32.SendMessageW(st, 0x040D, 0, mem)  # SB_GETTEXTW
        buf = ctypes.create_unicode_buffer(1024)
        k32.ReadProcessMemory(hp, mem, buf, 2000, None)
        k32.VirtualFreeEx(hp, mem, 0, 0x8000)
        k32.CloseHandle(ctypes.c_void_p(hp))
        return buf.value

    def save_as(self, path):
        if os.path.exists(path):
            os.remove(path)
        self.cmd(CMD_SAVEAS, post=True)
        dlg = 0
        for _ in range(50):
            time.sleep(0.2)
            for h in windows_of(self.proc.pid, "#32770"):
                dlg = h
            if dlg:
                break
        if not dlg:
            return False
        time.sleep(0.8)
        edit = 0
        for c in descendants(dlg):
            if win32gui.GetClassName(c) == "Edit" and win32gui.IsWindowVisible(c):
                par = win32gui.GetParent(c)
                if win32gui.GetClassName(par) in ("ComboBox", "ComboBoxEx32") or win32gui.GetDlgCtrlID(c) in (1152, 1001):
                    edit = c
                    break
        if not edit:
            return False
        win32gui.SendMessage(edit, win32con.WM_SETTEXT, 0, "")
        for ch in path:
            win32gui.SendMessage(edit, win32con.WM_CHAR, ord(ch), 0)
        for c in descendants(dlg):
            if win32gui.GetClassName(c) == "Button" and win32gui.GetDlgCtrlID(c) == 1:
                win32gui.PostMessage(c, win32con.BM_CLICK, 0, 0)
        for _ in range(50):
            time.sleep(0.2)
            if os.path.exists(path) and not windows_of(self.proc.pid, "#32770"):
                time.sleep(0.5)
                return True
        return os.path.exists(path)

    def close(self):
        try:
            self.proc.kill()
        except Exception:
            pass


def capture(h):
    """Window content via PrintWindow (works without an interactive, unlocked desktop)."""
    import win32ui
    l, t, r, b = win32gui.GetWindowRect(h)
    hdc = win32gui.GetWindowDC(h)
    dcobj = win32ui.CreateDCFromHandle(hdc)
    mem = dcobj.CreateCompatibleDC()
    bmp = win32ui.CreateBitmap()
    bmp.CreateCompatibleBitmap(dcobj, r - l, b - t)
    mem.SelectObject(bmp)
    ctypes.windll.user32.PrintWindow(h, mem.GetSafeHdc(), 2)
    info = bmp.GetInfo()
    im = Image.frombuffer("RGB", (info["bmWidth"], info["bmHeight"]), bmp.GetBitmapBits(True), "raw", "BGRX", 0, 1).copy()
    mem.DeleteDC()
    dcobj.DeleteDC()
    win32gui.ReleaseDC(h, hdc)
    win32gui.DeleteObject(bmp.GetHandle())
    return im


def is_white(p, tol=18):
    return all(v >= 255 - tol for v in p)


ui = P("ui_deck.pptx")
ed = None
try:
    ed = Editor(["--slides"])
    check("editor window opened", ed.hwnd != 0 and ed.canvas != 0)
    # slide 1: title, push transition from the bottom (1.25 s), notes
    win32gui.SendMessage(ed.canvas, win32con.WM_KEYDOWN, win32con.VK_TAB, 0)
    ed.type("UI Title")
    ed.commit()
    ed.cmd(P_TR_BASE + TR_PUSH)
    ed.cmd(P_TDIR1)
    ed.edit_value(P_TDUR, "1.25")
    notes = ctrl_by_id(ed.hwnd, 22, "Edit")
    win32gui.SendMessage(notes, win32con.WM_SETTEXT, 0, "UI notes line")
    win32gui.SendMessage(ed.hwnd, win32con.WM_COMMAND, (0x0300 << 16) | 22, notes)  # EN_CHANGE
    win32gui.SendMessage(ed.hwnd, win32con.WM_COMMAND, (0x0200 << 16) | 22, notes)  # EN_KILLFOCUS
    # slide 2: 3 x 3 table -> 4 x 4, cell text, style, borders; fade 2 s
    ed.cmd(P_NEW_BLANK)
    ed.cmd(P_TBL_SIZE + 2)
    ed.type("A1\tB1\tC1")
    ed.commit()
    ed.cmd(P_ROW_BELOW)
    ed.cmd(P_COL_RIGHT)
    ed.cmd(P_TSTYLE_BASE + 1)
    ed.click(ed.at(1524000 + 1524000, 2872740 + 185420))  # select cell (1, 1) of the selected table
    ed.cmd(P_BORDER_ALL)
    ed.cmd(P_TR_BASE + TR_FADE)
    ed.edit_value(P_TDUR, "2")
    # slide 3: star (fly in from the left, 2 s, gradient, shadow, rotated by the handle), hexagon (zoom after
    # previous) grouped with a callout, autofit text box; wipe transition
    ed.cmd(P_NEW_BLANK)
    ed.cmd(P_TR_BASE + TR_WIPE)
    ed.cmd(P_SHAPE_BASE + K_STAR5)
    ed.cmd(P_AN_FLY)
    ed.cmd(P_ADIR_L)
    ed.edit_value(P_ADUR, "2")
    ed.cmd(P_GRAD_LIGHT)
    ed.cmd(P_SHADOW)
    ed.cmd(P_SHAPE_BASE + K_HEXAGON)
    ed.cmd(P_ALIGN_L)
    ed.cmd(P_AN_ZOOM)
    ed.cmd(P_ASTART_AFTER)
    ed.cmd(P_SHAPE_BASE + K_WEDGE)
    ed.cmd(P_ALIGN_R)
    ed.cmd(P_SHAPE_BASE + 1)  # rectangle at the bottom
    ed.cmd(P_ALIGN_B)
    ed.click(ed.at(EMU_W - EMU_W // 8, EMU_H // 2), win32con.MK_SHIFT)  # add the callout to the selection
    ed.cmd(P_GROUP)
    # star: select it and drag its rotation handle to the right -> 90 degrees
    cx, cy = ed.at(EMU_W // 2, EMU_H // 2)
    ed.click((cx, cy))
    top = ed.at(EMU_W // 2, (EMU_H - EMU_H // 4) // 2)[1]
    ed.drag((cx, top - ed.dpi * 22 // 96), (cx + 200, cy))
    ed.cmd(P_TEXTBOX)
    ed.cmd(P_ALIGN_T)
    win32gui.SendMessage(ed.canvas, win32con.WM_CHAR, ord("L"), 0)
    box = ed.editor()
    for ch in "ine 1\rLine 2\rLine 3\rLine 4":
        win32gui.SendMessage(box, win32con.WM_CHAR, ord(ch), 0)
    ed.commit()
    ed.cmd(P_SCHEME_BASE + 3)  # Green
    check("editor: title marked modified", win32gui.GetWindowText(ed.hwnd).startswith("*"), win32gui.GetWindowText(ed.hwnd))
    check("editor: Save As", ed.save_as(ui))
except Exception as e:
    import traceback
    check("editor UI session", False, traceback.format_exc(limit=4))

if os.path.exists(ui):
    try:
        pres = open_pres(pp, ui)
        check("reference app opens PPTX: the editor's file", pres.Slides.Count == 3, pres.Slides.Count)
        s1, s2, s3 = pres.Slides(1), pres.Slides(2), pres.Slides(3)
        titles = [sh.TextFrame.TextRange.Text for sh in s1.Shapes if sh.HasTextFrame]
        check("  typed title", "UI Title" in titles, titles)
        check("  title is a placeholder", s1.Shapes(1).Type == 14, s1.Shapes(1).Type)
        check("  notes", notes_text(s1) == "UI notes line", repr(notes_text(s1)))
        check("  push transition 1.25 s", s1.SlideShowTransition.EntryEffect != 0 and abs(s1.SlideShowTransition.Duration - 1.25) < 0.01,
              (s1.SlideShowTransition.EntryEffect, s1.SlideShowTransition.Duration))
        check("  fade transition 2 s", s2.SlideShowTransition.EntryEffect == 3849 and abs(s2.SlideShowTransition.Duration - 2) < 0.01, s2.SlideShowTransition.EntryEffect)
        tb = [sh for sh in s2.Shapes if sh.HasTable]
        ok = len(tb) == 1 and tb[0].Table.Rows.Count == 4 and tb[0].Table.Columns.Count == 4
        check("  table 4 x 4", ok, (tb[0].Table.Rows.Count, tb[0].Table.Columns.Count) if tb else None)
        if ok:
            t = tb[0].Table
            check("  table cells typed with Tab", [t.Cell(1, c).Shape.TextFrame.TextRange.Text for c in (1, 2, 3)] == ["A1", "B1", "C1"],
                  [t.Cell(1, c).Shape.TextFrame.TextRange.Text for c in (1, 2, 3)])
            check("  table style", "Accent 2" in t.Style.Name, t.Style.Name)
            b = t.Cell(1, 1).Borders(1)  # ppBorderTop
            check("  cell border", b.Visible == -1 and b.ForeColor.RGB == 0, (b.Visible, b.ForeColor.RGB))
        ef = effects(s3)
        check("  fly-in animation (2 s, on click)", len(ef) >= 1 and ef[0][1] == 2 and ef[0][3] == 2.0 and ef[0][4] == 1, ef)
        check("  zoom animation after previous", len(ef) == 2 and ef[1][4] == 3 and not ef[1][2], ef)
        if ef:
            d = s3.TimeLine.MainSequence.Item(1).EffectParameters.Direction
            check("  fly-in direction: from left", d == 4, d)  # msoAnimDirectionLeft
        star = [sh for sh in s3.Shapes if sh.Type == 1 and sh.AutoShapeType == 92]
        check("  star shape", len(star) == 1)
        if star:
            st = star[0]
            check("  rotated with the handle", abs(st.Rotation - 90) < 8, st.Rotation)
            check("  gradient fill", st.Fill.Type == 3, st.Fill.Type)
            check("  shadow", st.Shadow.Visible == -1)
        grp = [sh for sh in s3.Shapes if sh.Type == 6]
        check("  group of rectangle + callout", len(grp) == 1 and sorted(grp[0].GroupItems(i).AutoShapeType for i in (1, 2)) == [1, 105] if grp else False)
        tbox = [sh for sh in s3.Shapes if sh.Type == 17]
        check("  text box resized to fit (autofit)", len(tbox) == 1 and tbox[0].TextFrame2.AutoSize == 1 and tbox[0].Height > 80, (tbox[0].Height, tbox[0].TextFrame2.AutoSize) if tbox else None)
        acc = pres.SlideMaster.Theme.ThemeColorScheme(5).RGB
        check("  theme colours (Green)", acc == 0x399E54, hex(acc))
        pres.Close()
    except Exception as e:
        check("reference app checks PPTX: the editor's file", False, e)

# ------------------------------------------------------------------ 3. slide show and presenter view
if ed and ed.hwnd:
    try:
        win32gui.SendMessage(ed.canvas, win32con.WM_KEYDOWN, win32con.VK_ESCAPE, 0)
        ed.cmd(P_SHOW, post=True)
        show = wait_window(ed.proc.pid, "QCSDSlideShowWnd")
        check("slide show window", show != 0)
        time.sleep(1.0)
        sl, st, sr, sb = win32gui.GetWindowRect(show)
        sw, sh = sr - sl, sb - st
        w = min(sw, sh * 16 / 9)
        h = w * 9 / 16
        ox, oy = (sw - w) / 2, (sh - h) / 2
        px = lambda p: capture(show).getpixel(p)
        spt = lambda ex, ey: (int(ox + ex * w / EMU_W), int(oy + ey * h / EMU_H))
        key = lambda vk: win32gui.PostMessage(show, win32con.WM_KEYDOWN, vk, 0)
        hx, hy = spt(3048000, 2872740 + 185420)  # header row of the table on slide 2
        p0 = px((hx, hy))
        key(win32con.VK_RIGHT)
        time.sleep(1.0)
        p1 = px((hx, hy))
        time.sleep(1.8)
        p2 = px((hx, hy))
        check("fade transition: white -> mixed -> table header", is_white(p0) and not is_white(p1) and p1[0] > p2[0] + 25 and p2[1] > p2[0] + 20, (p0, p1, p2))
        key(win32con.VK_RIGHT)
        time.sleep(1.8)
        c = spt(EMU_W // 2, EMU_H // 2)
        before = px(c)
        key(win32con.VK_RIGHT)
        time.sleep(0.8)
        im = capture(show)
        mid_center = im.getpixel(c)
        left_hit = any(not is_white(im.getpixel((x, c[1])), 40) for x in range(int(ox + 2), int(ox + w * 0.3), 6))
        time.sleep(3.2)
        im = capture(show)
        after = im.getpixel(c)
        hexc = im.getpixel(spt(EMU_W // 8, EMU_H // 2))
        check("fly-in: hidden before the click", is_white(before), before)
        check("fly-in: on its way from the left", is_white(mid_center, 40) and left_hit, (mid_center, left_hit))
        check("fly-in: in place at the end", not is_white(after), after)
        check("zoom after previous: shown at the end", not is_white(hexc), hexc)
        key(win32con.VK_ESCAPE)
        time.sleep(1.0)
        check("slide show closed with Esc", not windows_of(ed.proc.pid, "QCSDSlideShowWnd"))
        # presenter view on demand (one monitor: presenter only), from slide 1
        for _ in range(3):
            win32gui.SendMessage(ed.canvas, win32con.WM_KEYDOWN, win32con.VK_PRIOR, 0)
        ed.cmd(P_PRESENTER, post=True)
        pv = wait_window(ed.proc.pid, "QCSDPresenterWnd")
        check("presenter view window", pv != 0)
        if pv:
            time.sleep(1.2)
            l, t, r, b = win32gui.GetWindowRect(pv)
            im = capture(pv)
            im.save(P("presenter.png"))
            W2, H2 = im.size
            cur = im.getpixel((W2 * 3 // 10, H2 // 2))
            dark = im.getpixel((5, H2 - 5))
            nxt = [im.getpixel((W2 * 7 // 10 + dx, H2 // 4)) for dx in (0, 40, 80)]
            check("presenter: current slide shown", is_white(cur, 40), cur)
            check("presenter: dark chrome", max(dark) < 80, dark)
            check("presenter: next slide preview", any(is_white(p, 60) or p[1] > 120 for p in nxt), nxt)
            win32gui.PostMessage(pv, win32con.WM_KEYDOWN, win32con.VK_ESCAPE, 0)
            time.sleep(1.0)
            check("presenter view closed", not windows_of(ed.proc.pid, "QCSDPresenterWnd"))
        # Transitions > Preview: plays the slide's transition and animations, then closes by itself
        win32gui.SendMessage(ed.canvas, win32con.WM_KEYDOWN, win32con.VK_NEXT, 0)
        ed.cmd(3129, post=True)  # P_TPREVIEW
        pw = wait_window(ed.proc.pid, "QCSDSlideShowWnd", 5)
        gone = False
        for _ in range(60):
            time.sleep(0.25)
            if not windows_of(ed.proc.pid, "QCSDSlideShowWnd"):
                gone = True
                break
        check("transition preview plays and closes by itself", pw != 0 and gone)
    except Exception as e:
        check("slide show session", False, e)

# ------------------------------------------------------------------ 4. slide sorter: drag slide 1 behind slide 2
if ed and ed.hwnd and os.path.exists(ui):
    try:
        ed.cmd(P_SORTER)
        check("slide sorter view", "Sorter" in ed.status() or "\u6d4f\u89c8" in ed.status(), ed.status())
        l, t, r, b = win32gui.GetClientRect(ed.canvas)
        S = lambda v: v * ed.dpi // 96
        cols = max(1, (r - S(20)) // S(260))
        cw = (r - S(20)) // cols
        tw = cw - S(36)
        th = int(tw * 9 / 16)
        rect = lambda i: (S(10) + (i % cols) * cw + S(18), S(16) + (i // cols) * (th + S(40)))
        a = rect(0)
        bpos = rect(1)
        ed.drag((a[0] + tw // 2, a[1] + th // 2), (bpos[0] + tw * 3 // 4, bpos[1] + th // 2))
        ed.cmd(P_NORMAL)
        ed.cmd(CMD_SAVE)
        time.sleep(1.0)
        pres = open_pres(pp, ui)
        order = ["UI Title" in [sh.TextFrame.TextRange.Text for sh in s.Shapes if sh.HasTextFrame] for s in pres.Slides]
        check("slide sorter drag reordered the slides", order == [False, True, False], order)
        pres.Close()
    except Exception as e:
        import traceback
        check("slide sorter session", False, traceback.format_exc(limit=3))
if ed:
    ed.close()

# ------------------------------------------------------------------ 5. picture crop with the crop handles
crop = P("ui_crop.pptx")
try:
    import shutil
    shutil.copy(P("pp_features_q.pptx"), crop)
    ce = Editor([crop])
    for _ in range(2):
        win32gui.SendMessage(ce.canvas, win32con.WM_KEYDOWN, win32con.VK_NEXT, 0)
    px, py, pw, ph = 380 * 12700, 300 * 12700, 160 * 12700, 100 * 12700
    ce.click(ce.at(px + pw // 2, py + ph // 2))
    ce.cmd(P_CROP)
    hx, hy = ce.at(px + pw, py + ph // 2)
    ce.drag((hx, hy), (hx - 40, hy))
    ce.cmd(P_CROP)
    ce.cmd(CMD_SAVE)
    time.sleep(1.0)
    ce.close()
    pres = open_pres(pp, crop)
    pic = [sh for sh in pres.Slides(3).Shapes if sh.Name == "Pic"][0]
    check("crop handles: right side cropped", pic.PictureFormat.CropRight > 5 and abs(pic.PictureFormat.CropLeft - 40) < 1.5, (pic.PictureFormat.CropLeft, pic.PictureFormat.CropRight))
    pres.Close()
except Exception as e:
    check("crop session", False, e)

pp.Quit()
print(f"\n{sum(1 for _, ok in results if ok)} / {len(results)} checks passed")
sys.exit(0 if all(ok for _, ok in results) else 1)
