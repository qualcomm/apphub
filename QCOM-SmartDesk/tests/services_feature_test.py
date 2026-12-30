# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Shared services test: AutoSave + crash recovery, templates, Options, print dialog / preview /
page setup. Drives QCOM-SmartDesk through window messages (like tests/pdf_ui_test.py).

usage: python tests/services_feature_test.py <QCOM-SmartDesk.exe> <work_dir>
The test uses its own recovery folder (QCOM_SMARTDESK_RECOVERY_DIR) and restores changed settings.
"""
import os, sys, time, subprocess, shutil, ctypes, winreg
import win32gui, win32con, win32process, win32api
import win32com.client as win32

exe, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(work, exist_ok=True)
results = []
P = lambda n: os.path.join(work, n)


def check(name, ok, info=""):
    results.append((name, bool(ok)))
    print(("PASS " if ok else "FAIL ") + name + ("  " + str(info) if info else ""), flush=True)


CMD_NEW_DOC, CMD_SAVEAS, CMD_PRINT, CMD_PREVIEW, CMD_CLOSE = 100, 105, 107, 108, 109
CMD_NEW_TEMPLATE, CMD_OPTIONS, CMD_RECOVERY, CMD_PAGE_SETUP = 240, 241, 242, 243
BM_CLICK, BM_GETCHECK = 0x00F5, 0x00F0
CB_SETCURSEL, CB_GETCURSEL, CB_FINDSTRINGEXACT = 0x014E, 0x0147, 0x0158
CBN_SELCHANGE = 1
EM_REPLACESEL, EM_SETSEL = 0x00C2, 0x00B1

rec_dir = P("recovery")
shutil.rmtree(rec_dir, ignore_errors=True)
os.makedirs(rec_dir)
env = dict(os.environ, QCOM_SMARTDESK_RECOVERY_DIR=rec_dir, QCOM_SMARTDESK_AUTOSAVE_SECONDS="2")

# settings that the test changes
KEY = r"Software\QCOM-SmartDesk"


def reg_get(name):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, KEY) as k:
            return winreg.QueryValueEx(k, name)
    except OSError:
        return None


def reg_restore(name, old):
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, KEY) as k:
        if old is None:
            try:
                winreg.DeleteValue(k, name)
            except OSError:
                pass
        else:
            winreg.SetValueEx(k, name, 0, old[1], old[0])


saved_settings = {n: reg_get(n) for n in ("UserName", "AutoSaveMinutes", "Tabs", "LastPrinter", "PrintOrientation", "DefaultSaveWriter")}


def top_windows(pid):
    out = []
    def cb(h, _):
        if win32gui.IsWindowVisible(h) and win32process.GetWindowThreadProcessId(h)[1] == pid:
            out.append(h)
        return True
    win32gui.EnumWindows(cb, None)
    return out


def wait_window(pid, cls=None, title_part=None, timeout=15):
    t0 = time.time()
    while time.time() - t0 < timeout:
        for h in top_windows(pid):
            if (cls is None or win32gui.GetClassName(h) == cls) and (title_part is None or title_part in win32gui.GetWindowText(h)):
                return h
        time.sleep(0.2)
    return None


def fits(h):
    """True when the dialog lies inside its monitor's work area and every visible child control lies inside the client area (nothing clipped)."""
    cw, ch = win32gui.GetClientRect(h)[2:]
    l, t, r, b = win32gui.GetWindowRect(h)
    wa = win32api.GetMonitorInfo(win32api.MonitorFromWindow(h, 2))["Work"]
    ok = l >= wa[0] - 2 and t >= wa[1] - 2 and r <= wa[2] + 2 and b <= wa[3] + 2
    c = win32gui.GetWindow(h, win32con.GW_CHILD)
    while c:
        if win32gui.IsWindowVisible(c):
            x0, y0 = win32gui.ScreenToClient(h, win32gui.GetWindowRect(c)[:2])
            x1, y1 = win32gui.ScreenToClient(h, win32gui.GetWindowRect(c)[2:])
            if x0 < -1 or y0 < -1 or x1 > cw + 1 or y1 > ch + 1:
                ok = False
        c = win32gui.GetWindow(c, win32con.GW_HWNDNEXT)
    return ok


def child(h, ctl_id):
    try:
        return win32gui.GetDlgItem(h, ctl_id)
    except Exception:
        return 0


def find_child_class(h, cls):
    out = []
    def cb(c, _):
        if win32gui.GetClassName(c) == cls:
            out.append(c)
        return True
    win32gui.EnumChildWindows(h, cb, None)
    return out


def text_of(h):
    n = win32gui.SendMessage(h, win32con.WM_GETTEXTLENGTH, 0, 0)
    buf = ctypes.create_unicode_buffer(n + 1)
    ctypes.windll.user32.SendMessageW(h, win32con.WM_GETTEXT, n + 1, buf)
    return buf.value


def set_text(h, s):
    ctypes.windll.user32.SendMessageW(h, win32con.WM_SETTEXT, 0, ctypes.c_wchar_p(s))


def command(h, cmd, ctl=0, code=0):
    win32gui.PostMessage(h, win32con.WM_COMMAND, (code << 16) | cmd, ctl)


def click(form, ctl_id):
    c = child(form, ctl_id)
    win32gui.PostMessage(form, win32con.WM_COMMAND, ctl_id, c)


def combo_select(form, ctl_id, index):
    c = child(form, ctl_id)
    win32gui.SendMessage(c, CB_SETCURSEL, index, 0)
    win32gui.PostMessage(form, win32con.WM_COMMAND, (CBN_SELCHANGE << 16) | ctl_id, c)


def type_into_richedit(doc, s):
    re = find_child_class(doc, "RICHEDIT50W")
    if not re:
        return False
    ctypes.windll.user32.SendMessageW(re[0], EM_SETSEL, -1, -1)
    # EM_REPLACESEL with undo = TRUE behaves like typing (EN_CHANGE -> title gets the dirty mark)
    ctypes.windll.user32.SendMessageW(re[0], EM_REPLACESEL, 1, ctypes.c_wchar_p(s))
    return True


def richedit_text(doc):
    re = find_child_class(doc, "RICHEDIT50W")
    return text_of(re[0]) if re else ""


def files_in(d, ext):
    return [f for f in os.listdir(d) if f.endswith(ext)]


def kill(p):
    try:
        p.kill()
        p.wait(10)
    except Exception:
        pass


def close_all(p):
    """Closes every window of the process answering 'No' to save prompts; returns True when the process exits."""
    for _ in range(40):
        if p.poll() is not None:
            return True
        for h in top_windows(p.pid):
            cls = win32gui.GetClassName(h)
            if cls == "#32770":  # save prompt: No
                win32gui.PostMessage(h, win32con.WM_COMMAND, 7, 0)
            elif cls != "QCSDForm":
                win32gui.PostMessage(h, win32con.WM_CLOSE, 0, 0)
        time.sleep(0.4)
    return p.poll() is not None


# ------------------------------------------------------------------ AutoSave + recovery
p = subprocess.Popen([exe, "--writer"], env=env)
doc = wait_window(p.pid, "QCSDWriterWnd")
check("writer window", doc)
marker = "AutoSave marker 自动保存 12345"
type_into_richedit(doc, marker)
time.sleep(0.5)
check("document marked dirty", win32gui.GetWindowText(doc).startswith("*"), win32gui.GetWindowText(doc))
time.sleep(3.5)
copies = files_in(rec_dir, ".docx")
check("autosave wrote a recovery copy", len(copies) == 1 and len(files_in(rec_dir, ".qcsdr")) == 1, os.listdir(rec_dir))
if copies:
    import docx
    d = docx.Document(os.path.join(rec_dir, copies[0]))
    check("recovery copy content", marker in "\n".join(x.text for x in d.paragraphs))
check("session lock present", len(files_in(rec_dir, ".lock")) == 1)
kill(p)  # simulated crash
time.sleep(0.5)
check("recovery copy survives a crash", len(files_in(rec_dir, ".docx")) == 1 and len(files_in(rec_dir, ".lock")) == 0, os.listdir(rec_dir))

p = subprocess.Popen([exe], env=env)
form = wait_window(p.pid, "QCSDForm", None, 15)
check("recovery dialog shown at start", form and ("Recovery" in win32gui.GetWindowText(form) or "恢复" in win32gui.GetWindowText(form)),
      form and win32gui.GetWindowText(form))
if form:
    click(form, 301)  # Open
    doc = wait_window(p.pid, "QCSDWriterWnd", None, 15)
    check("recovered document opened", doc and marker in richedit_text(doc), doc and richedit_text(doc)[:60])
    check("recovered document is modified/untitled", doc and win32gui.GetWindowText(doc).startswith("*"), doc and win32gui.GetWindowText(doc))
    time.sleep(0.5)
    left = os.listdir(rec_dir)
    check("old copy removed, new session copy written", len(files_in(rec_dir, ".docx")) == 1 and not any(f.startswith(copies[0].split("_")[0] + "_") for f in left) if copies else False, left)
check("normal close removes recovery files", close_all(p) and not files_in(rec_dir, ".docx") and not files_in(rec_dir, ".qcsdr"), os.listdir(rec_dir))

# Sheet: AutoSave copy in xlsx format
p = subprocess.Popen([exe, "--sheet"], env=env)
sh = wait_window(p.pid, "QCSDSheetWnd")
time.sleep(1)
if sh:
    grid = None
    for c in find_child_class(sh, "QCSDSheetGrid") or []:
        grid = c
    target = grid or sh
    win32gui.PostMessage(target, win32con.WM_CHAR, ord("4"), 0)  # starts the in-cell editor
    time.sleep(0.5)
    ed = [c for c in find_child_class(sh, "Edit") if win32gui.GetDlgCtrlID(c) == 14]  # in-cell editor
    if ed:
        win32gui.SendMessage(ed[0], win32con.WM_CHAR, ord("2"), 0)
        win32gui.PostMessage(ed[0], win32con.WM_KEYDOWN, win32con.VK_RETURN, 0)
    time.sleep(1)
    check("sheet marked dirty", win32gui.GetWindowText(sh).startswith("*"), win32gui.GetWindowText(sh))
    time.sleep(3)
    xl = files_in(rec_dir, ".xlsx")
    ok = False
    if xl:
        import openpyxl
        ok = openpyxl.load_workbook(os.path.join(rec_dir, xl[0])).active["A1"].value == 42
    check("sheet autosave copy (xlsx)", ok, os.listdir(rec_dir))
close_all(p)

# ------------------------------------------------------------------ templates (CLI + reference suite)
import docx, openpyxl, pptx
tmpl = {("writer", 0): "t_resume.docx", ("writer", 1): "t_letter.docx", ("writer", 2): "t_report.docx", ("writer", 3): "t_minutes.docx",
        ("sheet", 0): "t_budget.xlsx", ("sheet", 1): "t_invoice.xlsx", ("sheet", 2): "t_schedule.xlsx",
        ("slides", 0): "t_ocean.pptx", ("slides", 1): "t_midnight.pptx", ("slides", 2): "t_fresh.pptx", ("slides", 3): "t_sunset.pptx"}
ok_all = True
for (k, i), name in tmpl.items():
    r = subprocess.run([exe, "--lang", "en", "--template", k, str(i), P(name)], capture_output=True, text=True)
    ok_all &= r.returncode == 0 and os.path.exists(P(name))
check("built-in templates written", ok_all)
d = docx.Document(P("t_resume.docx"))
check("resume template content", d.paragraphs[0].text == "Your Name" and any(p.style.name.startswith("Heading 1") for p in d.paragraphs))
check("report template table", len(docx.Document(P("t_report.docx")).tables) == 1)
wbk = openpyxl.load_workbook(P("t_budget.xlsx"))
check("budget template formulas", wbk.active["D5"].value == "=B5-C5" and wbk.active["B13"].value == "=SUM(B5:B12)")
wbk = openpyxl.load_workbook(P("t_invoice.xlsx"))
check("invoice template formulas", wbk.active["D19"].value == "=D16+D18" and wbk.active["E2"].value == "=TODAY()")
pr = pptx.Presentation(P("t_midnight.pptx"))
check("themed deck: 4 slides with title text", len(pr.slides) == 4 and any(sh.has_text_frame and sh.text_frame.text == "Presentation Title" for sh in pr.slides[0].shapes))
try:
    word = win32.DispatchEx("Word.Application")
    word.Visible = False
    word.DisplayAlerts = 0
    dd = word.Documents.Open(P("t_report.docx"), ReadOnly=True)
    check("reference app opens DOCX: report template", "Executive Summary" in dd.Content.Text and dd.Tables.Count == 1)
    dd.Close(0)
    # user template (.dotx) for the gallery test
    dd = word.Documents.Open(P("t_letter.docx"))
    dotx = P("UserLetter.dotx")
    if os.path.exists(dotx):
        os.remove(dotx)
    dd.SaveAs2(dotx, 14)  # wdFormatXMLTemplate
    dd.Close(0)
    word.Quit()
except Exception as e:
    check("reference app opens DOCX: report template", False, e)
try:
    xl = win32.DispatchEx("Excel.Application")
    xl.Visible = False
    xl.DisplayAlerts = False
    b = xl.Workbooks.Open(P("t_invoice.xlsx"), ReadOnly=True)
    check("reference app opens XLSX: invoice template", abs(b.ActiveSheet.Range("D19").Value - (1200 + 499 + 400) * 1.08) < 1e-6, b.ActiveSheet.Range("D19").Value)
    b.Close(False)
    xl.Quit()
except Exception as e:
    check("reference app opens XLSX: invoice template", False, e)
try:
    pp = win32.DispatchEx("PowerPoint.Application")
    prs = pp.Presentations.Open(P("t_sunset.pptx"), ReadOnly=True, WithWindow=False)
    check("reference app opens PPTX: themed deck", prs.Slides.Count == 4)
    prs.Close()
    pp.Quit()
except Exception as e:
    check("reference app opens PPTX: themed deck", False, e)

# gallery UI: built-in invoice -> untitled workbook
p = subprocess.Popen([exe, "--lang", "en"], env=env)
home = wait_window(p.pid, "QCSDHomeWnd")
command(home, CMD_NEW_TEMPLATE)
g = wait_window(p.pid, "QCSDForm", "Template")
check("template gallery opens", g)
if g:
    check("template gallery is not clipped", fits(g))
    combo_select(g, 500, 1)  # Spreadsheets
    time.sleep(0.8)
    lv = child(g, 501)
    check("gallery lists blank + 3 sheet templates", win32gui.SendMessage(lv, 0x1004, 0, 0) >= 4)  # LVM_GETITEMCOUNT
    for _ in range(2):
        win32gui.PostMessage(lv, win32con.WM_KEYDOWN, win32con.VK_RIGHT, 0)
        win32gui.PostMessage(lv, win32con.WM_KEYUP, win32con.VK_RIGHT, 0)
    time.sleep(0.5)
    click(g, 1)
    sh = wait_window(p.pid, "QCSDSheetWnd")
    time.sleep(1)
    t = sh and win32gui.GetWindowText(sh)
    check("invoice template opens as untitled workbook", t and t.startswith("Book1") , t)
close_all(p)
# user template .dotx opened as an untitled document
if os.path.exists(P("UserLetter.dotx")):
    udir = os.path.join(os.environ["APPDATA"], "QCOM-SmartDesk", "Templates")
    os.makedirs(udir, exist_ok=True)
    ut = os.path.join(udir, "QCSDTestLetter.dotx")
    shutil.copy(P("UserLetter.dotx"), ut)
    p = subprocess.Popen([exe, "--lang", "en"], env=env)
    home = wait_window(p.pid, "QCSDHomeWnd")
    command(home, CMD_NEW_TEMPLATE)
    g = wait_window(p.pid, "QCSDForm", "Template")
    if g:
        combo_select(g, 500, 0)
        time.sleep(0.8)
        lv = child(g, 501)
        n = win32gui.SendMessage(lv, 0x1004, 0, 0)
        win32gui.PostMessage(lv, win32con.WM_KEYDOWN, win32con.VK_END, 0)
        time.sleep(0.5)
        click(g, 1)
        doc = wait_window(p.pid, "QCSDWriterWnd")
        time.sleep(1)
        t = doc and win32gui.GetWindowText(doc)
        check("user .dotx opens as untitled document", t and t.startswith("Document1") and doc and "Dear" in richedit_text(doc), (n, t))
    close_all(p)
    os.remove(ut)

# ------------------------------------------------------------------ Options
p = subprocess.Popen([exe, "--lang", "en"], env=env)
home = wait_window(p.pid, "QCSDHomeWnd")
command(home, CMD_OPTIONS)
o = wait_window(p.pid, "QCSDForm", "Options")
check("options dialog opens", o)
if o:
    check("options dialog is not clipped", fits(o))
    set_text(child(o, 408), "QCOM-SmartDesk Test User")
    set_text(child(o, 404), "7")
    combo_select(o, 406, 1)  # RTF default
    time.sleep(0.3)
    click(o, 1)
    time.sleep(1)
    check("options: user name saved", (reg_get("UserName") or [None])[0] == "QCOM-SmartDesk Test User", reg_get("UserName"))
    check("options: autosave interval saved", (reg_get("AutoSaveMinutes") or [None])[0] == 7, reg_get("AutoSaveMinutes"))
    check("options: default Writer format saved", (reg_get("DefaultSaveWriter") or [None])[0] == 1, reg_get("DefaultSaveWriter"))
close_all(p)
with open(P("author.txt"), "w", encoding="utf-8") as f:
    f.write("author test\n")
subprocess.run([exe, "--convert", P("author.txt"), P("author.docx")], capture_output=True)
check("user name used as document author", docx.Document(P("author.docx")).core_properties.author == "QCOM-SmartDesk Test User",
      docx.Document(P("author.docx")).core_properties.author)

# ------------------------------------------------------------------ print preview / print dialog / page setup
sample = P("multipage.docx")
dd = docx.Document()
for i in range(1, 4):
    dd.add_heading("Page %d heading" % i, 1)
    for k in range(12):
        dd.add_paragraph("Paragraph %d.%d " % (i, k) + "lorem ipsum dolor sit amet " * 8)
    if i < 3:
        dd.add_page_break()
dd.save(sample)
pdf_out = P("printed.pdf")
for f in (pdf_out,):
    if os.path.exists(f):
        os.remove(f)
penv = dict(env, QCOM_SMARTDESK_PRINT_OUTPUT=pdf_out)
p = subprocess.Popen([exe, "--lang", "en", sample], env=penv)
doc = wait_window(p.pid, "QCSDWriterWnd")
command(doc, CMD_PREVIEW)
pv = wait_window(p.pid, "QCSDForm", "Print Preview")
check("print preview window", pv)
if pv:
    of = text_of(child(pv, 706))
    check("preview page count", of.startswith("of ") and int(of[3:]) >= 3, of)
    click(pv, 703)
    time.sleep(0.4)
    check("preview next page", text_of(child(pv, 705)) == "2", text_of(child(pv, 705)))
    click(pv, 704)
    time.sleep(0.4)
    check("preview last page", text_of(child(pv, 705)) == of[3:])
    combo_select(pv, 708, 4)  # 100 %
    time.sleep(0.4)
    check("preview zoom 100%", win32gui.SendMessage(child(pv, 708), CB_GETCURSEL, 0, 0) == 4)
    click(pv, 709)
    time.sleep(0.4)
    check("preview zoom in", win32gui.SendMessage(child(pv, 708), CB_GETCURSEL, 0, 0) == 5, win32gui.SendMessage(child(pv, 708), CB_GETCURSEL, 0, 0))
    click(pv, 707)
    click(pv, 707)
    time.sleep(0.4)
    check("preview zoom out", win32gui.SendMessage(child(pv, 708), CB_GETCURSEL, 0, 0) == 3, win32gui.SendMessage(child(pv, 708), CB_GETCURSEL, 0, 0))
    win32gui.PostMessage(pv, win32con.WM_CLOSE, 0, 0)
    time.sleep(0.5)
command(doc, CMD_PRINT)
pd = wait_window(p.pid, "QCSDForm", "Print")
check("print dialog", pd)
printed = False
if pd:
    check("print dialog is not clipped", fits(pd))
    cb = child(pd, 600)
    idx = win32gui.SendMessage(cb, CB_FINDSTRINGEXACT, -1, "Microsoft Print to PDF")
    if idx >= 0:
        combo_select(pd, 600, idx)
        time.sleep(1)
        set_text(child(pd, 602), "2")
        win32gui.SendMessage(child(pd, 607), BM_CLICK, 0, 0)
        set_text(child(pd, 608), "2")
        time.sleep(0.3)
        check("print dialog page label", "of" in text_of(child(pd, 612)), text_of(child(pd, 612)))
        click(pd, 1)
        for _ in range(60):
            time.sleep(0.5)
            if os.path.exists(pdf_out) and os.path.getsize(pdf_out) > 0:
                try:
                    import pypdf
                    rd = pypdf.PdfReader(pdf_out)
                    printed = len(rd.pages) == 2 and "Page 2 heading" in rd.pages[0].extract_text() and "Page 2 heading" in rd.pages[1].extract_text()
                    break
                except Exception:
                    pass
        check("printed page 2 twice (copies + range) to PDF", printed)
    else:
        check("Microsoft Print to PDF available", False)
        win32gui.PostMessage(pd, win32con.WM_CLOSE, 0, 0)
# page setup -> landscape letter
time.sleep(0.5)
command(doc, CMD_PAGE_SETUP)
ps = wait_window(p.pid, "QCSDForm", "Page Setup")
check("page setup dialog", ps)
if ps:
    check("page setup dialog is not clipped", fits(ps))
    combo_select(ps, 800, 1)  # Letter
    time.sleep(0.3)
    win32gui.SendMessage(child(ps, 804), BM_CLICK, 0, 0)
    time.sleep(0.3)
    check("page setup landscape size", text_of(child(ps, 801)) == "279.4" and text_of(child(ps, 802)) == "215.9", (text_of(child(ps, 801)), text_of(child(ps, 802))))
    click(ps, 1)
    time.sleep(0.8)
    check("page setup marks the document modified", win32gui.GetWindowText(doc).startswith("*"))
    if os.path.exists(pdf_out):
        os.remove(pdf_out)
    command(doc, CMD_PRINT)
    pd = wait_window(p.pid, "QCSDForm", "Print")
    if pd:
        click(pd, 1)
        ok = False
        for _ in range(60):
            time.sleep(0.5)
            if os.path.exists(pdf_out) and os.path.getsize(pdf_out) > 0:
                try:
                    import pypdf
                    rd = pypdf.PdfReader(pdf_out)
                    bx = rd.pages[0].mediabox
                    ok = float(bx.width) > float(bx.height) and abs(float(bx.width) - 792) < 3
                    break
                except Exception:
                    pass
        check("landscape letter page printed", ok)
close_all(p)
kill(p)

for n, v in saved_settings.items():
    reg_restore(n, v)
npass = sum(1 for _, ok in results if ok)
print("\n%d/%d checks passed" % (npass, len(results)))
sys.exit(0 if npass == len(results) else 1)
