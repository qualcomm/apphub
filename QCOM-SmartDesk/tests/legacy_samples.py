# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Creates legacy binary files (.doc / .xls / .ppt) with the reference office suite via COM.

usage: python tests/legacy_samples.py <out_dir>
Produces legacy.doc, legacy.xls, legacy.ppt (+ legacy_pic.png used by the documents).
"""
import os, sys, time
import win32com.client as win32


def retry(fn):
    try:
        return fn()
    except Exception as e:  # RPC errors when several agents drive the suite at once
        print("retry after:", e)
        time.sleep(3)
        return fn()


def make_png(path):
    from PIL import Image, ImageDraw
    im = Image.new("RGB", (160, 100), (30, 120, 220))
    d = ImageDraw.Draw(im)
    d.rectangle([20, 20, 140, 80], fill=(250, 200, 0))
    im.save(path)


def make_doc(out, pic):
    word = win32.DispatchEx("Word.Application")
    word.Visible = False
    word.DisplayAlerts = 0
    try:
        d = word.Documents.Add()
        s = word.Selection
        s.Style = d.Styles(-2)  # Heading 1
        s.TypeText("Legacy heading")
        s.TypeParagraph()
        s.Style = d.Styles(-1)
        s.Font.Bold = True
        s.TypeText("Bold text ")
        s.Font.Bold = False
        s.Font.Italic = True
        s.TypeText("italic text ")
        s.Font.Italic = False
        s.Font.Color = 255  # red (BGR)
        s.TypeText("red text ")
        s.Font.Color = -16777216  # automatic
        s.Font.Size = 20
        s.TypeText("big")
        s.Font.Size = 11
        s.TypeText(" 中文段落")
        s.TypeParagraph()
        s.ParagraphFormat.Alignment = 1  # center
        s.TypeText("Centered paragraph")
        s.TypeParagraph()
        s.ParagraphFormat.Alignment = 0
        t = d.Tables.Add(s.Range, 2, 3)
        for i in range(1, 3):
            for j in range(1, 4):
                t.Cell(i, j).Range.Text = "R%dC%d" % (i, j)
        s.EndKey(6)
        s.TypeText("After table")
        s.TypeParagraph()
        s.InlineShapes.AddPicture(pic)
        s.TypeParagraph()
        s.Range.ListFormat.ApplyBulletDefault()
        s.TypeText("Bullet one")
        s.TypeParagraph()
        s.TypeText("Bullet two")
        s.TypeParagraph()
        s.Range.ListFormat.RemoveNumbers()
        s.Font.Underline = 1
        s.TypeText("Underlined end")
        d.SaveAs2(out, 0)  # wdFormatDocument
        d.Close(0)
    finally:
        word.Quit()


def make_xls(out):
    xl = win32.DispatchEx("Excel.Application")
    xl.Visible = False
    xl.DisplayAlerts = False
    try:
        wb = xl.Workbooks.Add()
        while wb.Worksheets.Count < 2:
            wb.Worksheets.Add(After=wb.Worksheets(wb.Worksheets.Count))
        ws = wb.Worksheets(1)
        ws.Name = "Sales"
        ws.Range("A1").Value = "Item"
        ws.Range("B1").Value = "Qty"
        ws.Range("C1").Value = "Price"
        ws.Range("D1").Value = "Total"
        rows = [("Apple", 10, 1.25), ("Banana", 200, 0.5), ("Cherry", 3, 12.75)]
        for i, (a, b, c) in enumerate(rows, start=2):
            ws.Cells(i, 1).Value = a
            ws.Cells(i, 2).Value = b
            ws.Cells(i, 3).Value = c
            ws.Cells(i, 4).Formula = "=B%d*C%d" % (i, i)
        ws.Range("D5").Formula = "=SUM(D2:D4)"
        ws.Range("A1:D1").Font.Bold = True
        ws.Range("A1:D1").Interior.Color = 0x00FFFF  # yellow (BGR)
        ws.Range("C2:D5").NumberFormat = "0.00"
        ws.Range("A6").Value = True
        ws.Range("B6").Formula = "=1/0"
        ws.Range("C6").Formula = "=A2&\"-x\""
        ws.Range("A7").Value = "中文"
        ws.Range("A8").Value = 123456789
        ws.Range("B8").Value = -0.001
        ws.Range("A9").Formula = "=DATE(2024,3,15)"
        ws.Range("A9").NumberFormat = "yyyy-mm-dd"
        ws.Range("A10").Font.Italic = True
        ws.Range("A10").Font.Color = 0x0000FF  # red
        ws.Range("A10").Value = "red italic"
        ws.Range("A11:C11").Merge()
        ws.Range("A11").Value = "merged"
        ws.Range("A11").HorizontalAlignment = -4108  # center
        ws.Columns("A").ColumnWidth = 20
        ws2 = wb.Worksheets(2)
        ws2.Name = "Data"
        for i in range(1, 51):
            ws2.Cells(i, 1).Value = i
            ws2.Cells(i, 2).Value = "row %d" % i
        ws2.Range("C1").Formula = "=SUM(A1:A50)"
        ws2.Range("D1").Formula = "=Sales!D5"
        wb.SaveAs(out, 56)  # xlExcel8
        wb.Close(False)
    finally:
        xl.Quit()


def make_ppt(out, pic):
    pp = win32.DispatchEx("PowerPoint.Application")
    try:
        pr = pp.Presentations.Add(WithWindow=False)
        s1 = pr.Slides.Add(1, 1)  # ppLayoutTitle
        s1.Shapes(1).TextFrame.TextRange.Text = "Legacy deck title"
        s1.Shapes(2).TextFrame.TextRange.Text = "Subtitle 中文"
        s2 = pr.Slides.Add(2, 2)  # ppLayoutText
        s2.Shapes(1).TextFrame.TextRange.Text = "Agenda"
        s2.Shapes(2).TextFrame.TextRange.Text = "First point\rSecond point\rThird point"
        s2.Shapes(2).TextFrame.TextRange.Paragraphs(2).Font.Bold = True
        s3 = pr.Slides.Add(3, 12)  # ppLayoutBlank
        s3.Shapes.AddPicture(pic, False, True, 100, 100, 320, 200)
        tb = s3.Shapes.AddTextbox(1, 100, 350, 400, 50)
        tb.TextFrame.TextRange.Text = "Picture caption"
        rect = s3.Shapes.AddShape(1, 500, 100, 150, 100)
        rect.Fill.ForeColor.RGB = 0x00FF00
        s3.NotesPage.Shapes.Placeholders(2).TextFrame.TextRange.Text = "Speaker notes here"
        pr.SaveAs(out, 1)  # ppSaveAsPresentation
        pr.Close()
    finally:
        pp.Quit()


def main():
    out = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "tests/samples")
    os.makedirs(out, exist_ok=True)
    pic = os.path.join(out, "legacy_pic.png")
    make_png(pic)
    for name, fn in (("legacy.doc", lambda p: make_doc(p, pic)), ("legacy.xls", make_xls), ("legacy.ppt", lambda p: make_ppt(p, pic))):
        p = os.path.join(out, name)
        if os.path.exists(p):
            os.remove(p)
        retry(lambda: fn(p))
        print("created", p, os.path.getsize(p))


if __name__ == "__main__":
    main()
