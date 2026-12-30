# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Legacy binary format import test (.doc / .xls / .ppt and .wps / .et / .dps).

1. The reference office suite creates .doc / .xls / .ppt files via COM (tests/legacy_samples.py).
2. QCOM-SmartDesk --convert reads them and writes docx / xlsx / pptx / pdf / png.
3. The converted content is checked with python-docx / openpyxl / python-pptx and by opening
   the QCOM-SmartDesk-written OOXML files in the reference suite.
4. The legacy files are opened in the QCOM-SmartDesk UI (no error dialog, document window appears).
usage: python tests/legacy_feature_test.py <QCOM-SmartDesk.exe> <work_dir>
"""
import os, sys, shutil, subprocess, time, ctypes
import win32com.client as win32
import win32gui, win32process

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import legacy_samples

exe, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(work, exist_ok=True)
results = []


def check(name, ok, info=""):
    results.append((name, bool(ok)))
    print(("PASS " if ok else "FAIL ") + name + ("  " + str(info) if info else ""), flush=True)


def conv(src, dst):
    if os.path.exists(dst):
        os.remove(dst)
    r = subprocess.run([exe, "--convert", src, dst], capture_output=True, text=True, timeout=180)
    return r.returncode == 0 and os.path.exists(dst)


P = lambda n: os.path.join(work, n)


def com(progid):
    for i in range(2):
        try:
            return win32.DispatchEx(progid)
        except Exception as e:
            print("COM retry:", e)
            time.sleep(3)
    raise RuntimeError("cannot start " + progid)


# ------------------------------------------------------------------ samples
pic = P("legacy_pic.png")
legacy_samples.make_png(pic)
for name, fn in (("legacy.doc", lambda p: legacy_samples.make_doc(p, pic)), ("legacy.xls", legacy_samples.make_xls),
                 ("legacy.ppt", lambda p: legacy_samples.make_ppt(p, pic))):
    if not os.path.exists(P(name)):
        legacy_samples.retry(lambda: fn(P(name)))
check("samples created", all(os.path.exists(P(n)) for n in ("legacy.doc", "legacy.xls", "legacy.ppt")))
for a, b in (("legacy.doc", "legacy_wps.wps"), ("legacy.xls", "legacy_et.et"), ("legacy.ppt", "legacy_dps.dps")):
    shutil.copy(P(a), P(b))

# ------------------------------------------------------------------ Writer (.doc)
import docx
ok = conv(P("legacy.doc"), P("doc_out.docx"))
check("doc -> docx", ok)
if ok:
    d = docx.Document(P("doc_out.docx"))
    paras = d.paragraphs
    texts = [p.text for p in paras]
    check("doc heading style", paras[0].style.name.startswith("Heading 1") and paras[0].text == "Legacy heading", paras[0].style.name)
    runs = {r.text.strip(): r for r in paras[1].runs}
    check("doc bold run", runs.get("Bold text") is not None and runs["Bold text"].bold)
    check("doc italic run", runs.get("italic text") is not None and runs["italic text"].italic)
    red = runs.get("red text")
    check("doc red colour", red is not None and red.font.color.rgb is not None and str(red.font.color.rgb) == "FF0000")
    big = runs.get("big")
    check("doc font size 20pt", big is not None and big.font.size is not None and abs(big.font.size.pt - 20) < 0.1)
    check("doc chinese text", any("中文段落" in t for t in texts))
    check("doc centered paragraph", any(p.text == "Centered paragraph" and p.alignment == 1 for p in paras))
    check("doc table 2x3", len(d.tables) == 1 and [c.text for c in d.tables[0].rows[1].cells] == ["R2C1", "R2C2", "R2C3"])
    check("doc picture", len(d.inline_shapes) == 1)
    check("doc bullets", "Bullet one" in texts and "Bullet two" in texts)
    und = [r for p in paras for r in p.runs if r.text == "Underlined end"]
    check("doc underline", und and und[0].underline)
check("doc -> pdf", conv(P("legacy.doc"), P("doc_out.pdf")))
check("wps -> docx", conv(P("legacy_wps.wps"), P("wps_out.docx")))

# ------------------------------------------------------------------ Sheet (.xls)
import openpyxl
ok = conv(P("legacy.xls"), P("xls_out.xlsx"))
check("xls -> xlsx", ok)
if ok:
    wb = openpyxl.load_workbook(P("xls_out.xlsx"))
    wbv = openpyxl.load_workbook(P("xls_out.xlsx"), data_only=True)
    check("xls sheet names", wb.sheetnames == ["Sales", "Data"], wb.sheetnames)
    ws, wv = wb["Sales"], wbv["Sales"]
    check("xls strings (SST)", ws["A2"].value == "Apple" and ws["A7"].value == "中文")
    check("xls numbers (RK/NUMBER)", ws["B3"].value == 200 and abs(ws["C4"].value - 12.75) < 1e-9 and ws["A8"].value == 123456789)
    check("xls formula text", ws["D2"].value == "=B2*C2" and ws["D5"].value == "=SUM(D2:D4)", (ws["D2"].value, ws["D5"].value))
    check("xls formula cached value", abs((wv["D5"].value or 0) - 150.75) < 1e-9, wv["D5"].value)
    check("xls boolean", ws["A6"].value is True)
    check("xls error formula", ws["B6"].value == "=1/0")
    check("xls string formula", ws["C6"].value == '=A2&"-x"' and wv["C6"].value == "Apple-x", (ws["C6"].value, wv["C6"].value))
    check("xls bold header", ws["A1"].font.b)
    fill = ws["A1"].fill.fgColor.rgb if ws["A1"].fill and ws["A1"].fill.fill_type else None
    check("xls fill colour", fill is not None and str(fill).upper().endswith("FFFF00"), fill)
    check("xls red italic font", ws["A10"].font.i and str(ws["A10"].font.color.rgb).upper().endswith("FF0000"))
    check("xls number format", ws["C2"].number_format == "0.00" and "yy" in ws["A9"].number_format, (ws["C2"].number_format, ws["A9"].number_format))
    check("xls merged cells", "A11:C11" in [str(r) for r in ws.merged_cells.ranges])
    check("xls column width", ws.column_dimensions["A"].width and ws.column_dimensions["A"].width > 15, ws.column_dimensions["A"].width)
    check("xls cross-sheet formula", wb["Data"]["D1"].value == "=Sales!D5" and wb["Data"]["C1"].value == "=SUM(A1:A50)")
    check("xls second sheet rows", wb["Data"]["B50"].value == "row 50")
check("xls -> pdf", conv(P("legacy.xls"), P("xls_out.pdf")))
check("et -> xlsx", conv(P("legacy_et.et"), P("et_out.xlsx")))

# ------------------------------------------------------------------ Slides (.ppt)
import pptx
ok = conv(P("legacy.ppt"), P("ppt_out.pptx"))
check("ppt -> pptx", ok)
if ok:
    pr = pptx.Presentation(P("ppt_out.pptx"))
    sl = list(pr.slides)
    check("ppt slide count", len(sl) == 3, len(sl))
    t0 = [sh.text_frame.text for sh in sl[0].shapes if sh.has_text_frame]
    check("ppt title slide text", "Legacy deck title" in t0 and "Subtitle 中文" in t0, t0)
    body = [sh for sh in sl[1].shapes if sh.has_text_frame and "First point" in sh.text_frame.text]
    check("ppt body paragraphs", body and [p.text for p in body[0].text_frame.paragraphs] == ["First point", "Second point", "Third point"])
    check("ppt bold run", body and body[0].text_frame.paragraphs[1].runs[0].font.bold)
    pics = [sh for sh in sl[2].shapes if sh.shape_type == 13]
    check("ppt picture", len(pics) == 1 and abs(pics[0].left - 100 * 12700) < 20000 and abs(pics[0].width - 320 * 12700) < 20000)
    rects = [sh for sh in sl[2].shapes if sh.shape_type == 1 and not sh.text_frame.text]
    check("ppt rectangle fill", rects and str(rects[0].fill.fore_color.rgb) == "00FF00")
    check("ppt text box", any(sh.has_text_frame and sh.text_frame.text == "Picture caption" for sh in sl[2].shapes))
ok = conv(P("legacy.ppt"), P("ppt_out%d.png"))
check("ppt -> png", ok or os.path.exists(P("ppt_out3.png")))
if os.path.exists(P("ppt_out3.png")):
    from PIL import Image
    im = Image.open(P("ppt_out3.png")).convert("RGB")
    W, H = im.size
    px = lambda x, y: im.getpixel((int(W * x / 960), int(H * y / 540)))
    check("ppt picture rendered", px(130, 130) == (30, 120, 220) and px(260, 200) == (250, 200, 0), (px(130, 130), px(260, 200)))
    check("ppt rectangle rendered", px(575, 150) == (0, 255, 0), px(575, 150))
check("dps -> pptx", conv(P("legacy_dps.dps"), P("dps_out.pptx")))

# ------------------------------------------------------------------ robustness: damaged legacy files must fail cleanly
import random
random.seed(7)
bad = []
for name, out in (("legacy.doc", "fz.docx"), ("legacy.xls", "fz.xlsx"), ("legacy.ppt", "fz.pptx")):
    src = open(P(name), "rb").read()
    for k in range(12):
        b = bytearray(src)
        if k % 3 == 0:
            b = b[:random.randint(600, len(b))]
        else:
            for _ in range(random.randint(1, 40)):
                i = random.randint(512, len(b) - 1)
                b[i] = random.randint(0, 255)
        fp = P("fz_" + name)
        open(fp, "wb").write(b)
        try:
            r = subprocess.run([exe, "--convert", fp, P(out)], capture_output=True, timeout=60)
            if r.returncode not in (0, 3):
                bad.append((name, k, hex(r.returncode & 0xFFFFFFFF)))
        except subprocess.TimeoutExpired:
            bad.append((name, k, "timeout"))
check("damaged files: no crash / hang (36 mutations)", not bad, bad)

# ------------------------------------------------------------------ reference suite re-saves of the OOXML samples as legacy files
samples = os.path.join(os.path.dirname(os.path.abspath(__file__)), "samples")
if os.path.exists(os.path.join(samples, "sample.docx")):
    try:
        word = com("Word.Application")
        word.Visible = False
        word.DisplayAlerts = 0
        d = word.Documents.Open(os.path.join(samples, "sample.docx"), ReadOnly=True)
        d.SaveAs2(P("sample_resaved.doc"), 0)
        d.Close(0)
        word.Quit()
        ok = conv(os.path.join(samples, "sample.docx"), P("s_from_docx.docx")) and conv(P("sample_resaved.doc"), P("s_from_doc.docx"))
        a = [p.text for p in docx.Document(P("s_from_docx.docx")).paragraphs]
        b = [p.text for p in docx.Document(P("s_from_doc.docx")).paragraphs]
        sa = [p.style.name for p in docx.Document(P("s_from_docx.docx")).paragraphs]
        sb = [p.style.name for p in docx.Document(P("s_from_doc.docx")).paragraphs]
        check("sample.docx re-saved as .doc reads like the docx (text + styles)", ok and a == b and sa == sb)
    except Exception as e:
        check("sample.docx re-saved as .doc reads like the docx (text + styles)", False, e)
if os.path.exists(os.path.join(samples, "sample.xlsx")):
    try:
        xl = com("Excel.Application")
        xl.Visible = False
        xl.DisplayAlerts = False
        b = xl.Workbooks.Open(os.path.join(samples, "sample.xlsx"), ReadOnly=True)
        b.SaveAs(P("sample_resaved.xls"), 56)
        b.Close(False)
        xl.Quit()
        ok = conv(os.path.join(samples, "sample.xlsx"), P("s_from_xlsx.xlsx")) and conv(P("sample_resaved.xls"), P("s_from_xls.xlsx"))
        A, B = openpyxl.load_workbook(P("s_from_xlsx.xlsx")), openpyxl.load_workbook(P("s_from_xls.xlsx"))
        diff = [(n, c.coordinate) for n in A.sheetnames for row in A[n].iter_rows() for c in row if c.value != B[n][c.coordinate].value]
        check("sample.xlsx re-saved as .xls reads like the xlsx (all cell values/formulas)", ok and A.sheetnames == B.sheetnames and not diff, diff[:5])
    except Exception as e:
        check("sample.xlsx re-saved as .xls reads like the xlsx (all cell values/formulas)", False, e)
if os.path.exists(os.path.join(samples, "sample.pptx")):
    try:
        pp = com("PowerPoint.Application")
        pr = pp.Presentations.Open(os.path.join(samples, "sample.pptx"), ReadOnly=True, WithWindow=False)
        pr.SaveAs(P("sample_resaved.ppt"), 1)
        pr.Close()
        pp.Quit()
        ok = conv(os.path.join(samples, "sample.pptx"), P("s_from_pptx.pptx")) and conv(P("sample_resaved.ppt"), P("s_from_ppt.pptx"))
        tx = lambda f: [[sh.text_frame.text for sh in s.shapes if sh.has_text_frame] for s in pptx.Presentation(f).slides]
        check("sample.pptx re-saved as .ppt reads like the pptx (slide texts)", ok and tx(P("s_from_pptx.pptx")) == tx(P("s_from_ppt.pptx")))
    except Exception as e:
        check("sample.pptx re-saved as .ppt reads like the pptx (slide texts)", False, e)

# ------------------------------------------------------------------ open QCOM-SmartDesk output in the reference suite
try:
    word = com("Word.Application")
    word.Visible = False
    word.DisplayAlerts = 0
    try:
        d = word.Documents.Open(P("doc_out.docx"), ReadOnly=True)
        txt = d.Content.Text
        check("reference app opens DOCX: converted doc", "Legacy heading" in txt and "R2C3" in txt and d.Tables.Count == 1 and d.InlineShapes.Count == 1)
        d.Close(0)
    finally:
        word.Quit()
except Exception as e:
    check("reference app opens DOCX: converted doc", False, e)
try:
    xl = com("Excel.Application")
    xl.Visible = False
    xl.DisplayAlerts = False
    try:
        b = xl.Workbooks.Open(P("xls_out.xlsx"), ReadOnly=True)
        s = b.Worksheets("Sales")
        check("reference app opens XLSX: converted xls", s.Range("D5").Formula == "=SUM(D2:D4)" and abs(s.Range("D5").Value - 150.75) < 1e-9 and b.Worksheets.Count == 2)
        b.Close(False)
    finally:
        xl.Quit()
except Exception as e:
    check("reference app opens XLSX: converted xls", False, e)
try:
    pp = com("PowerPoint.Application")
    try:
        pr = pp.Presentations.Open(P("ppt_out.pptx"), ReadOnly=True, WithWindow=False)
        check("reference app opens PPTX: converted ppt", pr.Slides.Count == 3 and pr.Slides(2).Shapes(1).TextFrame.TextRange.Text == "Agenda")
        pr.Close()
    finally:
        pp.Quit()
except Exception as e:
    check("reference app opens PPTX: converted ppt", False, e)

# ------------------------------------------------------------------ open legacy files in the UI
def windows_of(pid):
    out = []
    def cb(h, _):
        if win32gui.IsWindowVisible(h) and win32process.GetWindowThreadProcessId(h)[1] == pid:
            out.append((win32gui.GetClassName(h), win32gui.GetWindowText(h)))
        return True
    win32gui.EnumWindows(cb, None)
    return out


for name in ("legacy.doc", "legacy.xls", "legacy.ppt", "legacy_wps.wps", "legacy_et.et", "legacy_dps.dps"):
    p = subprocess.Popen([exe, P(name)])
    found, wins = False, []
    for _ in range(40):
        time.sleep(0.25)
        wins = windows_of(p.pid)
        if any(name in t for c, t in wins) or any(c == "#32770" for c, t in wins):
            break
    time.sleep(0.5)
    wins = windows_of(p.pid)
    found = any(name in t for c, t in wins) and not any(c == "#32770" for c, t in wins)
    check("UI opens " + name, found, wins)
    p.kill()

npass = sum(1 for _, ok in results if ok)
print("\n%d/%d checks passed" % (npass, len(results)))
sys.exit(0 if npass == len(results) else 1)
