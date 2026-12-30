# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Interactive test of the PDF editor's Acrobat-like features, driving the real window with
window messages (no test hooks): bookmarks pane, page thumbnails (click, drag-and-drop reorder,
multi-select + Delete), find bar (Ctrl+F, next / previous), text selection + copy, highlight on
the selection, comments list, sticky note dialog, form filling (check box, text field), edit
text tool and password protection. The saved files are verified with pypdf.
usage: python tests/pdf_ui_feature_test.py <QCOM-SmartDesk.exe> <dir with word.pdf, ppt.pdf> <workdir>"""
import ctypes, os, shutil, subprocess, sys, time, warnings
import win32api, win32clipboard, win32con, win32gui
import pypdf

warnings.filterwarnings("ignore", category=DeprecationWarning)
ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
exe, src, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3])
os.makedirs(work, exist_ok=True)
CMD_SAVE, CMD_COPY = 104, 133
T_SELECT, T_EDITTEXT = 4100, 4110
V_SIDE, V_THUMBS, V_BOOKMARKS, V_COMMENTS, V_FIND, V_FINDNEXT = 4300, 4301, 4302, 4303, 4304, 4305
A_HILITE, A_NOTE = 4400, 4404
S_PROTECT = 4500
results = []


def gettext(h):
    buf = ctypes.create_unicode_buffer(4096)
    ctypes.windll.user32.SendMessageW(h, win32con.WM_GETTEXT, 4096, buf)
    return buf.value

import winreg
_reg = winreg.CreateKey(winreg.HKEY_CURRENT_USER, r"Software\QCOM-SmartDesk")
_saved = {}
for _n in ("PdfSide", "PdfSideClosed"):
    try:
        _saved[_n] = winreg.QueryValueEx(_reg, _n)[0]
    except OSError:
        _saved[_n] = None


def restore_settings():
    for n, v in _saved.items():
        if v is None:
            try:
                winreg.DeleteValue(_reg, n)
            except OSError:
                pass
        else:
            winreg.SetValueEx(_reg, n, 0, winreg.REG_DWORD, v)


def check(name, ok, info=""):
    results.append(bool(ok))
    print(("PASS " if ok else "FAIL ") + name + (f"  {info}" if info != "" else ""))


class App:
    def __init__(self, path):
        self.proc = subprocess.Popen([exe, path])
        self.hwnd = 0
        for _ in range(60):
            time.sleep(0.25)
            top = []
            win32gui.EnumWindows(lambda h, _: top.append(h) if win32gui.GetClassName(h) == "QCSDPdfWnd" and win32gui.IsWindowVisible(h) else None, None)
            if top:
                self.hwnd = top[0]
                break
        time.sleep(1.5)
        self.view = win32gui.FindWindowEx(self.hwnd, 0, "QCSDPdfView", None)
        self.side = win32gui.FindWindowEx(self.hwnd, 0, "QCSDPdfSide", None)
        self.thumbs = win32gui.FindWindowEx(self.side, 0, "QCSDPdfThumbs", None)
        self.tree = win32gui.FindWindowEx(self.side, 0, "SysTreeView32", None)
        self.clist = win32gui.FindWindowEx(self.side, 0, "ListBox", None)
        self.find = win32gui.FindWindowEx(self.hwnd, 0, "QCSDPdfFind", None)
        self.dpi = ctypes.windll.user32.GetDpiForWindow(self.hwnd)
        self.pagebox = self.find_child(lambda h: win32gui.GetClassName(h) == "Edit" and win32gui.GetClassName(win32gui.GetParent(h)) not in ("ComboBox", "QCSDPdfFind", "QCSDPdfView"))

    def find_child(self, pred):
        out = []
        win32gui.EnumChildWindows(self.hwnd, lambda h, _: out.append(h) if pred(h) else None, None)
        return out[0] if out else 0

    def sc(self, v):
        return v * self.dpi // 96

    def cmd(self, c, post=False):
        (win32gui.PostMessage if post else win32gui.SendMessage)(self.hwnd, win32con.WM_COMMAND, c, 0)
        time.sleep(0.15)

    def page(self):
        return gettext(self.pagebox)

    # page geometry (fit width): display point -> view client pixel
    def pt(self, x, y, page_h=792.0, page=0):
        l, t, r, b = win32gui.GetClientRect(self.view)
        gap = self.sc(12)
        w = r - 2 * gap
        k = w / 612.0
        return int(gap + x * k), int(gap + page * (page_h * k + gap) + y * k)

    def mouse(self, target, msg, x, y, keys=0):
        win32gui.SendMessage(target, msg, keys, (y << 16) | (x & 0xFFFF))

    def click(self, x, y, target=None, keys=0, post=False):
        t = target or self.view
        f = win32gui.PostMessage if post else win32gui.SendMessage
        f(t, win32con.WM_LBUTTONDOWN, win32con.MK_LBUTTON | keys, (y << 16) | (x & 0xFFFF))
        f(t, win32con.WM_LBUTTONUP, keys, (y << 16) | (x & 0xFFFF))
        time.sleep(0.2)

    def drag(self, x0, y0, x1, y1, target=None):
        t = target or self.view
        self.mouse(t, win32con.WM_LBUTTONDOWN, x0, y0, win32con.MK_LBUTTON)
        for i in range(1, 9):
            self.mouse(t, win32con.WM_MOUSEMOVE, x0 + (x1 - x0) * i // 8, y0 + (y1 - y0) * i // 8, win32con.MK_LBUTTON)
        self.mouse(t, win32con.WM_LBUTTONUP, x1, y1)
        time.sleep(0.3)

    def key(self, target, vk):
        win32gui.SendMessage(target, win32con.WM_KEYDOWN, vk, 0)
        win32gui.SendMessage(target, win32con.WM_KEYUP, vk, 0)
        time.sleep(0.15)

    def thumb_center(self, i, aspect=792 / 612.0):
        l, t, r, b = win32gui.GetClientRect(self.thumbs)
        m, lab, gap = self.sc(16), self.sc(20), self.sc(10)
        tw = r - 2 * m
        h = int(tw * aspect)
        top = gap + i * (h + lab + gap)
        return r // 2, top + h // 2, top, h

    def save_close(self):
        self.cmd(CMD_SAVE)
        time.sleep(1.5)
        clean = not win32gui.GetWindowText(self.hwnd).startswith("*")
        win32gui.PostMessage(self.hwnd, win32con.WM_CLOSE, 0, 0)
        time.sleep(1.5)
        if self.proc.poll() is None:
            self.proc.kill()
        return clean


def wait_window(cls, timeout=5):
    for _ in range(int(timeout / 0.2)):
        h = win32gui.FindWindow(cls, None)
        if h and win32gui.IsWindowVisible(h):
            return h
        time.sleep(0.2)
    return 0


def children(h, cls):
    out = []
    win32gui.EnumChildWindows(h, lambda c, _: out.append(c) if win32gui.GetClassName(c) == cls else None, None)
    return out


def dismiss_message_box():
    h = wait_window("#32770", 3)
    if h:
        win32gui.PostMessage(h, win32con.WM_COMMAND, win32con.IDOK, 0)
        time.sleep(0.3)
    return h


# ---------------------------------------------------------------- 1. bookmarks + thumbnails (word.pdf with an outline)
doc = os.path.join(work, "ui_outline.pdf")
w = pypdf.PdfWriter(clone_from=os.path.join(src, "word.pdf"))
top = w.add_outline_item(title="Chapter 1", page_number=0)
w.add_outline_item(title="Section 1.1", page_number=0, parent=top)
w.add_outline_item(title="Chapter 2", page_number=1)
w.write(doc)
app = App(doc)
check("window opened", app.hwnd != 0 and app.view != 0 and app.side != 0)
if not win32gui.IsWindowVisible(app.tree):
    app.cmd(V_BOOKMARKS)
check("bookmarks pane shows the outline", win32gui.IsWindowVisible(app.tree) and win32gui.SendMessage(app.tree, 0x1105, 0, 0) == 3, win32gui.SendMessage(app.tree, 0x1105, 0, 0))
app.key(app.tree, win32con.VK_HOME)
app.key(app.tree, win32con.VK_DOWN)
app.key(app.tree, win32con.VK_DOWN)
time.sleep(0.4)
check("clicking bookmark 'Chapter 2' goes to page 2", app.page() == "2", app.page())
app.key(app.tree, win32con.VK_HOME)
time.sleep(0.4)
check("bookmark 'Chapter 1' goes back to page 1", app.page() == "1", app.page())
app.cmd(V_THUMBS)
time.sleep(1)
check("thumbnail pane visible", win32gui.IsWindowVisible(app.thumbs) and not win32gui.IsWindowVisible(app.tree))
x, y, t0, h = app.thumb_center(1)
app.click(x, y, app.thumbs)
time.sleep(0.4)
check("clicking thumbnail 2 navigates to page 2", app.page() == "2", app.page())
# drag page 1 below page 2
x0, y0, _, _ = app.thumb_center(0)
x1, y1, top1, h1 = app.thumb_center(1)
app.drag(x0, y0, x1, top1 + h1 + app.sc(20), app.thumbs)
time.sleep(1)
check("thumbnail drag-and-drop marks the document modified", win32gui.GetWindowText(app.hwnd).startswith("*"))
check("saved after reordering", app.save_close())
r = pypdf.PdfReader(doc)
check("pages reordered by drag-and-drop", len(r.pages) == 2 and "Page two heading" in r.pages[0].extract_text() and "Heading One" in r.pages[1].extract_text())

# ---------------------------------------------------------------- 2. multi-select + Delete (ppt.pdf, 3 pages)
doc = os.path.join(work, "ui_pages.pdf")
shutil.copy(os.path.join(src, "ppt.pdf"), doc)
app = App(doc)
if not win32gui.IsWindowVisible(app.thumbs):
    app.cmd(V_THUMBS)
asp = 540 / 960.0
x, y, _, _ = app.thumb_center(0, asp)
app.click(x, y, app.thumbs)
x, y, _, _ = app.thumb_center(2, asp)
app.click(x, y, app.thumbs, keys=win32con.MK_CONTROL)
app.key(app.thumbs, win32con.VK_DELETE)
time.sleep(1)
check("saved after deleting two selected thumbnails", app.save_close())
r = pypdf.PdfReader(doc)
check("Ctrl+click multi-select + Delete removed pages 1 and 3", len(r.pages) == 1 and "Bullet slide" in r.pages[0].extract_text(), len(r.pages))

# ---------------------------------------------------------------- 3. find, select + copy, highlight, comments, note
doc = os.path.join(work, "ui_comments.pdf")
shutil.copy(os.path.join(src, "word.pdf"), doc)
app = App(doc)
if win32gui.IsWindowVisible(app.side):
    app.cmd(V_SIDE)
app.cmd(V_FIND)
fedit = children(app.find, "Edit")[0]
label = [c for c in children(app.find, "Static")][0]
check("Ctrl+F shows the find bar", win32gui.IsWindowVisible(app.find))
win32gui.SendMessage(fedit, win32con.WM_SETTEXT, 0, "bullet")
app.key(fedit, win32con.VK_RETURN)
check("find: first of two matches", win32gui.GetWindowText(label) in ("1 of 2", "第 1 个，共 2 个"), win32gui.GetWindowText(label))
app.key(fedit, win32con.VK_RETURN)
check("find next", win32gui.GetWindowText(label) in ("2 of 2", "第 2 个，共 2 个"), win32gui.GetWindowText(label))
app.cmd(V_FINDNEXT)
check("find next wraps around (F3)", win32gui.GetWindowText(label) in ("1 of 2", "第 1 个，共 2 个"), win32gui.GetWindowText(label))
win32gui.SendMessage(fedit, win32con.WM_SETTEXT, 0, "no such words")
app.key(fedit, win32con.VK_RETURN)
check("find: no matches", win32gui.GetWindowText(label) in ("No matches", "无匹配项"), win32gui.GetWindowText(label))
app.key(fedit, win32con.VK_ESCAPE)
check("Esc closes the find bar", not win32gui.IsWindowVisible(app.find))
app.cmd(4002)  # first page (the find moved the view)
# select "Heading One" (89..166 pt, baseline ~ 160) by dragging, then copy
xa, ya = app.pt(92, 156)
xb, yb = app.pt(164, 156)
app.drag(xa, ya, xb, yb)
app.cmd(CMD_COPY)
time.sleep(0.3)
win32clipboard.OpenClipboard()
try:
    clip = win32clipboard.GetClipboardData(win32con.CF_UNICODETEXT)
except Exception:
    clip = ""
win32clipboard.CloseClipboard()
check("drag-select text + Ctrl+C copies it", clip.strip() == "Heading One", repr(clip))
app.cmd(A_HILITE)
time.sleep(1)
app.cmd(V_COMMENTS)
check("highlight on the selection appears in the comments list", win32gui.IsWindowVisible(app.clist) and win32gui.SendMessage(app.clist, win32con.LB_GETCOUNT, 0, 0) == 1 and win32gui.SendMessage(app.clist, win32con.LB_GETITEMDATA, 0, 0) == 0)
app.cmd(130)  # undo
time.sleep(1)
check("undo removes the highlight", win32gui.SendMessage(app.clist, win32con.LB_GETITEMDATA, 0, 0) in (-1, 0xFFFFFFFF, 0xFFFFFFFFFFFFFFFF))
app.cmd(131)  # redo
time.sleep(1)
check("redo restores it", win32gui.SendMessage(app.clist, win32con.LB_GETITEMDATA, 0, 0) == 0)
# sticky note: tool, click (posted: the dialog runs a modal loop), fill the dialog
app.cmd(A_NOTE)
xn, yn = app.pt(450, 100)
app.click(xn, yn, post=True)
dlg = wait_window("QCSDPdfDlg")
check("sticky note dialog opened", dlg != 0)
if dlg:
    e = children(dlg, "Edit")[0]
    win32gui.SendMessage(e, win32con.WM_SETTEXT, 0, "Please review 请审阅")
    win32gui.PostMessage(dlg, win32con.WM_COMMAND, win32con.IDOK, 0)
    time.sleep(1.2)
check("note added to the comments list", win32gui.SendMessage(app.clist, win32con.LB_GETCOUNT, 0, 0) == 2, win32gui.SendMessage(app.clist, win32con.LB_GETCOUNT, 0, 0))
app.cmd(T_SELECT)
check("saved with comments", app.save_close())
r = pypdf.PdfReader(doc, strict=True)
an = [a.get_object() for a in r.pages[0].get("/Annots", [])]
check("saved highlight covers the selected text", any(a["/Subtype"] == "/Highlight" and a.get("/Contents") == "Heading One" for a in an), [(a["/Subtype"], a.get("/Contents")) for a in an])
check("saved sticky note with its text", any(a["/Subtype"] == "/Text" and a.get("/Contents") == "Please review 请审阅" for a in an))

# ---------------------------------------------------------------- 4. forms: check box + text field
doc = os.path.join(work, "ui_form.pdf")
form_src = os.path.join(src, "feature_out", "form.pdf")
if os.path.exists(form_src):
    shutil.copy(form_src, doc)
    app = App(doc)
    if win32gui.IsWindowVisible(app.side):
        app.cmd(V_SIDE)
    cx, cy = app.pt(158, 792 - 528)
    app.click(cx, cy)
    time.sleep(1)
    tx, ty = app.pt(250, 792 - 711)
    app.click(tx, ty)
    time.sleep(0.4)
    fe = [c for c in children(app.view, "Edit") if win32gui.IsWindowVisible(c)]
    check("clicking a text field opens an editor", len(fe) == 1)
    if fe:
        for ch in "Alice 张":
            win32gui.SendMessage(fe[0], win32con.WM_CHAR, ord(ch), 0)
        app.key(fe[0], win32con.VK_RETURN)
        time.sleep(1.2)
    check("saved form", app.save_close())
    got = {k: v.get("/V") for k, v in pypdf.PdfReader(doc).get_fields().items()}
    check("UI form filling: check box on, text typed", got.get("agree") == "/Yes" and got.get("name") == "Alice 张", got)
else:
    print("skip form UI test (run tests/pdf_feature_test.py first)")

# ---------------------------------------------------------------- 5. edit text tool + password protection
doc = os.path.join(work, "ui_edittext.pdf")
shutil.copy(os.path.join(src, "word.pdf"), doc)
app = App(doc)
if win32gui.IsWindowVisible(app.side):
    app.cmd(V_SIDE)
app.cmd(T_EDITTEXT)
xa, ya = app.pt(120, 156)
app.click(xa, ya)
time.sleep(0.4)
ed = [c for c in children(app.view, "Edit") if win32gui.IsWindowVisible(c)]
check("edit text tool opens the run in an editor", len(ed) == 1 and gettext(ed[0]) == "Heading One", gettext(ed[0]) if ed else None)
if ed:
    win32gui.SendMessage(ed[0], win32con.WM_SETTEXT, 0, "Heading Changed")
    app.key(ed[0], win32con.VK_ESCAPE)
    time.sleep(1.2)
app.cmd(T_SELECT)
app.cmd(S_PROTECT, post=True)
dlg = wait_window("QCSDPdfDlg")
check("encrypt dialog opened", dlg != 0)
if dlg:
    edits = children(dlg, "Edit")
    win32gui.SendMessage(edits[0], win32con.WM_SETTEXT, 0, "secret")
    win32gui.SendMessage(edits[1], win32con.WM_SETTEXT, 0, "secret")
    win32gui.PostMessage(dlg, win32con.WM_COMMAND, win32con.IDOK, 0)
    time.sleep(0.5)
    dismiss_message_box()
check("saved encrypted", app.save_close())
r = pypdf.PdfReader(doc)
okd = r.is_encrypted and r.decrypt("secret") != 0
t = r.pages[0].extract_text() if okd else ""
check("UI: password protection (AES-256) applied on save", okd and r.trailer["/Encrypt"]["/R"] == 6)
check("UI: edited text replaced in the saved file", okd and "Heading One" not in t and "bullet one" in t)

restore_settings()
print(f"\n{sum(results)} / {len(results)} checks passed")
sys.exit(0 if all(results) else 1)
