# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Compatibility test against the reference office suite (needs it + pywin32).

1. reference suite -> QCOM-SmartDesk: reference suite creates documents, QCOM-SmartDesk converts them (docx/xlsx/pptx and PDF).
2. QCOM-SmartDesk -> reference suite: reference suite opens the files written by QCOM-SmartDesk without repair prompts and
   the content is checked.
usage: python tests/compat_test.py <QCOM-SmartDesk.exe> <work_dir>
"""
import os, sys, subprocess, time
import win32com.client as win32

exe, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(work, exist_ok=True)
results = []


def check(name, ok, info=""):
    results.append((name, ok))
    print(("PASS " if ok else "FAIL ") + name + ("  " + str(info) if info else ""))


def conv(src, dst):
    if os.path.exists(dst):
        os.remove(dst)
    r = subprocess.run([exe, "--convert", src, dst], capture_output=True, text=True, timeout=180)
    return r.returncode == 0 and os.path.exists(dst)


P = lambda n: os.path.join(work, n)

# ------------------------------------------------------------------ DOCX
word = win32.DispatchEx("Word.Application")
word.Visible = False
word.DisplayAlerts = 0
try:
    d = word.Documents.Add()
    sel = word.Selection
    sel.Style = d.Styles(-2)  # Heading 1
    sel.TypeText("reference suite heading")
    sel.TypeParagraph()
    sel.Style = d.Styles(-1)  # Normal
    sel.Font.Bold = True
    sel.TypeText("Bold ")
    sel.Font.Bold = False
    sel.TypeText("plain 中文文本")
    sel.TypeParagraph()
    t = d.Tables.Add(sel.Range, 2, 2)
    for i in range(1, 3):
        for j in range(1, 3):
            t.Cell(i, j).Range.Text = f"c{i}{j}"
    d.SaveAs2(P("word_src.docx"), 16)
    d.Close(False)
    check("DOCX source->QCOM-SmartDesk docx", conv(P("word_src.docx"), P("word_q.docx")))
    check("DOCX source->QCOM-SmartDesk pdf", conv(P("word_src.docx"), P("word_q.pdf")))
    for f in ["word_q.docx", os.path.join(os.path.dirname(work), "samples", "out2.docx")]:
        fp = P(f) if not os.path.isabs(f) else f
        if not os.path.exists(fp):
            continue
        d = word.Documents.Open(fp, False, True, False)
        txt = d.Content.Text
        check(f"reference app opens DOCX: {os.path.basename(fp)}", len(txt) > 5, repr(txt[:60]))
        if f == "word_q.docx":
            check("  heading style kept", d.Paragraphs(1).Style.NameLocal in ("Heading 1", "标题 1"), d.Paragraphs(1).Style.NameLocal)
            check("  table kept", d.Tables.Count == 1 and "c22" in d.Tables(1).Range.Text)
        d.Close(False)
except Exception as e:
    check("DOCX test", False, e)
finally:
    word.Quit()

# ------------------------------------------------------------------ XLSX
xl = win32.DispatchEx("Excel.Application")
xl.Visible = False
xl.DisplayAlerts = False
try:
    wb = xl.Workbooks.Add()
    ws = wb.Worksheets(1)
    ws.Range("A1").Value = "Item"
    ws.Range("B1").Value = "Qty"
    for i in range(2, 6):
        ws.Cells(i, 1).Value = f"x{i}"
        ws.Cells(i, 2).Value = i * 10
    ws.Range("B6").Formula = "=SUM(B2:B5)"
    ws.Range("C2").Formula = "=B2*2"
    ws.Range("C2:C5").FillDown()
    ws.Range("A1:B1").Font.Bold = True
    wb.SaveAs(P("excel_src.xlsx"), 51)
    wb.Close(False)
    check("XLSX source->QCOM-SmartDesk xlsx", conv(P("excel_src.xlsx"), P("excel_q.xlsx")))
    check("XLSX source->QCOM-SmartDesk csv", conv(P("excel_src.xlsx"), P("excel_q.csv")))
    csv = open(P("excel_q.csv"), encoding="utf-8-sig").read()
    check("  computed SUM 140 in CSV", ",140" in csv, csv.splitlines()[5] if len(csv.splitlines()) > 5 else csv)
    check("  shared formula C5=100", "x5,50,100" in csv)
    for fp in [P("excel_q.xlsx"), os.path.join(os.path.dirname(work), "samples", "out2.xlsx")]:
        if not os.path.exists(fp):
            continue
        wb = xl.Workbooks.Open(fp, 0, True)
        ws = wb.Worksheets(1)
        repaired = "Repaired" in wb.Name or "修复" in wb.Name
        check(f"reference app opens XLSX: {os.path.basename(fp)}", not repaired and ws.UsedRange.Rows.Count > 3, wb.Name)
        if fp.endswith("excel_q.xlsx"):
            check("  formula kept", ws.Range("B6").Formula == "=SUM(B2:B5)" and ws.Range("B6").Value == 140, ws.Range("B6").Formula)
            check("  bold kept", bool(ws.Range("A1").Font.Bold))
        else:
            check("  cross-sheet formula", wb.Worksheets(2).Range("B1").Value == 240, wb.Worksheets(2).Range("B1").Value)
        wb.Close(False)
except Exception as e:
    check("XLSX test", False, e)
finally:
    xl.Quit()

# ------------------------------------------------------------------ PPTX
pp = win32.DispatchEx("PowerPoint.Application")
try:
    pres = pp.Presentations.Add(False)
    s = pres.Slides.Add(1, 1)  # ppLayoutTitle
    s.Shapes(1).TextFrame.TextRange.Text = "PPTX title"
    s.Shapes(2).TextFrame.TextRange.Text = "Subtitle"
    s2 = pres.Slides.Add(2, 2)  # ppLayoutText
    s2.Shapes(1).TextFrame.TextRange.Text = "Bullets"
    s2.Shapes(2).TextFrame.TextRange.Text = "One\rTwo\rThree"
    sh = s2.Shapes.AddShape(1, 400, 300, 150, 80)
    sh.TextFrame.TextRange.Text = "Shape"
    pres.SaveAs(P("ppt_src.pptx"), 24)
    pres.Close()
    check("PPTX source->QCOM-SmartDesk pptx", conv(P("ppt_src.pptx"), P("ppt_q.pptx")))
    check("PPTX source->QCOM-SmartDesk pdf", conv(P("ppt_src.pptx"), P("ppt_q.pdf")))
    for fp in [P("ppt_q.pptx"), os.path.join(os.path.dirname(work), "samples", "out2.pptx")]:
        if not os.path.exists(fp):
            continue
        pres = pp.Presentations.Open(fp, True, False, False)
        texts = [sh.TextFrame.TextRange.Text for sl in pres.Slides for sh in sl.Shapes if sh.HasTextFrame]
        check(f"reference app opens PPTX: {os.path.basename(fp)}", pres.Slides.Count >= 2, texts[:6])
        if fp.endswith("ppt_q.pptx"):
            check("  texts kept", "PPTX title" in texts and any("Two" in t for t in texts))
        pres.Close()
except Exception as e:
    check("PPTX test", False, e)
finally:
    pp.Quit()

print(f"\n{sum(1 for _, ok in results if ok)} / {len(results)} checks passed")
sys.exit(0 if all(ok for _, ok in results) else 1)
