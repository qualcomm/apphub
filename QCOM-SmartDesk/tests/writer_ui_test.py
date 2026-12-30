# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Interactive test of the Writer features: drives a QCOM-SmartDesk Writer window with WM_COMMAND /
keyboard messages (table of contents, footnote, comment, header & page numbers, tracked typing
and deletion, columns, Print Layout view, spell check), saves, and verifies the saved .docx in
the reference word processor (when available) and with python-docx.
usage: python tests/writer_ui_test.py <QCOM-SmartDesk.exe> <workdir>"""
import ctypes, os, subprocess, sys, time, zipfile, re
import win32api, win32con, win32gui
from PIL import Image, ImageGrab

try:
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))  # per-monitor v2: real pixels
except Exception:
    pass
exe, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(work, exist_ok=True)
TAG = str(os.getpid())
doc = os.path.join(work, f"ui_writer_{TAG}.docx")

W = dict(HEADER=1100, PAGENUM_XY=1105, INS_TOC=1110, UPDATE_TOC=1111, INS_FOOTNOTE=1113, INS_COMMENT=1120, COMMENTS_PANE=1125,
         TRACK=1130, ACCEPT_ALL=1133, VIEW_PRINT=1170, VIEW_DRAFT=1171, COLS2=1173, PARADLG=1176, PAINTER=1177, SPELL=1140, REJECT_ALL=1134)
CMD_SAVE = 104
results = []


def check(name, ok, info=""):
    results.append(bool(ok))
    print(("PASS " if ok else "FAIL ") + name + (f"  {info}" if info != "" else ""), flush=True)


def make_source(path):
    import docx
    d = docx.Document()
    d.add_heading("Alpha chapter", 1)
    d.add_paragraph("The first paragraph talks about apples.")
    d.add_heading("Beta section", 2)
    d.add_paragraph("Second paragraph with the word banana inside.")
    d.add_page_break()
    d.add_heading("Gamma chapter", 1)
    d.add_paragraph("Closing paragraph.")
    d.save(path)


procs = []
import atexit
atexit.register(lambda: [pr.kill() for pr in procs if pr.poll() is None])  # never leave a window behind


def open_window(path):
    global proc, hwnd, re_
    proc = subprocess.Popen([exe, path])
    procs.append(proc)
    hwnd = 0
    for _ in range(40):
        time.sleep(0.5)
        tops = []
        win32gui.EnumWindows(lambda h, _: tops.append(h) if win32gui.GetClassName(h) == "QCSDWriterWnd" and win32gui.IsWindowVisible(h)
                             and os.path.basename(path) in win32gui.GetWindowText(h) else None, None)
        if tops:
            hwnd = tops[0]
            break
    if not hwnd:
        print("no window"); sys.exit(1)
    time.sleep(1)
    re_ = win32gui.FindWindowEx(hwnd, 0, "RICHEDIT50W", None)


def save_close():
    send(CMD_SAVE)
    time.sleep(2)
    ok = not win32gui.GetWindowText(hwnd).startswith("*")
    win32gui.PostMessage(hwnd, win32con.WM_CLOSE, 0, 0)
    time.sleep(1.5)
    if proc.poll() is None and win32gui.IsWindow(hwnd):
        proc.kill()
        return False
    return ok


make_source(doc)
open_window(doc)
check("editor found", re_ != 0)


def post(c):
    win32gui.PostMessage(hwnd, win32con.WM_COMMAND, c, 0)


def send(c):
    win32gui.SendMessage(hwnd, win32con.WM_COMMAND, c, 0)


def text():
    n = win32gui.SendMessage(re_, win32con.WM_GETTEXTLENGTH, 0, 0)
    buf = ctypes.create_unicode_buffer(n + 1)
    ctypes.windll.user32.SendMessageW(re_, win32con.WM_GETTEXT, n + 1, buf)
    return buf.value


def grab(h):
    """Window picture through PrintWindow (works without an interactive desktop)."""
    import win32ui
    l2, t2, r2, b2 = win32gui.GetWindowRect(h)
    w, hh = r2 - l2, b2 - t2
    hdc = win32gui.GetWindowDC(h)
    dcobj = win32ui.CreateDCFromHandle(hdc); mem = dcobj.CreateCompatibleDC(); bmp = win32ui.CreateBitmap()
    bmp.CreateCompatibleBitmap(dcobj, w, hh); mem.SelectObject(bmp)
    ctypes.windll.user32.PrintWindow(h, mem.GetSafeHdc(), 2)
    info = bmp.GetInfo(); data = bmp.GetBitmapBits(True)
    img = Image.frombuffer("RGB", (info["bmWidth"], info["bmHeight"]), data, "raw", "BGRX", 0, 1).copy()
    mem.DeleteDC(); dcobj.DeleteDC(); win32gui.ReleaseDC(h, hdc); win32gui.DeleteObject(bmp.GetHandle())
    return img


def child_image(h):
    """Part of the top-level window picture covered by child h."""
    full = grab(hwnd)
    wl, wt, _, _ = win32gui.GetWindowRect(hwnd)
    l2, t2, r2, b2 = win32gui.GetWindowRect(h)
    return full.crop((l2 - wl, t2 - wt, r2 - wl, b2 - wt))


def fg(h):
    try:
        win32api.keybd_event(win32con.VK_MENU, 0, 0, 0)
        win32api.keybd_event(win32con.VK_MENU, 0, win32con.KEYEVENTF_KEYUP, 0)
        win32gui.SetForegroundWindow(h)
    except Exception:
        pass
    win32gui.BringWindowToTop(h)


def find_form(timeout=5):
    end = time.time() + timeout
    while time.time() < end:
        found = []
        win32gui.EnumWindows(lambda h, _: found.append(h) if win32gui.GetClassName(h) == "QCSDWriterForm" and win32gui.IsWindowVisible(h) else None, None)
        if found:
            return found[0]
        time.sleep(0.2)
    return 0


def message_box_open():
    found = []
    win32gui.EnumWindows(lambda h, _: found.append(win32gui.GetWindowText(h)) if win32gui.GetClassName(h) == "#32770" and win32gui.IsWindowVisible(h)
                         and win32gui.GetWindow(h, win32con.GW_OWNER) == hwnd else None, None)
    return found


def form_rich(form, index=0):
    kids = []
    win32gui.EnumChildWindows(form, lambda h, _: kids.append(h) if win32gui.GetClassName(h) == "RICHEDIT50W" else None, None)
    return kids[index] if index < len(kids) else 0


def fill_form(form, value, index=0):
    r = form_rich(form, index)
    win32gui.SendMessage(r, win32con.WM_SETTEXT, 0, value)
    win32gui.PostMessage(form, win32con.WM_COMMAND, win32con.IDOK, 0)
    time.sleep(0.8)


def select(a, b):
    win32gui.SendMessage(re_, win32con.EM_SETSEL, a, b)


def find_cp(s, sub):
    # WM_GETTEXT uses CRLF; RichEdit positions count one character per paragraph mark
    i = s.find(sub)
    return i - s[:i].count("\r\n") if i >= 0 else -1


# ---- table of contents at the start
select(0, 0)
post(W["INS_TOC"])
time.sleep(1.5)
t = text()
check("no message box after TOC", not message_box_open(), message_box_open())
check("TOC inserted with entries and page numbers", "Contents" in t and re.search(r"Alpha chapter\t1", t) and re.search(r"Gamma chapter\t2", t), t[:160].replace("\r", " | "))

# ---- footnote after "apples"
cp = find_cp(t, "apples") + len("apples")
select(cp, cp)
post(W["INS_FOOTNOTE"])
f = find_form()
check("footnote dialog opened", f != 0)
if f:
    fill_form(f, "UI footnote text.")
t = text()
check("footnote reference inserted", "qcsd:fn:" in t or "apples1" in t, t[t.find("apples") - 5:t.find("apples") + 40])

# ---- comment on "banana"
cp = find_cp(t, "banana")
select(cp, cp + 6)
post(W["INS_COMMENT"])
f = find_form()
check("comment dialog opened", f != 0)
if f:
    fill_form(f, "UI comment body")
pane = win32gui.FindWindowEx(hwnd, 0, "QCSDWriterCommentPane", None)
check("comments pane visible", pane and win32gui.IsWindowVisible(pane))

# ---- format painter: heading format onto the word "talks"
t = text()
i = t.find("Alpha chapter", t.find("Alpha chapter") + 1)
cp = i - t[:i].count("\r\n")
select(cp, cp + 5)
send(W["PAINTER"])
t = text()
cp = find_cp(t, "talks")
select(cp, cp + 5)
win32gui.SendMessage(re_, win32con.WM_LBUTTONUP, 0, 0)

# ---- header via dialog + page numbers preset
post(W["HEADER"])
f = find_form()
check("header dialog opened", f != 0)
if f:
    fill_form(f, "UI Header Text", 0)
send(W["PAGENUM_XY"])

# ---- tracked changes: typing and deleting
send(W["TRACK"])
t = text()
cp = find_cp(t, "Closing")
select(cp, cp)
for ch in "Typed ":
    win32gui.SendMessage(re_, win32con.WM_CHAR, ord(ch), 0)
t = text()
cp = find_cp(t, "Closing")
select(cp, cp + 7)  # "Closing"
win32gui.SendMessage(re_, win32con.WM_KEYDOWN, win32con.VK_DELETE, 0)
win32gui.SendMessage(re_, win32con.WM_KEYUP, win32con.VK_DELETE, 0)
t = text()
check("tracked deletion keeps the text visible", "Closing" in t and "Typed " in t, t[-60:].replace("\r", " | "))
send(W["TRACK"])
# typing right after deleted text with tracking off gives normal text
t = text()
cp = find_cp(t, "Closing") + len("Closing")
select(cp, cp)
win32gui.SendMessage(re_, win32con.WM_CHAR, ord("Z"), 0)

# ---- columns
send(W["COLS2"])

# ---- misspelling for the spell checker
t = text()
end = len(t) - t.count("\r\n")
select(end, end)
for ch in " Thsi wrod":
    win32gui.SendMessage(re_, win32con.WM_CHAR, ord(ch), 0)
time.sleep(1.5)
fg(hwnd)
time.sleep(0.8)
img = child_image(re_)
img.save(os.path.join(work, f"ui_writer_spell_{TAG}.png"))
redpx = lambda im: sum(1 for p in im.get_flattened_data() if p[0] > 190 and p[1] < 90 and p[2] < 90)
red = redpx(img)
send(W["SPELL"])  # checking off: the squiggles disappear
time.sleep(1.0)
red_off = redpx(child_image(re_))
send(W["SPELL"])
check("red squiggles under misspelled words (and gone when checking is off)", red > 20 and red_off < red / 4, (red, red_off))

# ---- Print Layout view
send(W["VIEW_PRINT"])
time.sleep(1.5)
pv = win32gui.FindWindowEx(hwnd, 0, "QCSDWriterPageView", None)
check("print layout view shown", pv and win32gui.IsWindowVisible(pv) and not win32gui.IsWindowVisible(re_))
fg(hwnd)
time.sleep(0.8)
l, tp, r, b = win32gui.GetWindowRect(pv)
img = child_image(pv)
img.save(os.path.join(work, f"ui_writer_pages_{TAG}.png"))
px = list(img.get_flattened_data())
white = sum(1 for p in px if p[0] > 250 and p[1] > 250 and p[2] > 250)
gray = sum(1 for p in px if 200 <= p[0] <= 240 and abs(p[0] - p[1]) < 4 and abs(p[1] - p[2]) < 4)
check("page view draws white pages on a grey canvas", white > len(px) * 0.2 and gray > len(px) * 0.05, (white, gray, len(px)))
# first page read back with OCR (three viewport-sized captures): header, TOC, footnote and footer
win32gui.SendMessage(pv, win32con.WM_KEYDOWN, win32con.VK_HOME, 0)
ocr_text = ""
for k in range(3):
    time.sleep(0.8)
    img = child_image(pv)
    img = img.resize((img.size[0] * 3 // 2, img.size[1] * 3 // 2), Image.LANCZOS)
    ocr_png = os.path.join(work, f"ui_writer_page1_{k}_{TAG}.png")
    img.save(ocr_png)
    ocr_text += subprocess.run(["powershell", "-ExecutionPolicy", "Bypass", "-File", os.path.join(os.path.dirname(os.path.abspath(__file__)), "ocr.ps1"), ocr_png],
                               capture_output=True, text=True, timeout=120).stdout + "\n"
    win32gui.SendMessage(pv, win32con.WM_VSCROLL, win32con.SB_PAGEDOWN, 0)
flat = " ".join(ocr_text.split())
check("page view shows header, TOC, footnote and footer", all(k in flat for k in ("Header Text", "Contents", "footnote text.", "Page 1 of 2")), flat)
# double-click on the first page goes back to editing
x, y = (r - l) // 2, 200
win32gui.SendMessage(pv, win32con.WM_LBUTTONDBLCLK, win32con.MK_LBUTTON, (y << 16) | x)
time.sleep(0.5)
check("double-click returns to editing", win32gui.IsWindowVisible(re_))

# ---- save + close
check("saved and closed without prompt", save_close())

# ---- verify the package
z = zipfile.ZipFile(doc)
x = z.read("word/document.xml").decode("utf-8")
check("docx: TOC field", "TOC \\o" in x)
check("docx: footnote", "footnoteReference" in x and "UI footnote text." in z.read("word/footnotes.xml").decode("utf-8"))
check("docx: comment range on banana", re.search(r'commentRangeStart w:id="\d+"/>.*?banana.*?commentRangeEnd', x) is not None
      and "UI comment body" in z.read("word/comments.xml").decode("utf-8"))
hdrs = "".join(z.read(n).decode("utf-8") for n in z.namelist() if n.startswith("word/header") or n.startswith("word/footer"))
check("docx: header text and PAGE/NUMPAGES", "UI Header Text" in hdrs and " PAGE " in hdrs and " NUMPAGES " in hdrs)
check("docx: tracked insertion 'Typed '", re.search(r"<w:ins [^>]*>(<w:r>.*?</w:r>)+</w:ins>", x) and "Typed" in x)
check("docx: tracked deletion 'Closing'", re.search(r"<w:del [^>]*><w:r>(<w:rPr>.*?</w:rPr>)?<w:delText[^>]*>Closing", x) is not None)
check("docx: two columns", 'w:cols w:num="2"' in x)
m = re.search(r"<w:r>(<w:rPr>(?:(?!</w:rPr>).)*</w:rPr>)?<w:t[^>]*>talks", x)
check("docx: format painter copied bold heading format", m is not None and "<w:b/>" in (m.group(1) or ""), m.group(0)[:200] if m else None)
check("docx: text typed after a deletion is not deleted", re.search(r"<w:t[^>]*>Z", x) is not None and re.search(r"<w:delText[^>]*>[^<]*Z", x) is None)
try:
    import win32com.client as win32
    word = win32.DispatchEx("Word.Application")
    word.Visible = False
    word.DisplayAlerts = 0
    try:
        d = word.Documents.Open(doc, False, True, False)
        check("DOCX: TOC", d.TablesOfContents.Count == 1)
        check("DOCX: footnote", d.Footnotes.Count == 1 and "UI footnote text." in d.Footnotes(1).Range.Text)
        check("DOCX: comment scope", d.Comments.Count == 1 and d.Comments(1).Scope.Text == "banana", [c.Scope.Text for c in d.Comments])
        kinds = sorted(r.Type for r in d.Revisions)
        check("DOCX: revisions", 1 in kinds and 2 in kinds, [(r.Type, r.Range.Text) for r in d.Revisions])
        check("DOCX: header", "UI Header Text" in d.Sections(1).Headers(1).Range.Text)
        check("DOCX: footer fields", sorted(fl.Type for fl in d.Sections(1).Footers(1).Range.Fields) == [26, 33])
        check("DOCX: two columns", d.PageSetup.TextColumns.Count == 2)
        d.Close(False)
    finally:
        word.Quit()
except ImportError:
    pass

# ---- phase 2: accept all / reject all, footnote renumbering, paragraph dialog
import shutil
for mode in ("accept", "reject"):
    cp_path = os.path.join(work, f"ui_writer_{mode}_{TAG}.docx")
    shutil.copy(doc, cp_path)
    open_window(cp_path)
    send(W["ACCEPT_ALL"] if mode == "accept" else W["REJECT_ALL"])
    time.sleep(0.5)
    if mode == "accept":
        # second footnote before the first one: numbers follow the text order
        t = text()
        cp = find_cp(t, "talks") + len("talks")
        select(cp, cp)
        post(W["INS_FOOTNOTE"])
        f = find_form()
        if f:
            fill_form(f, "Earlier note.")
        t = text()
        nums = re.findall(r'HYPERLINK "qcsd:fn:(\d+)"(\d+)', t)
        check("footnotes renumbered in text order", [n for _, n in nums] == ["1", "2"] and nums[0][0] != nums[1][0], nums)
        # paragraph dialog: 18 pt after the "Closing" paragraph... (first paragraph of body here)
        cp = find_cp(t, "Second paragraph")
        select(cp, cp)
        post(W["PARADLG"])
        f = find_form()
        check("paragraph dialog opened", f != 0)
        if f:
            edits = []
            win32gui.EnumChildWindows(f, lambda h, _: edits.append(h) if win32gui.GetClassName(h) == "Edit" else None, None)
            # order: left, right, first, before, after
            win32gui.SendMessage(edits[4], win32con.WM_SETTEXT, 0, "18")
            win32gui.PostMessage(f, win32con.WM_COMMAND, win32con.IDOK, 0)
            time.sleep(0.8)
    check(f"{mode} all: saved", save_close())
    x = zipfile.ZipFile(cp_path).read("word/document.xml").decode("utf-8")
    check(f"{mode} all: no revisions left", "<w:ins " not in x and "<w:del " not in x)
    if mode == "accept":
        check("accept all: insertion kept, deletion removed", "Typed" in x and "Closing" not in x)
        fx = zipfile.ZipFile(cp_path).read("word/footnotes.xml").decode("utf-8")
        check("accept all: both footnotes saved", "Earlier note." in fx and "UI footnote text." in fx)
        m = re.search(r'<w:p><w:pPr>(?:(?!</w:pPr>).)*w:after="(\d+)"(?:(?!</w:p>).)*Second paragraph', x)
        check("paragraph dialog: 18 pt after", m is not None and m.group(1) == "360", m.group(1) if m else None)
    else:
        check("reject all: insertion removed, deletion restored", "Typed" not in x and "Closing" in x)
print(f"\n{sum(results)} / {len(results)} checks passed")
sys.exit(0 if all(results) else 1)
